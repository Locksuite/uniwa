// RFC 8439 ChaCha20-Poly1305 + HChaCha20 + IEEE CRC-32 en JavaScript puro.
// Sin dependencias externas: funciona igual en Cloudflare Workers y Node.js 22.

const CONST_SIGMA = new Uint32Array([0x61707865, 0x3320646e, 0x79622d32, 0x6b206574]);
const POLY_P = (1n << 130n) - 5n;
const POLY_R_MASK = 0x0ffffffc0ffffffc0ffffffc0fffffffn;

export const CLARO_MAX = 1400;
export const REG_MAX = 2 + CLARO_MAX + 16;
export const MAGIA = new Uint8Array([0x56, 0x44, 0x31, 0x01]); // "VD1\x01"

function rotl(v, n) {
  return ((v << n) | (v >>> (32 - n))) >>> 0;
}

function qr(x, a, b, c, d) {
  x[a] = (x[a] + x[b]) >>> 0; x[d] = rotl(x[d] ^ x[a], 16);
  x[c] = (x[c] + x[d]) >>> 0; x[b] = rotl(x[b] ^ x[c], 12);
  x[a] = (x[a] + x[b]) >>> 0; x[d] = rotl(x[d] ^ x[a], 8);
  x[c] = (x[c] + x[d]) >>> 0; x[b] = rotl(x[b] ^ x[c], 7);
}

function rd32le(b, o) {
  return (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
}

function wr32le(b, o, v) {
  b[o] = v & 0xff;
  b[o + 1] = (v >>> 8) & 0xff;
  b[o + 2] = (v >>> 16) & 0xff;
  b[o + 3] = (v >>> 24) & 0xff;
}

function chachaRounds(x) {
  for (let i = 0; i < 10; i++) {
    qr(x, 0, 4, 8, 12); qr(x, 1, 5, 9, 13); qr(x, 2, 6, 10, 14); qr(x, 3, 7, 11, 15);
    qr(x, 0, 5, 10, 15); qr(x, 1, 6, 11, 12); qr(x, 2, 7, 8, 13); qr(x, 3, 4, 9, 14);
  }
}

export function hchacha20(clave, entrada) {
  const x = new Uint32Array(16);
  x.set(CONST_SIGMA, 0);
  for (let i = 0; i < 8; i++) x[4 + i] = rd32le(clave, i * 4);
  for (let i = 0; i < 4; i++) x[12 + i] = rd32le(entrada, i * 4);
  chachaRounds(x);
  const out = new Uint8Array(32);
  for (let i = 0; i < 4; i++) wr32le(out, i * 4, x[i]);
  for (let i = 0; i < 4; i++) wr32le(out, 16 + i * 4, x[12 + i]);
  return out;
}

function chacha20Block(key, counter, nonce) {
  const st = new Uint32Array(16);
  st.set(CONST_SIGMA, 0);
  for (let i = 0; i < 8; i++) st[4 + i] = rd32le(key, i * 4);
  st[12] = counter >>> 0;
  st[13] = rd32le(nonce, 0);
  st[14] = rd32le(nonce, 4);
  st[15] = rd32le(nonce, 8);
  const x = new Uint32Array(st);
  chachaRounds(x);
  const out = new Uint8Array(64);
  for (let i = 0; i < 16; i++) wr32le(out, i * 4, (x[i] + st[i]) >>> 0);
  return out;
}

function chacha20Xor(key, counter, nonce, input) {
  const out = new Uint8Array(input.length);
  for (let off = 0, blk = counter; off < input.length; off += 64, blk++) {
    const ks = chacha20Block(key, blk, nonce);
    const lim = Math.min(64, input.length - off);
    for (let i = 0; i < lim; i++) out[off + i] = input[off + i] ^ ks[i];
  }
  return out;
}

function bytesToBigIntLE(b, off, len) {
  let n = 0n;
  for (let i = len - 1; i >= 0; i--) n = (n << 8n) | BigInt(b[off + i]);
  return n;
}

function poly1305Tag(key32, aad, ct) {
  const r = bytesToBigIntLE(key32, 0, 16) & POLY_R_MASK;
  const s = bytesToBigIntLE(key32, 16, 16);
  let acc = 0n;

  const feed = (buf) => {
    for (let off = 0; off < buf.length; off += 16) {
      const len = Math.min(16, buf.length - off);
      const n = bytesToBigIntLE(buf, off, len) | (1n << 128n);
      acc = ((acc + n) * r) % POLY_P;
    }
  };

  feed(aad);
  feed(ct);
  const lens = new Uint8Array(16);
  const dv = new DataView(lens.buffer);
  dv.setBigUint64(0, BigInt(aad.length), true);
  dv.setBigUint64(8, BigInt(ct.length), true);
  feed(lens);

  acc = (acc + s) & ((1n << 128n) - 1n);
  const tag = new Uint8Array(16);
  for (let i = 0; i < 16; i++) {
    tag[i] = Number((acc >> BigInt(i * 8)) & 0xffn);
  }
  return tag;
}

function ctEqual(a, b) {
  if (a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a[i] ^ b[i];
  return diff === 0;
}

export function aeadEncrypt(key, nonce, plaintext, aad) {
  const polyKey = chacha20Block(key, 0, nonce).subarray(0, 32);
  const ct = chacha20Xor(key, 1, nonce, plaintext);
  const tag = poly1305Tag(polyKey, aad, ct);
  const out = new Uint8Array(ct.length + 16);
  out.set(ct, 0);
  out.set(tag, ct.length);
  return out;
}

export function aeadDecrypt(key, nonce, ctAndTag, aad) {
  if (ctAndTag.length < 16) return null;
  const ct = ctAndTag.subarray(0, ctAndTag.length - 16);
  const tag = ctAndTag.subarray(ctAndTag.length - 16);
  const polyKey = chacha20Block(key, 0, nonce).subarray(0, 32);
  const exp = poly1305Tag(polyKey, aad, ct);
  if (!ctEqual(tag, exp)) return null;
  return chacha20Xor(key, 1, nonce, ct);
}

const CRC_TAB = new Uint32Array(256);
for (let i = 0; i < 256; i++) {
  let c = i;
  for (let b = 0; b < 8; b++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
  CRC_TAB[i] = c >>> 0;
}

export function crc32(bytes, seed = 0) {
  let c = (seed ^ 0xffffffff) >>> 0;
  for (let i = 0; i < bytes.length; i++) {
    c = (CRC_TAB[(c ^ bytes[i]) & 0xff] ^ (c >>> 8)) >>> 0;
  }
  return (c ^ 0xffffffff) >>> 0;
}

function concatBytes(...parts) {
  let n = 0;
  for (const p of parts) n += p.length;
  const out = new Uint8Array(n);
  let off = 0;
  for (const p of parts) { out.set(p, off); off += p.length; }
  return out;
}

function pad16(ascii) {
  const b = new Uint8Array(16);
  for (let i = 0; i < ascii.length && i < 16; i++) b[i] = ascii.charCodeAt(i);
  return b;
}

export function clavesTelefono(secreto) {
  if (secreto.length !== 16) throw new Error("el secreto son 16 bytes");
  const k32 = concatBytes(secreto, secreto);
  return {
    id: hchacha20(k32, pad16("VD1\0id")).subarray(0, 8),
    psk: hchacha20(k32, pad16("VD1\0k")),
  };
}

export function clavesSesion(psk, deviceId, nonceC, nonceS) {
  const label = new Uint8Array(16);
  label.set(MAGIA, 0);
  label.set(deviceId, 8);
  let k = hchacha20(psk, label);
  k = hchacha20(k, nonceC);
  k = hchacha20(k, nonceS);
  return {
    c2s: hchacha20(k, pad16("c2s")),
    s2c: hchacha20(k, pad16("s2c")),
  };
}

export class Canal {
  constructor(clave) {
    this.clave = clave;
    this.n = 0n;
  }

  _nonce() {
    const out = new Uint8Array(12);
    const dv = new DataView(out.buffer);
    dv.setBigUint64(4, this.n, true);
    this.n += 1n;
    return out;
  }

  cifrar(claro) {
    if (claro.length <= 0 || claro.length > CLARO_MAX) {
      throw new Error("registro fuera de tamaño");
    }
    const largo = new Uint8Array(2);
    const l = claro.length + 16;
    largo[0] = l & 0xff;
    largo[1] = (l >>> 8) & 0xff;
    const ct = aeadEncrypt(this.clave, this._nonce(), claro, largo);
    const out = new Uint8Array(2 + ct.length);
    out.set(largo, 0);
    out.set(ct, 2);
    return out;
  }

  descifrar(largo, ct) {
    return aeadDecrypt(this.clave, this._nonce(), ct, largo);
  }
}

export function bytesToHex(b) {
  let s = "";
  for (let i = 0; i < b.length; i++) s += b[i].toString(16).padStart(2, "0");
  return s;
}

export function hexToBytes(hex) {
  const clean = hex.trim().toLowerCase();
  if (clean.length % 2 !== 0) throw new Error("hex invalido");
  const out = new Uint8Array(clean.length / 2);
  for (let i = 0; i < out.length; i++) {
    out[i] = parseInt(clean.slice(i * 2, i * 2 + 2), 16);
  }
  return out;
}
