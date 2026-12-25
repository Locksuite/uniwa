// Cloudflare Worker para dictado VD1 sobre WebSocket (RFC 6455).
// Endpoints:
//   GET /salud                -> estado JSON (sin secretos)
//   GET /vd1                  -> WebSocket VD1 (cifrado extremo a extremo ChaCha20-Poly1305)
//   GET /descargar/<archivo>  -> descarga opcional desde R2 (si env.DESCARGAS esta enlazado)
import { decodificar, pcmAWav, segundosDeVoz } from "./adpcm.js";
import { Canal, MAGIA, REG_MAX, bytesToHex, clavesSesion, crc32, hexToBytes } from "./chacha20poly1305.js";
import { transcribirConCadena } from "./engines.js";

const M_START = 1, M_AUDIO = 2, M_FIN = 3, M_CANCEL = 4, M_GOT = 5, M_PING = 6;
const M_READY = 0x81, M_START_OK = 0x82, M_ACK = 0x83, M_ESTADO = 0x84, M_RESULT = 0x85, M_ERROR = 0x86, M_PONG = 0x87;
const E_SIN_VOZ = 1, E_MOTORES = 2, E_PROTOCOLO = 3, E_CRC = 4;
const TEXTO_MAX = 2600;
const PARTE_MAX = 640;
const MAX_AUDIO = 6 << 20;

function cargarClaves(env) {
  const map = new Map();
  if (!env.TELEFONOS_JSON) return map;
  const parsed = JSON.parse(env.TELEFONOS_JSON);
  const lista = Array.isArray(parsed) ? parsed : (parsed.telefonos || []);
  for (const t of lista) {
    if (t && t.id && t.psk) map.set(String(t.id).toLowerCase(), hexToBytes(t.psk));
  }
  return map;
}

function concatBytes(a, b) {
  const out = new Uint8Array(a.length + b.length);
  out.set(a, 0);
  out.set(b, a.length);
  return out;
}

function encodeUtf16LE(str) {
  const clean = String(str || "").slice(0, TEXTO_MAX);
  let len = clean.length;
  if (len > 0) {
    const last = clean.charCodeAt(len - 1);
    if (last >= 0xd800 && last <= 0xdbff) len -= 1;
  }
  const out = new Uint8Array(len * 2);
  const dv = new DataView(out.buffer);
  for (let i = 0; i < len; i++) dv.setUint16(i * 2, clean.charCodeAt(i), true);
  return out;
}

function packResult(tx, texto) {
  const u = encodeUtf16LE(texto);
  const totalChars = u.length / 2;
  const trozos = [];
  for (let off = 0; off < totalChars; off += PARTE_MAX) {
    trozos.push(u.subarray(off * 2, Math.min(totalChars, off + PARTE_MAX) * 2));
  }
  if (trozos.length === 0) trozos.push(new Uint8Array(0));
  const out = [];
  for (let i = 0; i < trozos.length; i++) {
    const t = trozos[i];
    const m = new Uint8Array(5 + t.length);
    const dv = new DataView(m.buffer);
    m[0] = M_RESULT;
    m[1] = i;
    m[2] = trozos.length;
    dv.setUint16(3, t.length / 2, true);
    m.set(t, 5);
    out.push(tx.cifrar(m));
  }
  return out;
}

function packError(tx, codigo, reintentable) {
  return tx.cifrar(new Uint8Array([M_ERROR, codigo, reintentable ? 1 : 0]));
}

export function handleVd1Socket(ws, env, deps = {}) {
  const fetchImpl = deps.fetchImpl || fetch;
  const randBytes = deps.randBytes || ((n) => crypto.getRandomValues(new Uint8Array(n)));
  const nowUnix = deps.nowUnix || (() => Math.floor(Date.now() / 1000));
  const claves = cargarClaves(env);

  let buf = new Uint8Array(0);
  let deviceHex = null;
  let rx = null;
  let tx = null;
  let dic = null; // { id, codec, idioma, forzar, chunks, len, muestras, estado, texto }
  let ack = 0;
  let cerrado = false;

  const send = (bytes) => {
    if (!cerrado) ws.send(bytes);
  };
  const close = () => {
    if (cerrado) return;
    cerrado = true;
    try { ws.close(1000, "bye"); } catch {}
  };

  const procesarAudioTotal = () => {
    const total = new Uint8Array(dic.len);
    let off = 0;
    for (const c of dic.chunks) { total.set(c, off); off += c.length; }
    return total;
  };

  const ejecutarTranscripcion = async (actual) => {
    let hb = null;
    try {
      hb = setInterval(() => {
        if (!cerrado && dic === actual && tx) send(tx.cifrar(new Uint8Array([M_ESTADO, 1])));
      }, 2000);
      const raw = procesarAudioTotal();
      const { pcm, rate } = decodificar(actual.codec, raw, actual.muestras);
      const seg = pcm.length / rate;
      const voz = segundosDeVoz(pcm, rate);
      if (!actual.forzar && (seg < 0.25 || voz < 0.2)) {
        actual.estado = "sin_voz";
        if (!cerrado && dic === actual) send(packError(tx, E_SIN_VOZ, false));
        return;
      }
      const wav = pcmAWav(pcm, rate);
      const res = await transcribirConCadena(env, wav, seg, voz, fetchImpl);
      if (!res.ok) {
        actual.estado = res.error === E_SIN_VOZ ? "sin_voz" : "error";
        if (!cerrado && dic === actual) send(packError(tx, res.error, res.error === E_MOTORES));
        return;
      }
      actual.estado = "hecho";
      actual.texto = res.texto;
      if (!cerrado && dic === actual) {
        for (const frame of packResult(tx, res.texto)) send(frame);
      }
    } catch {
      if (!cerrado && dic === actual) send(packError(tx, E_MOTORES, true));
    } finally {
      if (hb !== null) clearInterval(hb);
    }
  };

  const manejarMensaje = (m) => {
    const t = m[0];
    if (t === M_START) {
      if (m.length < 21) { close(); return; }
      const codec = m[17];
      const forzar = m[18];
      if (![1, 2, 3, 4].includes(codec)) {
        send(packError(tx, E_PROTOCOLO, false));
        return;
      }
      const langRaw = String.fromCharCode(m[19], m[20]);
      const idioma = /^[A-Za-z]{2}$/.test(langRaw) ? langRaw.toLowerCase() : "es";
      dic = {
        id: m.subarray(1, 17).slice(),
        codec,
        idioma,
        forzar: Boolean(forzar),
        chunks: [],
        len: 0,
        muestras: 0,
        estado: "recibiendo",
        texto: "",
      };
      ack = 0;
      const ok = new Uint8Array(6);
      ok[0] = M_START_OK;
      send(tx.cifrar(ok));
      return;
    }
    if (t === M_PING) {
      send(tx.cifrar(new Uint8Array([M_PONG])));
      return;
    }
    if (!dic) { close(); return; }
    if (t === M_AUDIO) {
      if (m.length < 6) { close(); return; }
      const dv = new DataView(m.buffer, m.byteOffset, m.byteLength);
      const pos = dv.getUint32(1, true);
      if (dic.estado !== "recibiendo") return;
      if (pos > dic.len) { close(); return; }
      const skip = dic.len - pos;
      const nuevo = m.subarray(5 + skip);
      if (nuevo.length === 0) return;
      if (dic.len + nuevo.length > MAX_AUDIO) {
        dic = null;
        send(packError(tx, E_PROTOCOLO, false));
        return;
      }
      dic.chunks.push(nuevo.slice());
      dic.len += nuevo.length;
      return;
    }
    if (t === M_FIN) {
      if (m.length < 13) { close(); return; }
      const dv = new DataView(m.buffer, m.byteOffset, m.byteLength);
      const total = dv.getUint32(1, true);
      const crcExp = dv.getUint32(5, true);
      const muestras = dv.getUint32(9, true);
      if (dic.estado === "recibiendo") {
        if (total !== dic.len) { close(); return; }
        let c = 0;
        for (const ch of dic.chunks) c = crc32(ch, c);
        if (c !== crcExp) {
          dic.chunks = [];
          dic.len = 0;
          ack = 0;
          send(packError(tx, E_CRC, true));
          return;
        }
        dic.muestras = muestras;
        dic.estado = "completo";
      }
      if (dic.estado === "hecho") {
        for (const frame of packResult(tx, dic.texto)) send(frame);
        return;
      }
      if (dic.estado === "sin_voz") {
        send(packError(tx, E_SIN_VOZ, false));
        return;
      }
      send(tx.cifrar(new Uint8Array([M_ESTADO, 1])));
      void ejecutarTranscripcion(dic);
      return;
    }
    if (t === M_CANCEL || t === M_GOT) {
      dic = null;
      ack = 0;
    }
  };

  const onMessage = (evt) => {
    if (cerrado) return;
    const chunk = evt.data instanceof Uint8Array
      ? evt.data
      : (evt.data instanceof ArrayBuffer ? new Uint8Array(evt.data) : null);
    if (!chunk) { close(); return; }
    buf = buf.length === 0 ? chunk.slice() : concatBytes(buf, chunk);

    if (deviceHex === null) {
      if (buf.length >= 4) {
        for (let i = 0; i < 4; i++) {
          if (buf[i] !== MAGIA[i]) { close(); return; }
        }
      }
      if (buf.length < 28) return;
      const devId = buf.subarray(4, 12).slice();
      const nc = buf.subarray(12, 28).slice();
      buf = buf.subarray(28);
      deviceHex = bytesToHex(devId);
      const ns = randBytes(16);
      const psk = claves.get(deviceHex) || randBytes(32);
      const { c2s, s2c } = clavesSesion(psk, devId, nc, ns);
      rx = new Canal(c2s);
      tx = new Canal(s2c);
      const readyMsg = new Uint8Array(10);
      const rdv = new DataView(readyMsg.buffer);
      readyMsg[0] = M_READY;
      readyMsg[1] = 1;
      rdv.setUint32(2, nowUnix() >>> 0, true);
      rdv.setUint32(6, MAX_AUDIO, true);
      send(concatBytes(concatBytes(MAGIA, ns), tx.cifrar(readyMsg)));
    }

    while (buf.length >= 2 && !cerrado) {
      const n = buf[0] | (buf[1] << 8);
      if (n < 17 || n > REG_MAX - 2) { close(); return; }
      if (buf.length < 2 + n) break;
      const largo = buf.subarray(0, 2);
      const ct = buf.subarray(2, 2 + n);
      buf = buf.subarray(2 + n);
      const plain = rx.descifrar(largo, ct);
      if (!plain) { close(); return; }
      manejarMensaje(plain);
    }

    if (dic && dic.estado === "recibiendo" && dic.len !== ack && !cerrado) {
      ack = dic.len;
      const m = new Uint8Array(5);
      m[0] = M_ACK;
      new DataView(m.buffer).setUint32(1, ack, true);
      send(tx.cifrar(m));
    }
  };

  ws.addEventListener("message", onMessage);
  ws.addEventListener("close", () => { cerrado = true; dic = null; });
  ws.addEventListener("error", () => { cerrado = true; dic = null; });
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.pathname === "/salud") {
      const motores = [];
      if (env.GROQ_API_KEY) motores.push("groq");
      if (env.OPENAI_API_KEY) motores.push("openai");
      if (env.AI) motores.push("workers-ai");
      let telefonos = 0;
      try { telefonos = cargarClaves(env).size; } catch {}
      const ok = motores.length > 0 && telefonos > 0;
      return new Response(
        JSON.stringify({
          estado: ok ? "bien" : "degradado",
          modo: "cloudflare-worker",
          protocolo: "VD1/WebSocket",
          motores,
          telefonos,
        }),
        { status: ok ? 200 : 503, headers: { "content-type": "application/json; charset=utf-8" } },
      );
    }

    if (url.pathname === "/vd1") {
      const up = (request.headers.get("Upgrade") || "").toLowerCase();
      if (up !== "websocket") {
        return new Response("Se esperaba WebSocket en /vd1", { status: 426 });
      }
      const pair = new WebSocketPair();
      const client = pair[0];
      const server = pair[1];
      server.accept();
      handleVd1Socket(server, env);
      return new Response(null, { status: 101, webSocket: client });
    }

    if (url.pathname.startsWith("/descargar/") && env.DESCARGAS) {
      const key = decodeURIComponent(url.pathname.slice("/descargar/".length));
      if (!key || key.includes("..")) return new Response("Ruta invalida", { status: 400 });
      const obj = await env.DESCARGAS.get(key);
      if (!obj) return new Response("No encontrado", { status: 404 });
      const headers = new Headers();
      obj.writeHttpMetadata(headers);
      headers.set("etag", obj.httpEtag);
      return new Response(obj.body, { headers });
    }

    return new Response("UNIWA V2000 VD1 Dictado Worker", { status: 200 });
  },
};
