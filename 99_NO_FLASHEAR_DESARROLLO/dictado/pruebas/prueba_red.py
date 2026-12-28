"""El cliente C real contra el servidor real por TCP, con una red que falla de todas las formas utiles."""
import asyncio
import contextlib
import io
import json
import tempfile
import time
import unittest
import unittest.mock
import urllib.request
import wave
from pathlib import Path

import aiohttp
import numpy as np

import comun
from comun import ID, PSK, MotorFalso, Proxy, dictar, voz_falsa
from vd_servidor import audio
from vd_servidor.config import Config
from vd_servidor.motores import Cadena, Cortacircuitos, MotorHTTP, MotorLocal
from vd_servidor.servidor import Servidor

IDLE, GRABANDO, ENVIANDO, TRANSCRIBIENDO, LISTO, ERROR = range(6)
E_RED, E_SERVIDOR, E_SIN_VOZ, E_MIC, E_CLAVE, E_LLENO, E_PERDIDO = range(1, 8)
BIEN = "¿Llegás a las 8? Yo salgo ahora."


def pcm_de(wav: bytes) -> np.ndarray:
    with wave.open(io.BytesIO(wav)) as w:
        return np.frombuffer(w.readframes(w.getnframes()), "<i2")


class Arnes:
    """Servidor completo con los motores que diga la prueba."""

    def __init__(self, *motores, **cfg):
        base = dict(escuchar="127.0.0.1", puerto=0, salud_puerto=0, latido_s=0.05, insistir_s=0.5, claves={ID: PSK})
        self.s = Servidor(Config(**{**base, **cfg}), Cadena(list(motores), ventaja=0.4, cortesia=0.05))

    async def __aenter__(self):
        await self.s.iniciar()
        return self.s

    async def __aexit__(self, *_):
        await self.s.cerrar()


def http(f: MotorFalso, nombre="nube", **kw) -> MotorHTTP:
    return MotorHTTP(nombre, f.url, "whisper-large-v3", plazo=kw.pop("plazo", 2.0), **kw)


class Red(unittest.IsolatedAsyncioTestCase):
    async def bien(self, r):
        self.assertEqual((r["estado"], r["texto"], r["prog_malo"]), (LISTO, BIEN, 0), r)

    async def test_normal_y_audio_identico_bit_a_bit(self):
        x = voz_falsa(2.0, impar=True)
        for codec in (1, 2, 3, 4):
            async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
                v = comun.carpeta() / f"cod{codec}"
                r = await dictar(x, s.puerto, codec=codec, volcar=v)
                await self.bien(r)
                self.assertEqual(r["muestras"], len(x))
                llego = pcm_de(f.pedidos[0]["wav"])
                if codec in (1, 2):
                    np.testing.assert_array_equal(llego, x)
                else:
                    np.testing.assert_array_equal(llego, audio.adpcm_a_pcm(v.read_bytes(), len(x)))
                self.assertEqual(f.pedidos[0]["campos"]["language"], "es")
                self.assertEqual(r["aperturas"], 1)
                await asyncio.sleep(0.05)
                self.assertEqual(len(s.almacen.d), 0, "el audio se borra al entregar el texto")

    async def test_cortes_en_cualquier_byte(self):
        """Corta la conexion en muchos puntos distintos de la subida y de la bajada: el audio que llega es
        siempre el mismo y el texto sale una sola vez."""
        x = voz_falsa(1.5)
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            v = comun.carpeta() / "ref"
            await self.bien(await dictar(x, s.puerto, volcar=v))
            ref = audio.adpcm_a_pcm(v.read_bytes(), len(x))
            f.pedidos.clear()
            sube = [1, 27, 28, 29, 67, 68, 500, 1200, 3000, 5555, 9000, 12000, 12400, 12600]
            baja = [1, 19, 20, 21, 47, 48, 70, 90, 110, 150, 200, 260]

            async def uno(**falla):
                async with Proxy(s.puerto, falla, {**falla, **{k: v * 2 for k, v in falla.items()}}, {}) as p:
                    r = await dictar(x, p.mio)
                    await self.bien(r)
                    self.assertEqual(r["bytes"], len(x) // 2)
            for grupo in ([dict(cortar_sube=n) for n in sube], [dict(cortar_baja=n, rst=1) for n in baja]):
                await asyncio.gather(*(uno(**k) for k in grupo))
            for p in f.pedidos:
                np.testing.assert_array_equal(pcm_de(p["wav"]), ref)
            self.assertLessEqual(len(f.pedidos), len(sube) + len(baja), "cada dictado se transcribe una sola vez")

    async def test_red_pesima(self):
        x = voz_falsa(1.5)
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            async with Proxy(s.puerto, {"trozo": 1}) as p1, Proxy(s.puerto, {"trozo": 7, "demora": 0.0005}) as p2, \
                    Proxy(s.puerto, {"demora": 0.08}) as p3, Proxy(s.puerto, {"rechazar": 1}, {"rechazar": 1}, {}) as p4:
                rs = await asyncio.gather(*(dictar(x, p.mio, factor=10) for p in (p1, p2, p3, p4)))
            for r in rs:
                await self.bien(r)
            self.assertGreaterEqual(rs[3]["aperturas"], 3)

    async def test_respuestas_que_no_llegan(self):
        """La red queda muda sin cortarse (tipico de 4G): el telefono lo nota, vuelve y recibe el texto ya hecho."""
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            async with Proxy(s.puerto, {"negro_baja": 100}, {}) as p:
                r = await dictar(voz_falsa(1.5), p.mio, factor=30)
            await self.bien(r)
            self.assertEqual(len(f.pedidos), 1)
            self.assertEqual(r["aperturas"], 2)

    async def test_cambio_de_servidor_a_mitad_del_dictado(self):
        x = voz_falsa(2.0)
        async with MotorFalso(("ok", "no")) as f1, MotorFalso(("ok", BIEN)) as f2, Arnes(http(f1)) as a, Arnes(http(f2)) as b:
            async with Proxy(a.puerto, {"cortar_sube": 6000}, {"rechazar": 1}) as p:
                r = await dictar(x, p.mio, b.puerto, volcar=comun.carpeta() / "sw")
            await self.bien(r)
            self.assertEqual(len(f1.pedidos), 0)
            np.testing.assert_array_equal(pcm_de(f2.pedidos[0]["wav"]),
                                          audio.adpcm_a_pcm((comun.carpeta() / "sw").read_bytes(), len(x)))

    async def test_texto_largo_en_partes_aunque_se_corte_en_el_medio(self):
        largo = " ".join(f"palabra{i} niñez" for i in range(160))[:2590] + " ¡fin!"
        self.assertGreater(len(largo), 2400)
        async with MotorFalso(("ok", largo)) as f, Arnes(http(f)) as s:
            x, turno = voz_falsa(90.0), asyncio.Semaphore(2)     # acelerado: mas de dos a la vez no llegan a tiempo

            async def uno(corte):
                async with turno, Proxy(s.puerto, *([{"cortar_texto": corte}, {}] if corte else [{}])) as p:
                    r = await dictar(x, p.mio, factor=20, ring=1000000)
                    self.assertEqual((r["estado"], r["texto"]), (LISTO, largo), (corte, r["error"]))
                    self.assertEqual(p.n, 2 if corte else 1)
            await asyncio.gather(*map(uno, (0, 5, 1310, 2700)))
        self.assertEqual(len(f.pedidos), 4, "cada corte se resuelve sin transcribir de nuevo")

    async def test_servidor_caido_y_reintento_del_mismo_audio(self):
        async with MotorFalso(("ok", BIEN)) as f:
            async with Arnes(http(f)) as s:
                async with Proxy(s.puerto, *[{"rechazar": 1}] * 6, {}) as p:
                    r = await dictar(voz_falsa(1.0), p.mio, factor=40, plazo_ms=4000, reintentos=20)
                    await self.bien(r)
            r = await dictar(voz_falsa(0.6), 1, factor=60, plazo_ms=5000)
            self.assertEqual((r["estado"], r["error"]), (ERROR, E_RED))

    async def test_clave_mala_y_telefono_desconocido(self):
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            r = await dictar(voz_falsa(1.0), s.puerto, psk=bytes(32), factor=40)
            self.assertEqual((r["estado"], r["error"]), (ERROR, E_CLAVE))
            self.assertEqual((len(f.pedidos), len(s.almacen.d)), (0, 0))
            s.cfg.claves.clear()
            r = await dictar(voz_falsa(1.0), s.puerto, factor=40)
            self.assertEqual((r["estado"], r["error"]), (ERROR, E_CLAVE))

    async def test_silencio_corto_y_microfono(self):
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            ruido = (np.random.default_rng(1).standard_normal(32000) * 15).astype(np.int16)
            r = await dictar(ruido, s.puerto)
            self.assertEqual((r["estado"], r["error"], len(f.pedidos)), (ERROR, E_SIN_VOZ, 0))
            r = await dictar(voz_falsa(0.1), s.puerto)
            self.assertEqual((r["estado"], r["error"]), (ERROR, E_SIN_VOZ))
            r = await dictar(np.zeros(0, np.int16), s.puerto, mic_falla=0)
            self.assertEqual((r["estado"], r["error"]), (ERROR, E_SIN_VOZ))
            r = await dictar(voz_falsa(2.0), s.puerto, mic_falla=16000)       # se muere a mitad: sirve lo grabado
            self.assertEqual((r["estado"], r["texto"]), (LISTO, BIEN))
            self.assertGreaterEqual(r["muestras"], 16000)

    async def test_reintentar_tras_sin_voz_fuerza_la_transcripcion(self):
        ruido = (np.random.default_rng(1).standard_normal(32000) * 15).astype(np.int16)
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            await self.bien(await dictar(ruido, s.puerto, reintentos=1))

    async def test_memoria_llena(self):
        x = voz_falsa(2.0)
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            r = await dictar(x, s.puerto, ring=6000, factor=8)     # con red: se libera lo confirmado
            await self.bien(r)
            self.assertEqual(r["muestras"], len(x))
            self.assertGreater(r["base"], 0)
            async with Proxy(s.puerto, *[{"rechazar": 1}] * 5, {}) as p:   # sin red: transcribe lo que entro
                r = await dictar(x, p.mio, ring=6000, factor=20)
            self.assertEqual((r["estado"], r["error"], r["bytes"]), (LISTO, E_LLENO, 6000))

    async def test_ningun_servidor_tiene_el_principio(self):
        """El telefono ya solto lo confirmado, el primer servidor se reinicio y el segundo nunca lo tuvo: avisa
        que hay que repetir, en vez de insistir para siempre."""
        x = voz_falsa(3.0)
        async with MotorFalso(("ok", "no")) as f1, MotorFalso(("ok", "no")) as f2, Arnes(http(f1)) as a, Arnes(http(f2)) as b:
            async def reinicio():
                while not a.almacen.d or a.abiertas:
                    await asyncio.sleep(0.001)
                a.almacen.d.clear()
            async with Proxy(a.puerto, {"cortar_sube": 15000}, {}) as p:
                t = asyncio.create_task(reinicio())
                r = await dictar(x, p.mio, b.puerto, ring=6000, factor=8, plazo_ms=60000, reintentos=3)
                await t
            self.assertEqual((r["estado"], r["error"]), (ERROR, E_PERDIDO), r)
            self.assertEqual((len(f1.pedidos), len(f2.pedidos)), (0, 0))

    async def test_el_servidor_que_tiene_el_principio_tarda_en_volver(self):
        """El segundo no lo tiene, pero el primero vuelve despues de varias fallas: no se pierde nada."""
        x = voz_falsa(3.0)
        async with MotorFalso(("ok", BIEN)) as f1, MotorFalso(("ok", "no")) as f2, Arnes(http(f1)) as a, Arnes(http(f2)) as b:
            async with Proxy(a.puerto, {"cortar_sube": 15000}, *[{"rechazar": 1}] * 6, {}) as p:
                r = await dictar(x, p.mio, b.puerto, ring=13000, factor=8, plazo_ms=60000)
            await self.bien(r)
            self.assertGreater(r["base"], 0, "habia soltado el principio")
            self.assertEqual((len(f1.pedidos), len(f2.pedidos)), (1, 0))

    async def test_tope_de_tiempo_y_cancelar(self):
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            r = await dictar(voz_falsa(3.0), s.puerto, max_ms=1000)
            await self.bien(r)
            self.assertLess(r["muestras"], 24000)
            n = len(f.pedidos)
            r = await dictar(voz_falsa(3.0), s.puerto, cancelar_ms=1500, factor=10)
            self.assertEqual(r["estado"], IDLE)
            await asyncio.sleep(0.1)
            self.assertEqual((len(f.pedidos), len(s.almacen.d)), (n, 0), "cancelar borra el audio del servidor")

    async def test_varios_dictados_seguidos_y_simultaneos(self):
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f), dictados_por_minuto=100) as s:
            rs = await dictar(voz_falsa(0.6), s.puerto, repetir=6)
            for r in rs:
                await self.bien(r)
            for r in await asyncio.gather(*(dictar(voz_falsa(0.8, semilla=i), s.puerto) for i in range(10))):
                await self.bien(r)
            self.assertEqual(len(f.pedidos), 16)


class MotoresPorRed(unittest.IsolatedAsyncioTestCase):
    async def test_fallas_del_primer_motor(self):
        """Error 500, 429, lentitud, basura, corte e invento: en todos los casos contesta el segundo motor."""
        x = voz_falsa(1.0)
        planes = {"500": ("http", 500), "429": ("http", 429, {"Retry-After": "120"}), "401": ("http", 401),
                  "lento": ("tarda", 5, "tarde"), "basura": ("basura",), "corte": ("corta",), "vacio": ("ok", ""),
                  "invento": ("ok", "Subtítulos realizados por la comunidad de Amara.org"),
                  "bucle": ("ok", "no " * 30)}
        for nombre, plan in planes.items():
            async with MotorFalso(plan) as f1, MotorFalso(("ok", BIEN)) as f2:
                m1 = http(f1, "uno")
                async with Arnes(m1, http(f2, "dos")) as s:
                    r = await dictar(x, s.puerto)
                    self.assertEqual((r["estado"], r["texto"]), (LISTO, BIEN), (nombre, r))
                    if nombre in ("429", "401"):
                        self.assertEqual(m1.corta.estado, "abierto", nombre)
                        n = len(f1.pedidos)
                        await dictar(x, s.puerto)
                        self.assertEqual(len(f1.pedidos), n, "no se insiste mientras pidio esperar")

    async def test_todo_internet_caido_queda_el_motor_local(self):
        async with MotorFalso(("http", 503)) as f:
            local = MotorLocal("local", "falso", opciones={"texto": BIEN})
            async with Arnes(http(f), local) as s:
                for _ in range(5):
                    r = await dictar(voz_falsa(0.6), s.puerto)
                    self.assertEqual((r["estado"], r["texto"]), (LISTO, BIEN))
                self.assertLessEqual(len(f.pedidos), 3, "tras 3 fallas seguidas se saltea")

    async def test_el_modelo_local_se_muere_y_revive(self):
        marca = comun.carpeta() / "murio"
        local = MotorLocal("local", "falso", opciones={"texto": BIEN, "morir_una_vez": str(marca)})
        async with Arnes(local) as s:
            r = await dictar(voz_falsa(0.6), s.puerto)
            self.assertEqual((r["estado"], r["texto"]), (LISTO, BIEN))
            self.assertTrue(marca.exists())
            self.assertGreaterEqual(local.reinicios, 1)

    async def test_sin_ningun_motor_avisa_y_se_puede_reintentar(self):
        async with MotorFalso(*[("http", 500)] * 40, ("ok", BIEN)) as f:
            m = http(f, corta=Cortacircuitos(fallas=99))
            async with Arnes(m, insistir_s=0.2) as s:
                r = await dictar(voz_falsa(0.6), s.puerto, factor=60, plazo_ms=3000)
                self.assertEqual((r["estado"], r["error"]), (ERROR, E_SERVIDOR))
                f.plan = [("ok", BIEN)]
                r = await dictar(voz_falsa(0.6), s.puerto)
                self.assertEqual(r["estado"], LISTO)

    async def test_texto_dudoso_espera_a_que_vuelva_el_otro_motor(self):
        malo = "Llego tarde. " * 8
        for plan, llega in ((("ok", BIEN), BIEN), (("http", 500), malo.strip())):     # vuelve; o no vuelve nunca
            async with MotorFalso(("ok", malo)) as a, MotorFalso(("http", 500), *[plan] * 40) as b:
                m = [http(a, "a"), http(b, "b", corta=Cortacircuitos(fallas=99))]
                async with Arnes(*m, insistir_s=1.6) as s:
                    r = await dictar(voz_falsa(8), s.puerto)
                    self.assertEqual((r["estado"], r["texto"]), (LISTO, llega))

    async def test_salud(self):
        def ver(p):
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{p}/salud") as r:
                    return r.status, json.loads(r.read())
            except urllib.error.HTTPError as e:
                return e.code, json.loads(e.read())
        async with MotorFalso(("http", 429, {"Retry-After": "60"})) as f, Arnes(http(f)) as s:
            p = s._web.addresses[0][1]
            self.assertEqual((await asyncio.to_thread(ver, p))[1]["estado"], "degradado")
            await dictar(voz_falsa(0.6), s.puerto, factor=60, plazo_ms=3000)
            cod, d = await asyncio.to_thread(ver, p)
            self.assertEqual((cod, d["estado"]), (503, "caido"))
            self.assertNotIn(PSK.hex(), json.dumps(d))

    async def test_salud_dice_que_falta(self):
        """Con el motor principal sin clave el dictado anda, pero no con la precision esperada: que se vea."""
        async def ver(s):
            async with aiohttp.ClientSession() as c, c.get(f"http://127.0.0.1:{s._web.addresses[0][1]}/salud") as r:
                return await r.json()

        async def listo(m):
            for _ in range(200):
                if m.listo:
                    return
                await asyncio.sleep(0.02)
        async with MotorFalso(("http", 401)) as f:
            l = MotorLocal("local", "falso", opciones={"texto": BIEN})
            async with Arnes(MotorHTTP("groq", f.url, "m", clave_env="VD_FALTA_KEY"), l) as s:
                await listo(l)
                d = await ver(s)
                self.assertEqual((d["estado"], d["avisos"]), ("degradado", ["groq: falta la variable VD_FALTA_KEY"]))
            l = MotorLocal("local", "falso", opciones={"texto": BIEN})
            async with Arnes(http(f, "groq"), l) as s:
                await listo(l)
                d = await ver(s)
                self.assertEqual((d["estado"], d["avisos"]), ("bien", []))
                self.assertEqual((await dictar(voz_falsa(0.6), s.puerto))["texto"], BIEN)
                d = await ver(s)
                self.assertEqual((d["estado"], d["avisos"]), ("degradado", ["groq: 401"]), "clave mala")
            l = MotorLocal("local", "falso", opciones={"texto": BIEN})
            async with Arnes(http(f, "groq", usd_por_hora=1, presupuesto_usd_mes=1), l) as s:
                await listo(l)
                s.cadena.gasto.usd["groq"] = 2.0; s.cadena.gasto.mes = time.strftime("%Y-%m")
                d = await ver(s)
                self.assertEqual((d["estado"], d["avisos"]), ("degradado", ["groq: llego al tope de gasto del mes"]))

    async def test_vigilar_no_muere_si_no_puede_lanzar_el_proceso(self):
        l = MotorLocal("local", "falso", opciones={"texto": BIEN})
        real, veces = asyncio.create_subprocess_exec, []

        async def falla(*a, **k):
            veces.append(1)
            if len(veces) == 1:
                raise BlockingIOError("sin procesos libres")
            return await real(*a, **k)
        dormir = asyncio.sleep
        with unittest.mock.patch("vd_servidor.motores.asyncio.create_subprocess_exec", falla), \
                unittest.mock.patch("vd_servidor.motores.asyncio.sleep", lambda s: dormir(min(s, 0.02))):
            t = asyncio.create_task(l.vigilar())
            for _ in range(150):
                if l.listo:
                    break
                await dormir(0.02)
        self.assertTrue(l.listo)
        t.cancel()
        await asyncio.gather(t, return_exceptions=True)
        await l.cerrar()

    async def test_un_pedido_que_ya_no_espera_nadie_no_ocupa_al_modelo(self):
        l = MotorLocal("local", "falso", opciones={"texto": BIEN, "tarda": 0.3})
        await l.iniciar()
        try:
            a = audio.Audio(voz_falsa(0.5), 16000)
            ts = [asyncio.create_task(l.transcribir(a, "es", "")) for _ in range(6)]
            await asyncio.sleep(0.1)
            for t in ts[:5]:
                t.cancel()
            t0 = time.monotonic()
            self.assertEqual(await ts[5], BIEN)
            self.assertLess(time.monotonic() - t0, 0.9, "se salteo a los abandonados")
        finally:
            await l.cerrar()

    async def test_el_modelo_que_se_cae_solo_se_repone_sin_esperar_un_dictado(self):
        l = MotorLocal("local", "falso", opciones={"texto": BIEN})
        real = asyncio.sleep
        async with Arnes(l):
            while not l.listo:
                await real(0.02)
            with unittest.mock.patch("vd_servidor.motores.asyncio.sleep", lambda s: real(min(s, 0.05))):
                viejo = l._p
                viejo.kill()
                await viejo.wait()
                self.assertFalse(l.listo)
                for _ in range(150):
                    if l.listo:
                        break
                    await real(0.02)
            self.assertTrue(l.listo and l._p is not viejo)

    async def test_si_el_servidor_se_cuelga_el_proceso_termina(self):
        """Docker reinicia lo que se cae, no lo que se cuelga."""
        codigos = []
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            t = s.cuidar_pulso(plazo=0.3, cada=0.05, salir=codigos.append)
            for _ in range(8):
                s.pulso = time.monotonic()
                await asyncio.sleep(0.05)
            self.assertEqual(codigos, [])
            time.sleep(0.6)                          # el lazo trabado
            t.join(1)
            self.assertEqual(codigos, [70])

    async def test_evaluar_espera_el_limite_y_no_descarta_al_motor(self):
        d = comun.carpeta() / "voz"
        d.mkdir(exist_ok=True)
        for i in range(3):
            (d / f"{i}.wav").write_bytes(audio.Audio(voz_falsa(0.6, semilla=i, rate=48000), 48000).wav())
            (d / f"{i}.txt").write_text("Llegás a las 8, yo salgo ahora")
        from vd_servidor import evaluar
        from vd_servidor.__main__ import nueva_clave
        async with MotorFalso(("ok", BIEN), ("http", 429, {"Retry-After": "0.1"}), ("ok", BIEN)) as f:
            nueva_clave(d / "telefonos.json", "x")
            (d / "c.toml").write_text(f'[[motor]]\ntipo="http"\nnombre="nube"\nurl="{f.url}"\nmodelo="m"')
            sal = io.StringIO()
            with contextlib.redirect_stdout(sal), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(await evaluar.evaluar(d / "c.toml", d), 0)
            self.assertRegex(sal.getvalue(), r"nube +error +0\.0 %")
            (d / "2.txt").write_bytes("Llegás a las 8, yo salgo ahora".encode("cp1252"))     # Bloc de notas en ANSI
            (d / "1.wav").write_bytes(b"RIFF roto")
            sal = io.StringIO()
            with contextlib.redirect_stdout(sal), contextlib.redirect_stderr(io.StringIO()) as err:
                self.assertEqual(await evaluar.evaluar(d / "c.toml", d), 0)
            self.assertRegex(sal.getvalue(), r"2 audios[\s\S]*nube +error +0\.0 %")
            self.assertIn("1.wav: lo salteo", err.getvalue())
            self.assertEqual(len(pcm_de(f.pedidos[0]["wav"])), 9600, "llego a 16 kHz")
            self.assertFalse((d / "gasto.json").exists(), "evaluar no debe descontar del presupuesto mensual")

    async def test_websocket_auto_detect(self):
        """El servidor detecta GET Upgrade WebSocket y habla VD1 dentro de marcos binarios (incluido Ping/Pong)."""
        import base64, hashlib, os, struct
        from vd_servidor.cripto import MAGIA, Canal, claves_sesion
        from vd_servidor.sesion import M_AUDIO, M_FIN, M_READY, M_RESULT, M_START, M_START_OK
        import zlib
        def ws_send(payload: bytes, op: int = 2) -> bytes:
            mask = os.urandom(4)
            n = len(payload)
            hdr = bytes([0x80 | op]) + (bytes([0x80 | n]) if n < 126 else struct.pack("!BH", 0xFE, n)) + mask
            return hdr + bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
        async def ws_recv(reader: asyncio.StreamReader) -> tuple[int, bytes]:
            h = await asyncio.wait_for(reader.readexactly(2), 5)
            op = h[0] & 0x0F
            l7 = h[1] & 0x7F
            n = struct.unpack("!H", await reader.readexactly(2))[0] if l7 == 126 else (
                struct.unpack("!Q", await reader.readexactly(8))[0] if l7 == 127 else l7)
            return op, await asyncio.wait_for(reader.readexactly(n), 5)
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
            r, w = await asyncio.open_connection("127.0.0.1", s.puerto)
            try:
                key = base64.b64encode(os.urandom(16))
                req = (b"GET /vd1 HTTP/1.1\r\nHost: dictado.locksuite.download:8080\r\n"
                       b"Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
                       b"\r\nSec-WebSocket-Version: 13\r\n\r\n")
                w.write(req)
                await w.drain()
                hdr = await asyncio.wait_for(r.readuntil(b"\r\n\r\n"), 5)
                self.assertIn(b"101 Switching Protocols", hdr)
                exp_acc = base64.b64encode(hashlib.sha1(key + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest())
                self.assertIn(exp_acc, hdr)
                # Ping -> Pong
                w.write(ws_send(b"hi", op=9))
                await w.drain()
                op, pl = await ws_recv(r)
                self.assertEqual((op, pl), (0x0A, b"hi"))
                # Full VD1 handshake + audio + FIN over WS
                nc = os.urandom(16)
                w.write(ws_send(MAGIA + ID + nc))
                await w.drain()
                op, b = await ws_recv(r)
                self.assertEqual((op, b[:4]), (2, MAGIA))
                ns = b[4:20]
                kc, ks = claves_sesion(PSK, ID, nc, ns)
                tx, rx = Canal(kc), Canal(ks)
                ln = struct.unpack_from("<H", b, 20)[0]
                ready = rx.descifrar(b[20:22], b[22:22 + ln])
                self.assertEqual(ready[0], M_READY)
                pcm = voz_falsa(0.5).tobytes()
                w.write(ws_send(tx.cifrar(bytes([M_START]) + os.urandom(16) + bytes([2, 0]) + b"es")))
                await w.drain()
                op, b = await ws_recv(r)
                ln = struct.unpack_from("<H", b, 0)[0]
                self.assertEqual(rx.descifrar(b[:2], b[2:2 + ln])[0], M_START_OK)
                for off in range(0, len(pcm), 1024):
                    w.write(ws_send(tx.cifrar(struct.pack("<BI", M_AUDIO, off) + pcm[off:off + 1024])))
                w.write(ws_send(tx.cifrar(struct.pack("<BIII", M_FIN, len(pcm), zlib.crc32(pcm), len(pcm) // 2))))
                await w.drain()
                texto = ""
                for _ in range(20):
                    op, b = await ws_recv(r)
                    self.assertEqual(op, 2)
                    buf = bytearray(b)
                    while buf:
                        ln = struct.unpack_from("<H", buf, 0)[0]
                        msg = rx.descifrar(bytes(buf[:2]), bytes(buf[2:2 + ln]))
                        del buf[:2 + ln]
                        if msg[0] == M_RESULT:
                            n_ch = struct.unpack_from("<H", msg, 3)[0]
                            texto += msg[5:5 + n_ch * 2].decode("utf-16-le")
                    if texto:
                        break
                self.assertEqual(texto, BIEN)
            finally:
                w.close()
                await w.wait_closed()

    async def test_acompanar_conexion_cerrada_sin_error(self):
        """Si la conexion se cierra mientras el motor tarda, _acompanar termina limpio sin excepciones."""
        async with MotorFalso(("tarda", 0.3, BIEN)) as f, Arnes(http(f)) as s:
            async with Proxy(s.puerto, {"cortar_baja": 100}, {}) as p:
                r = await dictar(voz_falsa(0.5), p.mio, factor=40, plazo_ms=1500)
                self.assertIn(r["estado"], (LISTO, ERROR))

    async def test_no_se_registra_ni_texto_ni_audio(self):
        with self.assertLogs("vd", "INFO") as c:
            async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f)) as s:
                await dictar(voz_falsa(0.8), s.puerto)
        todo = "\n".join(c.output)
        self.assertIn("motor=nube", todo)
        for prohibido in ("Llegás", "salgo", PSK.hex(), ID.hex()):
            self.assertNotIn(prohibido, todo)


class Abuso(unittest.IsolatedAsyncioTestCase):
    async def test_limites(self):
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f), conexiones_por_ip=3, fallos_por_ip=5, dictados_por_minuto=2) as s:
            cs = [await asyncio.open_connection("127.0.0.1", s.puerto) for _ in range(5)]
            await asyncio.sleep(0.05)
            self.assertEqual(s.abiertas, 3)
            for _, w in cs:
                w.close()
            await asyncio.sleep(0.05)
            for _ in range(2):
                self.assertEqual((await dictar(voz_falsa(0.6), s.puerto))["estado"], LISTO)
            r = await dictar(voz_falsa(0.6), s.puerto, factor=60, plazo_ms=2000)
            self.assertEqual((r["estado"], len(f.pedidos)), (ERROR, 2))
            for _ in range(6):
                _, w = await asyncio.open_connection("127.0.0.1", s.puerto)
                w.write(b"GET / HTTP/1.1\r\n\r\n")
                await asyncio.sleep(0.02)
                w.close()
            r2, w = await asyncio.open_connection("127.0.0.1", s.puerto)
            self.assertEqual(await asyncio.wait_for(r2.read(), 1), b"")
            w.close()

    async def test_el_que_se_paso_del_limite_no_echa_a_otro(self):
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f), conexiones_max=3, conexiones_por_ip=3) as s:
            cs = [await asyncio.open_connection("127.0.0.1", s.puerto) for _ in range(9)]
            await asyncio.sleep(0.05)
            for r, _ in cs[:3]:
                self.assertFalse(r.at_eof(), "las tres primeras siguen")
            self.assertEqual((s.abiertas, s.cuenta["rechazadas"]), (3, 6))
            for _, w in cs:
                w.close()

    async def test_conexiones_mudas_no_dejan_afuera_al_telefono(self):
        async with MotorFalso(("ok", BIEN)) as f, Arnes(http(f), conexiones_max=6, conexiones_por_ip=1000) as s:
            cs = [await asyncio.open_connection("127.0.0.1", s.puerto) for _ in range(20)]
            await asyncio.sleep(0.05)
            self.assertLessEqual(s.abiertas, 7)
            self.assertEqual((await dictar(voz_falsa(0.6), s.puerto))["texto"], BIEN)
            for _, w in cs:
                w.close()
            await asyncio.sleep(0.1)
            self.assertEqual((s.abiertas, len(s.sin_clave)), (0, 0))


if __name__ == "__main__":
    unittest.main()
