#!/usr/bin/env node
// Genera el SMS DICTADO1 y el JSON de TELEFONOS_JSON compatible con vd_conf.c y vd_servidor.
// Uso: node scripts/generar_sms.mjs [--direccion dictado.locksuite.download:8080] [--nombre V2000] [--secreto-hex ...]
import { randomBytes } from "node:crypto";
import { bytesToHex, clavesTelefono, crc32, hexToBytes } from "../src/chacha20poly1305.js";

const B32 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

function base32Encode(bytes) {
  let out = "";
  let bits = 0;
  let val = 0;
  for (const b of bytes) {
    val = (val << 8) | b;
    bits += 8;
    while (bits >= 5) {
      out += B32[(val >>> (bits - 5)) & 31];
      bits -= 5;
    }
  }
  if (bits > 0) out += B32[(val << (5 - bits)) & 31];
  return out;
}

export function generarConfig({ direccion = "dictado.locksuite.download:8080", nombre = "V2000", secreto = null } = {}) {
  const sec = secreto || new Uint8Array(randomBytes(16));
  if (sec.length !== 16) throw new Error("El secreto debe tener 16 bytes");
  const partes = direccion.split(",");
  if (partes.length < 1 || partes.length > 2) throw new Error("Usar 1 o 2 servidores separados por coma");
  for (const p of partes) {
    if (!/^[A-Za-z0-9.-]{1,47}:[0-9]{1,5}$/.test(p)) throw new Error(`Direccion invalida: ${p}`);
    const port = Number(p.slice(p.lastIndexOf(":") + 1));
    if (port <= 0 || port > 65535) throw new Error(`Puerto invalido: ${p}`);
  }
  const dirBytes = new TextEncoder().encode(direccion);
  const payload = new Uint8Array(dirBytes.length + sec.length);
  payload.set(dirBytes, 0);
  payload.set(sec, dirBytes.length);
  const ctrl = crc32(payload);
  const smsBin = new Uint8Array(20);
  smsBin.set(sec, 0);
  new DataView(smsBin.buffer).setUint32(16, ctrl, true);
  const sms = `DICTADO1 ${direccion} ${base32Encode(smsBin)}`;
  if (sms.length > 160) throw new Error(`SMS demasiado largo (${sms.length} > 160)`);
  const { id, psk } = clavesTelefono(sec);
  return {
    sms,
    telefonosJson: JSON.stringify({
      telefonos: [{ nombre, id: bytesToHex(id), psk: bytesToHex(psk) }],
    }),
    idHex: bytesToHex(id),
    pskHex: bytesToHex(psk),
    secretoHex: bytesToHex(sec),
  };
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const args = process.argv.slice(2);
  let direccion = "dictado.locksuite.download:8080";
  let nombre = "V2000";
  let secreto = null;
  let soloJson = false;
  let soloSms = false;
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "--direccion") direccion = args[++i];
    else if (args[i] === "--nombre") nombre = args[++i];
    else if (args[i] === "--secreto-hex") secreto = hexToBytes(args[++i]);
    else if (args[i] === "--solo-json") soloJson = true;
    else if (args[i] === "--solo-sms") soloSms = true;
  }
  const res = generarConfig({ direccion, nombre, secreto });
  if (soloJson) console.log(res.telefonosJson);
  else if (soloSms) console.log(res.sms);
  else {
    console.log("SMS (mandalo al UNIWA V2000, NO lo compartas):");
    console.log(res.sms);
    console.log("\nTELEFONOS_JSON (para wrangler secret put TELEFONOS_JSON):");
    console.log(res.telefonosJson);
  }
}
