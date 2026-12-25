// Limpieza de transcripcion y deteccion de inventos (portado de vd_servidor/texto.py).

const TOPE = 8000;
const RE_SIEMPRE = [
  /subt[ií]tulos?\b[^.!?\n]{0,80}\bamara\.org[.!?]?/gi,
  /(?:www\.)?amara\.org/gi,
];
const RE_FINALES = /(?:^|(?<=[.!?\n])|(?<=[.!?]\s))\s*¡?\s*(?:(?:muchas\s+)?gracias\s+por\s+ver\s+(?:el|este|mi|mis|los)\s+v[ií]deos?|(?:no\s+(?:te\s+)?olvid(?:es|en)\s+(?:de\s+)?)?suscr[ií]b(?:ete|anse|ansen|irte|irse)\s+(?:al|a\s+(?:mi|nuestro|este))\s+canal|nos\s+vemos\s+en\s+(?:el|un)\s+pr[oó]ximo\s+v[ií]deo|thanks?\s+(?:you\s+)?for\s+watching)\s*[.!]*\s*$/i;
const RE_ENTERAS = [
  /^subt[ií]tulos?\s+(?:realizados?|creados?|hechos?|por|de|en)\b.{0,60}(?:comunidad|zeoranger|aitor).{0,40}$/i,
  /^m[aá]s informaci[oó]n\s+(?:en\s+)?www\.\S+$/i,
  /^subtitles?\s+by\b.{0,60}$/i,
];
const SOLAS = new Set([
  "gracias por su atencion", "hasta la proxima", "musica", "aplausos",
  "thank you", "gracias por ver", "suscribete", "no olvides suscribirte",
]);
const MARCAS = new Set([
  "musica", "risas", "aplausos", "silencio", "inaudible", "ruido",
  "music", "applause", "laughter", "blank_audio", "tos", "suspiro",
  "sonido", "ininteligible",
]);
const NUMEROS = new Set(["cero", "uno", "dos", "tres", "cuatro", "cinco", "seis", "siete", "ocho", "nueve"]);
const RE_MARCAS = /[\[(*♪][^\])*♪]{0,40}[\])*♪]/g;
const CAMBIOS = {
  "\u2018": "'", "\u2019": "'", "\u201a": "'", "\u00b4": "'",
  "\u201c": '"', "\u201d": '"', "\u201e": '"', "\u00ab": '"', "\u00bb": '"',
  "\u2013": "-", "\u2014": "-", "\u2212": "-", "\u2026": "...",
  "\u00a0": " ", "\u202f": " ", "\u2009": " ", "\u200b": "",
  "\ufeff": "", "\u2022": "-", "\u200e": "", "\u200f": "",
};

function plano(t) {
  return t
    .toLowerCase()
    .normalize("NFD")
    .replace(/\p{M}/gu, "")
    .replace(/[^\p{L}\p{N}_\s]/gu, " ")
    .replace(/\s+/g, " ")
    .trim();
}

function sinMarcas(t) {
  return t.replace(RE_MARCAS, (m) => (MARCAS.has(plano(m)) || m.includes("♪") ? " " : m));
}

export function limpiar(t, maximo = 2600) {
  let s = String(t || "").slice(0, TOPE).normalize("NFC");
  for (const [a, b] of Object.entries(CAMBIOS)) s = s.split(a).join(b);
  s = sinMarcas(s);
  for (const r of RE_SIEMPRE) s = s.replace(r, " ");
  let f = "";
  for (let i = 0; i < s.length; i++) {
    const c = s.charCodeAt(i);
    if (c >= 0xd800 && c <= 0xdfff) continue; // sin emojis / pares sustitutos
    if (c !== 0x0a && (c < 0x20 || (c >= 0x7f && c <= 0x9f))) { f += " "; continue; }
    f += s[i];
  }
  f = f
    .replace(/[ \t]+/g, " ")
    .replace(/ *\n+ */g, "\n")
    .replace(/\s+([,.;:!?])/g, "$1")
    .replace(/^[-\s]+(?!\d)|^\s+|[-\s]+$/g, "");
  if (f.length > maximo) {
    const corte = f.lastIndexOf(" ", maximo - 3);
    f = f.slice(0, corte > Math.floor(maximo / 2) ? corte : maximo - 3).trimEnd() + "...";
  }
  return f;
}

export function sinDespedida(t) {
  let s = t;
  for (let pass = 0; pass < 3; pass++) {
    const k = Math.max(0, s.length - 120);
    s = (s.slice(0, k) + s.slice(k).replace(RE_FINALES, "")).trimEnd();
  }
  return s;
}

function hayBucle(palabras) {
  const n = palabras.length;
  for (let g = 1; g <= 8; g++) {
    for (let i = 0; i <= n - g * 5; i++) {
      const base = palabras.slice(i, i + g);
      if (g > 1 && new Set(base).size === 1) continue;
      let veces = 5;
      if (base.every((x) => /^\d+$/.test(x) || NUMEROS.has(x))) veces = 25;
      else if (g === 1) veces = base[0].length <= 3 ? 15 : 9;
      else if (g <= 2) veces = 6;
      if (i + g * veces > n) continue;
      let igual = true;
      for (let k = 1; k < veces && igual; k++) {
        for (let j = 0; j < g; j++) {
          if (palabras[i + k * g + j] !== base[j]) { igual = false; break; }
        }
      }
      if (igual) return true;
    }
  }
  return false;
}

function otroAlfabeto(t) {
  const letras = t.match(/\p{L}/gu) || [];
  if (letras.length < 3) return false;
  let noLatin = 0;
  for (const ch of letras) if (ch.charCodeAt(0) > 0x24f) noLatin++;
  return noLatin * 3 > letras.length;
}

export function motivoRechazo(crudo, segundos, voz) {
  if (String(crudo || "").length > TOPE) return "demasiado texto para ese audio";
  const l = limpiar(crudo, TOPE);
  if (!l || !/[\p{L}\p{N}_]/u.test(l)) return "vacio";
  const p = plano(l);
  const corto = sinDespedida(l);
  if (SOLAS.has(p) || !corto || RE_ENTERAS.some((r) => r.test(l))) return "frase tipica de invento";
  if (otroAlfabeto(l)) return "otro idioma";
  if (l.length > 40 && l.length > 32 * Math.max(segundos, 0.5)) return "demasiado texto para ese audio";
  if (hayBucle(p.split(" ").filter(Boolean))) return "repeticion";
  if (voz >= 6 && p.length < 1.5 * voz) return "muy poco texto para tanta voz";
  if (corto !== l) return "despedida de video al final";
  return null;
}
