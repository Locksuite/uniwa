import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { performance } from "node:perf_hooks";
import { generarConfig } from "../scripts/generar_sms.mjs";
import { adpcmAPcm } from "../src/adpcm.js";
import { Canal, MAGIA, bytesToHex, clavesSesion, clavesTelefono, crc32, hexToBytes } from "../src/chacha20poly1305.js";
import worker, { handleVd1Socket } from "../src/index.js";
import { limpiar, motivoRechazo } from "../src/texto.js";

const M_START = 1, M_AUDIO = 2, M_FIN = 3, M_CANCEL = 4, M_GOT = 5, M_PING = 6;
const M_READY = 0x81, M_START_OK = 0x82, M_ACK = 0x83, M_ESTADO = 0x84, M_RESULT = 0x85, M_ERROR = 0x86, M_PONG = 0x87;

function testProtocoloVector() {
  const psk = Uint8Array.from({ length: 32 }, (_, i) => i);
  const devId = Uint8Array.from({ length: 8 }, (_, i) => 0xa0 + i);
  const nc = Uint8Array.from({ length: 16 }, (_, i) => 0x10 + i);
  const ns = Uint8Array.from({ length: 16 }, (_, i) => 0x30 + i);
  const { c2s, s2c } = clavesSesion(psk, devId, nc, ns);
  assert.equal(bytesToHex(c2s), "e01c5231505856c790442eec741c8e819f76a92534d1fe0a44e61ff1510e643f");
  assert.equal(bytesToHex(s2c), "00ec030d7659dda607fb130b735af46d074e92c434fd1818ce3e652ebba3f799");
  const tx = new Canal(c2s);
  const ping = tx.cifrar(new Uint8Array([M_PING]));
  assert.equal(bytesToHex(ping), "1100f6266fd9294033506a292a2fd5b5c1f480");
  const rx = new Canal(c2s);
  const plain = rx.descifrar(ping.subarray(0, 2), ping.subarray(2));
  assert.deepEqual(Array.from(plain), [M_PING]);
  console.log("  [OK] Vector exacto de PROTOCOLO.md (HChaCha20 + ChaCha20-Poly1305)");
}

function testAdpcmVsPython() {
  const datos = Uint8Array.from({ length: 200 }, (_, i) => (i * 37 + 19) & 0xff);
  const jsPcm = Array.from(adpcmAPcm(datos, 399));
  const pyOut = execFileSync(
    "python3",
    [
      "-c",
      "import sys,json; sys.path.insert(0,'99_NO_FLASHEAR_DESARROLLO/dictado/servidor'); from vd_servidor import audio; d=bytes.fromhex(sys.argv[1]); print(json.dumps(audio.adpcm_a_pcm(d, 399).tolist()))",
      bytesToHex(datos),
    ],
    { encoding: "utf8", cwd: new URL("../../../../", import.meta.url).pathname },
  );
  assert.deepEqual(jsPcm, JSON.parse(pyOut));
  console.log("  [OK] ADPCM identico bit a bit a vd_servidor/audio.py");
}

function testGenerarSmsVsPython() {
  const sec = Uint8Array.from({ length: 16 }, (_, i) => 50 + i);
  const dir = "dictado.locksuite.download:8080";
  const js = generarConfig({ direccion: dir, secreto: sec });
  assert.ok(js.sms.length <= 160, `SMS largo: ${js.sms.length}`);
  const pyOut = execFileSync(
    "python3",
    [
      "-c",
      "import sys,json; sys.path.insert(0,'99_NO_FLASHEAR_DESARROLLO/dictado/servidor'); from vd_servidor.__main__ import sms_configuracion; from vd_servidor.cripto import claves_telefono; s=bytes.fromhex(sys.argv[2]); i,k=claves_telefono(s); print(json.dumps({'sms':sms_configuracion(sys.argv[1],s),'id':i.hex(),'psk':k.hex()}))",
      dir,
      bytesToHex(sec),
    ],
    { encoding: "utf8", cwd: new URL("../../../../", import.meta.url).pathname },
  );
  const py = JSON.parse(pyOut);
  assert.equal(js.sms, py.sms);
  assert.equal(js.idHex, py.id);
  assert.equal(js.pskHex, py.psk);
  console.log(`  [OK] generar_sms.mjs identico a Python (${js.sms.length} chars)`);
}

function testTexto() {
  assert.equal(limpiar("  Hola   che\u2026  "), "Hola che...");
  assert.equal(limpiar("Hola Subtítulos realizados por la comunidad de Amara.org"), "Hola");
  assert.equal(motivoRechazo("Subtítulos realizados por la comunidad de Amara.org", 2, 1.5), "vacio");
  assert.equal(motivoRechazo("no " .repeat(30), 5, 4), "repeticion");
  assert.equal(motivoRechazo("¿Llegás a las 8?", 2, 1.5), null);
  console.log("  [OK] texto.js limpieza y deteccion de inventos");
}

function makeFakeSocket() {
  const listeners = { message: [], close: [], error: [] };
  const sent = [];
  let closed = false;
  return {
    sent,
    get closed() { return closed; },
    addEventListener(ev, fn) { listeners[ev].push(fn); },
    send(data) { sent.push(data instanceof Uint8Array ? data.slice() : new Uint8Array(data)); },
    close() { closed = true; for (const fn of listeners.close) fn({}); },
    push(data) { for (const fn of listeners.message) fn({ data }); },
  };
}

function makeVoicePcm16(sec = 0.6) {
  const n = Math.floor(16000 * sec);
  const out = new Uint8Array(n * 2);
  const dv = new DataView(out.buffer);
  for (let i = 0; i < n; i++) {
    const amp = (i % 8000 < 5000) ? 9000 : 100;
    dv.setInt16(i * 2, Math.round(amp * Math.sin((2 * Math.PI * 300 * i) / 16000)), true);
  }
  return out;
}

async function runSession({ env, pskOverride = null, pcm = makeVoicePcm16(0.6), badCrc = false, fetchImpl = fetch }) {
  const sec = Uint8Array.from({ length: 16 }, (_, i) => 70 + i);
  const { id, psk } = clavesTelefono(sec);
  const sock = makeFakeSocket();
  const ns = Uint8Array.from({ length: 16 }, (_, i) => 0x80 + i);
  handleVd1Socket(sock, env, { fetchImpl, randBytes: () => ns, nowUnix: () => 1766678400 });

  const nc = Uint8Array.from({ length: 16 }, (_, i) => 0x20 + i);
  const usePsk = pskOverride || psk;
  const { c2s, s2c } = clavesSesion(usePsk, id, nc, ns);
  const tx = new Canal(c2s);
  const rx = new Canal(s2c);

  const decoded = [];
  let cursor = 0;
  let rxBuf = new Uint8Array(0);
  const drain = () => {
    while (cursor < sock.sent.length) {
      const f = sock.sent[cursor++];
      const comb = new Uint8Array(rxBuf.length + f.length);
      comb.set(rxBuf, 0);
      comb.set(f, rxBuf.length);
      rxBuf = comb;
      if (cursor === 1) {
        assert.deepEqual(Array.from(rxBuf.subarray(0, 4)), Array.from(MAGIA));
        rxBuf = rxBuf.subarray(20);
      }
      while (rxBuf.length >= 2) {
        const l = rxBuf[0] | (rxBuf[1] << 8);
        if (rxBuf.length < 2 + l) break;
        const plain = rx.descifrar(rxBuf.subarray(0, 2), rxBuf.subarray(2, 2 + l));
        rxBuf = rxBuf.subarray(2 + l);
        decoded.push(plain);
      }
    }
  };

  // Handshake
  const hs = new Uint8Array(28);
  hs.set(MAGIA, 0);
  hs.set(id, 4);
  hs.set(nc, 12);
  sock.push(hs);
  if (pskOverride) {
    sock.push(tx.cifrar(new Uint8Array([M_PING])));
    assert.equal(sock.closed, true, "clave mala debe cerrar la conexion");
    return { decoded, sock };
  }
  drain();
  assert.equal(decoded[0][0], M_READY);

  // PING
  sock.push(tx.cifrar(new Uint8Array([M_PING])));
  drain();
  assert.equal(decoded[1][0], M_PONG);

  // START (PCM 16k)
  const st = new Uint8Array(21);
  st[0] = M_START;
  st.set(new Uint8Array(16).fill(1), 1);
  st[17] = 2; // PCM16K
  st[18] = 0;
  st[19] = "e".charCodeAt(0);
  st[20] = "s".charCodeAt(0);
  sock.push(tx.cifrar(st));
  drain();

  // AUDIO
  for (let off = 0; off < pcm.length; off += 1024) {
    const chunk = pcm.subarray(off, Math.min(pcm.length, off + 1024));
    const m = new Uint8Array(5 + chunk.length);
    m[0] = M_AUDIO;
    new DataView(m.buffer).setUint32(1, off, true);
    m.set(chunk, 5);
    sock.push(tx.cifrar(m));
  }
  drain();

  // FIN
  const fin = new Uint8Array(13);
  const fdv = new DataView(fin.buffer);
  fin[0] = M_FIN;
  fdv.setUint32(1, pcm.length, true);
  fdv.setUint32(5, badCrc ? (crc32(pcm) ^ 1) >>> 0 : crc32(pcm), true);
  fdv.setUint32(9, pcm.length / 2, true);
  sock.push(tx.cifrar(fin));

  for (let i = 0; i < 40; i++) {
    drain();
    if (decoded.some((m) => m[0] === M_RESULT || m[0] === M_ERROR)) break;
    await new Promise((r) => setTimeout(r, 10));
  }
  sock.push(tx.cifrar(new Uint8Array([M_GOT])));
  return { decoded, sock };
}

async function testE2E() {
  const sec = Uint8Array.from({ length: 16 }, (_, i) => 70 + i);
  const { id, psk } = clavesTelefono(sec);
  const telJson = JSON.stringify({ telefonos: [{ nombre: "V2000", id: bytesToHex(id), psk: bytesToHex(psk) }] });

  // /salud
  const saludRes = await worker.fetch(new Request("http://dictado.locksuite.download:8080/salud"), {
    TELEFONOS_JSON: telJson,
    GROQ_API_KEY: "dummy",
  });
  assert.equal(saludRes.status, 200);
  const salud = await saludRes.json();
  assert.equal(salud.estado, "bien");
  assert.ok(!JSON.stringify(salud).includes(bytesToHex(psk)));

  // Happy path via Groq
  const okRes = await runSession({
    env: { TELEFONOS_JSON: telJson, GROQ_API_KEY: "g" },
    fetchImpl: async () => new Response(JSON.stringify({ text: "Hola, llego en diez." }), { status: 200 }),
  });
  const txt1 = okRes.decoded.filter((m) => m[0] === M_RESULT)
    .map((m) => Buffer.from(m.subarray(5, 5 + (new DataView(m.buffer, m.byteOffset).getUint16(3, true) * 2))).toString("utf16le"))
    .join("");
  assert.equal(txt1, "Hola, llego en diez.");

  // Bad key closes connection
  await runSession({
    env: { TELEFONOS_JSON: telJson, GROQ_API_KEY: "g" },
    pskOverride: new Uint8Array(32),
  });

  // CRC error -> E_CRC (4)
  const crcRes = await runSession({
    env: { TELEFONOS_JSON: telJson, GROQ_API_KEY: "g" },
    badCrc: true,
  });
  assert.deepEqual(Array.from(crcRes.decoded.find((m) => m[0] === M_ERROR)), [M_ERROR, 4, 1]);

  // Silence -> E_SIN_VOZ (1)
  const silRes = await runSession({
    env: { TELEFONOS_JSON: telJson, GROQ_API_KEY: "g" },
    pcm: new Uint8Array(16000), // 0.5s zeros
  });
  assert.deepEqual(Array.from(silRes.decoded.find((m) => m[0] === M_ERROR)), [M_ERROR, 1, 0]);

  // Fallback Groq (500) -> Workers AI
  let workersCalled = 0;
  const fbRes = await runSession({
    env: {
      TELEFONOS_JSON: telJson,
      GROQ_API_KEY: "g",
      AI: { run: async () => { workersCalled++; return { text: "Desde Workers AI." }; } },
    },
    fetchImpl: async () => new Response("err", { status: 500 }),
  });
  assert.equal(workersCalled, 1);
  const txtFb = fbRes.decoded.filter((m) => m[0] === M_RESULT)
    .map((m) => Buffer.from(m.subarray(5, 5 + (new DataView(m.buffer, m.byteOffset).getUint16(3, true) * 2))).toString("utf16le"))
    .join("");
  assert.equal(txtFb, "Desde Workers AI.");

  // Long multi-part UTF-16LE text (> 640 chars)
  const longText = Array.from({ length: 90 }, (_, i) => `casa${i} niñez`).join(" ") + " ¡fin!";
  assert.ok(longText.length > 700);
  const longRes = await runSession({
    env: { TELEFONOS_JSON: telJson, GROQ_API_KEY: "g" },
    pcm: makeVoicePcm16(40),
    fetchImpl: async () => new Response(JSON.stringify({ text: longText }), { status: 200 }),
  });
  const parts = longRes.decoded.filter((m) => m[0] === M_RESULT);
  assert.ok(parts.length >= 2, `esperaba multiples partes RESULT, obtuve ${parts.length} (${JSON.stringify(longRes.decoded.map((m) => m[0]))})`);
  const joined = parts
    .map((m) => Buffer.from(m.subarray(5, 5 + (new DataView(m.buffer, m.byteOffset).getUint16(3, true) * 2))).toString("utf16le"))
    .join("");
  assert.equal(joined, longText);

  console.log("  [OK] E2E WebSocket VD1 (/salud, happy path, clave mala, CRC, silencio, fallback Workers AI, multi-parte)");
}

function testCpuBenchmark() {
  // 60 s de ADPCM 16 kHz = 480 KB + AEAD encrypt/decrypt de 480 KB en bloques de 1024 B
  const adpcm = new Uint8Array(480 * 1024);
  for (let i = 0; i < adpcm.length; i++) adpcm[i] = (i * 131 + 17) & 0xff;
  const k = new Uint8Array(32).fill(9);
  const tx = new Canal(k);
  const rx = new Canal(k);

  const t0 = performance.now();
  const pcm = adpcmAPcm(adpcm, adpcm.length * 2);
  assert.equal(pcm.length, adpcm.length * 2);
  for (let off = 0; off < adpcm.length; off += 1024) {
    const c = tx.cifrar(adpcm.subarray(off, off + 1024));
    const p = rx.descifrar(c.subarray(0, 2), c.subarray(2));
    assert.ok(p !== null);
  }
  const dt = performance.now() - t0;
  console.log(`  [OK] Benchmark CPU (60 s ADPCM + 960 KB AEAD): ${dt.toFixed(1)} ms`);
  assert.ok(dt < 2000, `Demasiado lento: ${dt} ms`);
}

console.log("=== Pruebas Cloudflare Worker VD1 ===");
testProtocoloVector();
testAdpcmVsPython();
testGenerarSmsVsPython();
testTexto();
await testE2E();
testCpuBenchmark();
console.log("OK: todas las pruebas del Worker pasaron");
