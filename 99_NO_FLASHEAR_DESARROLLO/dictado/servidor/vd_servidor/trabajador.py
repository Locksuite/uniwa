"""Proceso del modelo local. Habla por stdin/stdout con MotorLocal: [largo_json][largo_audio] json audio.
Vive aparte para que un error de memoria o un cuelgue del modelo no tire el servidor."""
import json
import os
import struct
import sys
import time


def cargar(c: dict):
    tipo, modelo, hilos, op = c["tipo"], c.get("modelo") or "", int(c.get("hilos") or 0), dict(c.get("opciones") or {})
    if tipo == "faster_whisper":
        from faster_whisper import WhisperModel
        m = WhisperModel(modelo or "large-v3-turbo", device=op.pop("device", "cpu"),
                         compute_type=op.pop("compute_type", "int8"), cpu_threads=hilos)
        haz = int(op.pop("beam_size", 5))

        def f(x, idioma, pista):
            seg, _ = m.transcribe(x, language=idioma, beam_size=haz, vad_filter=True, temperature=[0.0, 0.2, 0.4],
                                  condition_on_previous_text=False, initial_prompt=pista or None,
                                  no_speech_threshold=0.6)
            return " ".join(s.text.strip() for s in seg)
        return f
    if tipo == "parakeet_onnx":
        import onnx_asr
        m = onnx_asr.load_model(modelo or "nemo-parakeet-tdt-0.6b-v3", quantization=op.pop("quantization", "int8"))
        return lambda x, idioma, pista: m.recognize(x, sample_rate=16000)
    if tipo == "sherpa_onnx":
        import sherpa_onnx
        d = modelo.rstrip("/")
        r = sherpa_onnx.OfflineRecognizer.from_transducer(
            encoder=f"{d}/encoder.int8.onnx", decoder=f"{d}/decoder.int8.onnx", joiner=f"{d}/joiner.int8.onnx",
            tokens=f"{d}/tokens.txt", num_threads=hilos or os.cpu_count() or 2, model_type="nemo_transducer")

        def f(x, idioma, pista):
            s = r.create_stream()
            s.accept_waveform(16000, x)
            r.decode_stream(s)
            return s.result.text
        return f
    if tipo == "falso":          # solo para las pruebas: no escucha, contesta lo que diga `opciones`
        def f(x, idioma, pista):
            time.sleep(float(op.get("tarda", 0)))
            marca = op.get("morir_una_vez")
            if marca and not os.path.exists(marca):
                open(marca, "w").close()
                os._exit(3)
            return str(op.get("texto", "motor local")).replace("{n}", str(len(x)))
        return f
    raise ValueError("tipo de modelo desconocido")


def main() -> None:
    ent, sal = sys.stdin.buffer, os.fdopen(os.dup(1), "wb")
    os.dup2(2, 1)                # lo que imprima una biblioteca va a stderr, no al canal

    def leer(n: int) -> bytes:
        b = ent.read(n)
        if len(b) != n:
            sys.exit(0)          # el servidor cerro
        return b

    def contestar(d: dict) -> None:
        j = json.dumps(d).encode()
        sal.write(struct.pack("<I", len(j)) + j)
        sal.flush()

    f = None
    while True:
        nj, na = struct.unpack("<II", leer(8))
        cab, crudo = json.loads(leer(nj)), leer(na)
        try:
            if f is None:
                f = cargar(cab)
                contestar({"ok": True})
                continue
            import numpy as np
            x = np.frombuffer(crudo, dtype="<i2").astype(np.float32) / 32768.0
            contestar({"ok": True, "texto": f(x, cab["idioma"], cab["pista"])})
        except Exception as e:   # noqa: BLE001  cualquier error del modelo se informa y se sigue
            contestar({"ok": False, "error": f"{type(e).__name__}: {e}"})
            if f is None:
                sys.exit(1)


if __name__ == "__main__":
    main()
