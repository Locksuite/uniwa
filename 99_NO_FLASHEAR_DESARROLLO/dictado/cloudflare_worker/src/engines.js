// Cadena de motores de transcripcion para Cloudflare Worker:
// 1. Groq (whisper-large-v3, si GROQ_API_KEY esta configurado)
// 2. OpenAI (gpt-transcribe, si OPENAI_API_KEY esta configurado)
// 3. Cloudflare Workers AI (@cf/openai/whisper-large-v3-turbo, si env.AI existe)
import { limpiar, motivoRechazo, sinDespedida } from "./texto.js";

function bytesToBase64(bytes) {
  let bin = "";
  const step = 0x8000;
  for (let i = 0; i < bytes.length; i += step) {
    bin += String.fromCharCode(...bytes.subarray(i, Math.min(i + step, bytes.length)));
  }
  return btoa(bin);
}

async function llamarHttp({ url, modelo, apiKey, estilo, wav, idioma, pista, fetchImpl }) {
  const form = new FormData();
  form.append("file", new Blob([wav], { type: "audio/wav" }), "dictado.wav");
  form.append("model", modelo);
  form.append("response_format", "json");
  if (estilo === "gpt") {
    form.append("languages[]", idioma);
  } else {
    form.append("language", idioma);
    form.append("temperature", "0");
  }
  if (pista) form.append("prompt", pista);

  const ac = new AbortController();
  const timer = setTimeout(() => ac.abort(), 15000);
  try {
    const res = await fetchImpl(url, {
      method: "POST",
      headers: { Authorization: `Bearer ${apiKey}` },
      body: form,
      signal: ac.signal,
    });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    const data = await res.json();
    if (!data || typeof data.text !== "string") throw new Error("respuesta sin texto");
    return data.text;
  } finally {
    clearTimeout(timer);
  }
}

async function llamarWorkersAi(ai, wav, idioma, pista) {
  const out = await ai.run("@cf/openai/whisper-large-v3-turbo", {
    audio: bytesToBase64(wav),
    language: idioma,
    initial_prompt: pista || undefined,
    vad_filter: false,
  });
  if (!out || typeof out.text !== "string") throw new Error("Workers AI sin texto");
  return out.text;
}

export async function transcribirConCadena(env, wav, segundos, voz, fetchImpl = fetch) {
  const idioma = env.IDIOMA || "es";
  const pista = env.PISTA || "";
  const motores = [];
  if (env.GROQ_API_KEY) {
    motores.push({
      nombre: "groq",
      run: () => llamarHttp({
        url: "https://api.groq.com/openai/v1/audio/transcriptions",
        modelo: env.GROQ_MODELO || "whisper-large-v3",
        apiKey: env.GROQ_API_KEY,
        estilo: "whisper",
        wav, idioma, pista, fetchImpl,
      }),
    });
  }
  if (env.OPENAI_API_KEY) {
    motores.push({
      nombre: "openai",
      run: () => llamarHttp({
        url: "https://api.openai.com/v1/audio/transcriptions",
        modelo: env.OPENAI_MODELO || "gpt-transcribe",
        apiKey: env.OPENAI_API_KEY,
        estilo: "gpt",
        wav, idioma, pista, fetchImpl,
      }),
    });
  }
  if (env.AI && typeof env.AI.run === "function") {
    motores.push({
      nombre: "workers-ai",
      run: () => llamarWorkersAi(env.AI, wav, idioma, pista),
    });
  }
  if (motores.length === 0) {
    return { ok: false, error: 2 }; // E_MOTORES
  }

  let respaldo = null;
  let dudosos = 0;
  let fallas = 0;
  for (const m of motores) {
    try {
      const crudo = await m.run();
      const mot = motivoRechazo(crudo, segundos, voz);
      if (!mot) {
        return { ok: true, texto: limpiar(crudo), motor: m.nombre };
      }
      dudosos++;
      if (mot === "despedida de video al final") {
        respaldo = sinDespedida(limpiar(crudo));
      } else if (mot === "muy poco texto para tanta voz" && !respaldo) {
        respaldo = limpiar(crudo);
      }
    } catch {
      fallas++;
    }
  }
  if (respaldo) return { ok: true, texto: respaldo, motor: "respaldo" };
  if (dudosos > 0 && fallas === 0) return { ok: false, error: 1 }; // E_SIN_VOZ
  return { ok: false, error: 2 }; // E_MOTORES
}
