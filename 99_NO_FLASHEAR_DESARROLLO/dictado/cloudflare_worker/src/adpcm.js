// Decodificador IMA ADPCM (identico a audio.py y src/voz/vd_adpcm.c), VAD y codificador WAV.

const PASO = new Int32Array([
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
  107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
  876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
  5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
  27086, 29794, 32767,
]);

const IDX = new Int32Array([-1, -1, -1, -1, 2, 4, 6, 8]);

const DELTA_TAB = new Int32Array(89 * 16);
const NEXT_TAB = new Uint8Array(89 * 16);
for (let i = 0; i < 89; i++) {
  const p = PASO[i];
  for (let n = 0; n < 16; n++) {
    let d = p >> 3;
    if (n & 1) d += p >> 2;
    if (n & 2) d += p >> 1;
    if (n & 4) d += p;
    DELTA_TAB[i * 16 + n] = (n & 8) ? -d : d;
    let ni = i + IDX[n & 7];
    if (ni < 0) ni = 0;
    else if (ni > 88) ni = 88;
    NEXT_TAB[i * 16 + n] = ni;
  }
}

export const CODECS = { 1: 8000, 2: 16000, 3: 8000, 4: 16000 };

export function adpcmAPcm(datos, muestras = 0) {
  const maxN = datos.length * 2;
  const n = (muestras > 0 && muestras <= maxN) ? muestras : maxN;
  const out = new Int16Array(n);
  let pred = 0;
  let idx = 0;
  let o = 0;
  for (let i = 0; i < datos.length && o < n; i++) {
    const b = datos[i];
    for (let s = 0; s < 2 && o < n; s++) {
      const nib = (s === 0) ? (b & 15) : (b >>> 4);
      const k = idx * 16 + nib;
      pred += DELTA_TAB[k];
      if (pred > 32767) pred = 32767;
      else if (pred < -32768) pred = -32768;
      idx = NEXT_TAB[k];
      out[o++] = pred;
    }
  }
  return out;
}

export function decodificar(codec, datos, muestras) {
  if (codec === 1 || codec === 2) {
    const n = Math.floor(datos.length / 2);
    const out = new Int16Array(n);
    const dv = new DataView(datos.buffer, datos.byteOffset, n * 2);
    for (let i = 0; i < n; i++) out[i] = dv.getInt16(i * 2, true);
    return { pcm: out, rate: CODECS[codec] };
  }
  if (codec === 3 || codec === 4) {
    return { pcm: adpcmAPcm(datos, muestras), rate: CODECS[codec] };
  }
  throw new Error("codec no soportado en Worker");
}

export function segundosDeVoz(pcm, rate) {
  const n = Math.floor(rate / 50);
  const k = Math.floor(pcm.length / n);
  if (k === 0) return 0;
  const rms = new Float32Array(k);
  for (let b = 0; b < k; b++) {
    const off = b * n;
    let sum = 0;
    for (let i = 0; i < n; i++) sum += pcm[off + i];
    const mean = sum / n;
    let acc = 0;
    for (let i = 0; i < n; i++) {
      const v = pcm[off + i] - mean;
      acc += v * v;
    }
    rms[b] = Math.sqrt(acc / n);
  }
  const sorted = Float32Array.from(rms).sort();
  const piso = sorted[Math.min(k - 1, Math.floor(k * 0.10))];
  const fuerte = sorted[Math.min(k - 1, Math.floor(k * 0.95))];
  const umbral = Math.max(60, Math.min(piso * 2.5, fuerte * 0.5));
  let voiced = 0;
  for (let b = 0; b < k; b++) if (rms[b] > umbral) voiced++;
  return voiced * 0.02;
}

export function pcmAWav(pcm, rate) {
  const dataBytes = pcm.length * 2;
  const out = new Uint8Array(44 + dataBytes);
  const dv = new DataView(out.buffer);
  out.set([0x52, 0x49, 0x46, 0x46], 0); // RIFF
  dv.setUint32(4, 36 + dataBytes, true);
  out.set([0x57, 0x41, 0x56, 0x45, 0x66, 0x6d, 0x74, 0x20], 8); // WAVEfmt 
  dv.setUint32(16, 16, true);
  dv.setUint16(20, 1, true); // PCM
  dv.setUint16(22, 1, true); // mono
  dv.setUint32(24, rate, true);
  dv.setUint32(28, rate * 2, true);
  dv.setUint16(32, 2, true);
  dv.setUint16(34, 16, true);
  out.set([0x64, 0x61, 0x74, 0x61], 36); // data
  dv.setUint32(40, dataBytes, true);
  for (let i = 0; i < pcm.length; i++) dv.setInt16(44 + i * 2, pcm[i], true);
  return out;
}
