"""La cadena de motores por dentro: orden, ventaja, cortesia, cortacircuitos, presupuesto, limpieza del texto
y lectura de la configuracion. Todo sin red."""
import asyncio
import json
import os
import tempfile
import time
import unittest
from pathlib import Path

import comun
import numpy as np
from vd_servidor import motores, texto
from vd_servidor.__main__ import nueva_clave
from vd_servidor.audio import Audio, remuestrear
from vd_servidor.cripto import claves_telefono
from vd_servidor.config import ConfigInvalida, leer, leer_claves
from vd_servidor.motores import Cadena, Cortacircuitos, Gasto, Motor, MotorError, SinMotores, SinVoz

AUDIO = Audio(comun.voz_falsa(3.0), 16000)


class M(Motor):
    """Motor de mentira: contesta `que` (texto o excepcion) despues de `tarda` segundos."""

    def __init__(self, nombre, que, tarda=0.0, piso=False, **kw):
        super().__init__(nombre, **kw)
        self.que, self.tarda, self.piso, self.pedidos, self.cancelados = que, tarda, piso, 0, 0

    async def transcribir(self, a, idioma, pista):
        self.pedidos += 1
        try:
            await asyncio.sleep(self.tarda)
        except asyncio.CancelledError:
            self.cancelados += 1
            raise
        if isinstance(self.que, Exception):
            raise self.que
        return self.que


def correr(cadena, voz=2.5):
    t0 = time.monotonic()
    a = AUDIO if voz <= 3 else Audio(np.zeros(int(voz * 16000), np.int16), 16000)
    r = asyncio.run(cadena.transcribir(a, voz))
    return r, time.monotonic() - t0


class Orden(unittest.TestCase):
    def test_usa_el_primero_y_no_gasta_en_los_demas(self):
        a, b = M("a", "hola, soy a"), M("b", "hola, soy b")
        r, _ = correr(Cadena([a, b], ventaja=0.2))
        self.assertEqual((r.motor, r.texto, b.pedidos), ("a", "hola, soy a", 0))

    def test_si_falla_pasa_al_siguiente_sin_esperar(self):
        a, b, c = M("a", MotorError("500")), M("b", MotorError("503")), M("c", "acá estoy")
        r, dt = correr(Cadena([a, b, c], ventaja=5.0))
        self.assertEqual(r.motor, "c")
        self.assertLess(dt, 0.5)

    def test_si_tarda_larga_el_segundo_y_gana_el_que_contesta(self):
        a, b = M("a", "tarde", tarda=3.0), M("b", "a tiempo", tarda=0.05)
        r, dt = correr(Cadena([a, b], ventaja=0.1, cortesia=0.05))
        self.assertEqual((r.motor, a.cancelados), ("b", 1))
        self.assertLess(dt, 0.6)
        self.assertEqual((a.corta.estado, a.corta.seguidas), ("cerrado", 0), "perder la carrera no es una falla")

    def test_cortesia_prefiere_al_mejor_si_llega_apenas_despues(self):
        a, b = M("a", "el preciso", tarda=0.25), M("b", "el rápido", tarda=0.02)
        r, _ = correr(Cadena([a, b], ventaja=0.1, cortesia=0.5))
        self.assertEqual(r.motor, "a")

    def test_texto_inventado_no_se_acepta(self):
        a, b = M("a", "Subtítulos realizados por la comunidad de Amara.org"), M("b", "llego a las 8")
        r, _ = correr(Cadena([a, b]))
        self.assertEqual((r.motor, r.texto), ("b", "llego a las 8"))
        self.assertEqual(a.corta.estado, "cerrado")

    def test_nadie_entiende_es_sin_voz_y_todos_caidos_es_sin_motores(self):
        with self.assertRaises(SinVoz):
            correr(Cadena([M("a", ""), M("b", " ... ")]))
        with self.assertRaises(SinMotores):
            correr(Cadena([M("a", MotorError("500")), M("b", MotorError("500"))]))
        with self.assertRaises(SinMotores):          # habia voz de sobra y uno fallo: es para reintentar
            correr(Cadena([M("a", ""), M("b", MotorError("500"))]))

    def test_un_error_de_programa_en_un_motor_no_tumba_la_cadena(self):
        with self.assertLogs("vd.motores", "ERROR"):
            r, _ = correr(Cadena([M("a", ZeroDivisionError()), M("b", "sigo andando")]))
        self.assertEqual(r.motor, "b")

    def test_un_servicio_colgado_deja_de_demorar_cada_dictado(self):
        a, b = M("a", "nunca", tarda=30), M("b", "listo")
        c = Cadena([a, b], ventaja=0.1, cortesia=0.02)
        self.assertEqual([correr(c)[0].motor for _ in range(5)], ["b"] * 5)
        self.assertEqual((a.pedidos, a.corta.estado, a.ultimo_error), (3, "abierto", "tarda demasiado"))
        self.assertLess(correr(c)[1], 0.05)

    def test_el_local_que_todavia_carga_no_demora_a_nadie(self):
        a, l, b = M("a", MotorError("500")), M("local", "tarde", tarda=9, piso=True), M("b", "yo sí")
        l.listo = False
        r, dt = correr(Cadena([a, l, b], ventaja=5))
        self.assertEqual((r.motor, l.pedidos), ("b", 0))
        self.assertLess(dt, 0.5)
        l.tarda = 0
        self.assertEqual(correr(Cadena([l]))[0].motor, "local", "si es el unico, se lo espera")

    def test_poco_texto_pide_segunda_opinion_pero_no_se_tira(self):
        a, b = M("a", "Hola"), M("b", "Hola, te cuento que mañana no puedo ir porque tengo turno con el médico")
        self.assertEqual(correr(Cadena([a, b]), voz=12)[0].motor, "b")
        self.assertEqual(correr(Cadena([M("a", "Dale"), M("b", "Dale.")]), voz=12)[0].texto, "Dale", "ruido de fondo: vale lo que hay")
        self.assertEqual(correr(Cadena([M("a", "Dale"), M("b", MotorError("500"))]), voz=12)[0].texto, "Dale")

    def test_lo_que_parece_invento_vale_si_dos_coinciden_o_cuadra(self):
        feliz = "Feliz cumple, " * 6 + "te quiero mucho, nos vemos el sábado a la noche"
        for t, voz in (("Hasta la próxima", 0.9), ("Más información en www.anses.gob.ar", 2.5), (feliz, 8), ("Gracias por su atención", 1.2)):
            self.assertEqual(correr(Cadena([M("a", t), M("b", t + ".")]), voz=voz)[0].texto, t, "dos coinciden")
            c = Cadena([M("a", t), M("b", MotorError("500"))])
            with self.assertRaises(SinMotores) as e:          # el otro puede volver: insistir antes de creerle a uno solo
                correr(c, voz=voz)
            self.assertEqual(e.exception.respaldo.texto, t)
            self.assertEqual(correr(Cadena([M("a", t)]), voz=voz)[0].texto, t, "es el unico motor, y cuadra")
        with self.assertRaises(SinVoz):              # 8 s de ruido: ni coinciden ni cuadra
            correr(Cadena([M("a", "Música"), M("b", "Gracias por su atención.")]), voz=5.5)
        with self.assertRaises(SinVoz):
            correr(Cadena([M("a", "Gracias por ver el video."), M("b", "¡Gracias por ver el vídeo!")]), voz=8)
        self.assertEqual(correr(Cadena([M("a", "Dale"), M("b", "Gracias por ver el video."), M("c", "Dale")]), voz=8)[0].texto, "Dale")

    def test_la_despedida_de_un_video_se_saca_solo_si_nadie_mas_la_escucho(self):
        con, sin = "Te mandé el del acto. Gracias por ver el video.", "Te mandé el del acto."
        t = lambda *ms: correr(Cadena([M(str(i), x) for i, x in enumerate(ms)]), voz=3.5)[0].texto
        self.assertEqual(t(con, con), con, "los dos la escucharon: se dijo")
        otro = "Te mande el del acto. ¡Gracias por ver el video!"
        self.assertEqual(t(con, otro), con, "escrito distinto, pero tambien la escucho")
        self.assertEqual(t(con, sin), sin)
        self.assertEqual(t(con), sin, "uno solo: es el invento mas comun")
        self.assertEqual(t(con, MotorError("500")), sin)
        for corto in ("Gracias por ver mi video.", "Nos vemos en el próximo video."):
            self.assertEqual(correr(Cadena([M("a", corto), M("b", corto)]), voz=1.6)[0].texto, corto)

    def test_repetir_la_pista_no_es_transcribir(self):
        from vd_servidor.config import PISTA
        c = Cadena([M("a", PISTA), M("b", "¿Venís hoy?")])
        r = asyncio.run(c.transcribir(AUDIO, 2.5, pista=PISTA))
        self.assertEqual(r.motor, "b")

    def test_plazo_vencido(self):
        a = M("a", "nunca", tarda=30, plazo=-0.6)    # 3 s de audio suman 0,75 s de plazo
        r, dt = correr(Cadena([a, M("b", "listo")], ventaja=9))
        self.assertEqual((r.motor, a.ultimo_error), ("b", "sin respuesta a tiempo"))
        self.assertLess(dt, 1)

    def test_todos_cortados_igual_se_intenta(self):
        a = M("a", "volví")
        a.corta.mal(espera=500)
        r, _ = correr(Cadena([a]))
        self.assertEqual((r.motor, a.corta.estado), ("a", "cerrado"))

    def test_el_piso_local_nunca_se_corta(self):
        p = M("local", "yo siempre", piso=True)
        for _ in range(9):
            p.corta.mal()
        r, _ = correr(Cadena([M("a", MotorError("500")), p]))
        self.assertEqual(r.motor, "local")

    def test_mil_dictados_con_fallas_al_azar(self):
        """Los de internet fallan 7 de cada 10 veces de todas las formas; con el piso local salen los 1000."""
        import random
        az = random.Random(7)

        class Loco(M):
            async def transcribir(self, a, idioma, pista):
                await asyncio.sleep(0)
                if az.random() < 0.7:
                    raise az.choice([MotorError("500"), MotorError("429", espera=0.001, cuota=True), MotorError("x"), OSError()])
                return "texto bueno"

        async def todo():
            import logging
            logging.disable(logging.CRITICAL)
            try:
                c = Cadena([Loco("a", ""), Loco("b", ""), M("local", "texto bueno", piso=True)])
                for m in c.motores[:2]:
                    m.corta = Cortacircuitos(base=0.0005, tope=0.002)
                return await asyncio.gather(*(c.transcribir(AUDIO, 2.5) for _ in range(1000)))
            finally:
                logging.disable(logging.NOTSET)
        r = asyncio.run(todo())
        self.assertEqual({x.texto for x in r}, {"texto bueno"})
        self.assertGreater(len({x.motor for x in r}), 1)


class Corta(unittest.TestCase):
    def setUp(self):
        self.t = 1000.0
        self.c = Cortacircuitos(fallas=3, base=10, tope=100, reloj=lambda: self.t)

    def test_ciclo_completo(self):
        c = self.c
        c.mal(); c.mal()
        self.assertTrue(c.permite())
        c.mal()
        self.assertFalse(c.permite())
        self.t += 13
        self.assertTrue(c.permite())
        c.tomar()
        self.assertFalse(c.permite(), "una sola prueba por vez")
        c.mal()
        self.t += 13
        self.assertFalse(c.permite(), "la segunda espera es mas larga")
        self.t += 12
        self.assertTrue(c.permite())
        c.tomar(); c.bien()
        self.assertEqual((c.estado, c.seguidas), ("cerrado", 0))

    def test_tope(self):
        for _ in range(60):
            self.c.mal(); self.t = max(self.t, self.c.abierto_hasta)
        self.c.tomar(); self.c.mal()
        self.assertLessEqual(self.c.abierto_hasta - self.t, 120)

    def test_retry_after(self):
        self.c.mal(espera=47)
        self.t += 46.5
        self.assertFalse(self.c.permite())
        self.t += 1
        self.assertTrue(self.c.permite())
        self.assertEqual(motores._espera_de({"retry-after": "7.66"}), 7.66)
        self.assertEqual(motores._espera_de({"retry-after": "Wed, 21 Oct 2015 07:28:00 GMT"}), 0.0)
        self.assertIsNone(motores._espera_de({"retry-after": "pronto"}))
        self.assertIsNone(motores._espera_de({}))

    def test_cancelar_una_prueba_no_la_deja_tomada(self):
        self.c.mal(espera=1); self.t += 2
        self.c.tomar(); self.c.soltar()
        self.assertTrue(self.c.permite())


class Presupuesto(unittest.TestCase):
    def test_al_agotarse_sigue_el_proximo_y_se_recuerda_al_reiniciar(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "gasto.json"
            caro = M("caro", "soy caro", usd_por_hora=3600, presupuesto_usd_mes=25, minimo_s=10)
            otro = M("otro", "soy otro")
            c = Cadena([caro, otro], gasto=Gasto(f))
            self.assertEqual([correr(c)[0].motor for _ in range(4)], ["caro", "caro", "caro", "otro"])
            self.assertAlmostEqual(json.loads(f.read_text())["usd"]["caro"], 30, msg="se factura un minimo de 10 s")
            self.assertEqual(correr(Cadena([caro, otro], gasto=Gasto(f)))[0].motor, "otro")
            f.write_text(json.dumps({"mes": "2020-01", "usd": {"caro": 99}}))
            self.assertEqual(correr(Cadena([caro, otro], gasto=Gasto(f)))[0].motor, "caro", "mes nuevo, cuenta nueva")
            f.write_text("{roto")
            with self.assertLogs("vd.motores", "WARNING"):
                self.assertEqual(Gasto(f).usd, {})


    def test_el_tope_se_respeta_aunque_no_quede_otro(self):
        caro = M("caro", "soy caro", usd_por_hora=3600, presupuesto_usd_mes=5)
        c = Cadena([caro])
        for _ in range(2):
            correr(c)
        with self.assertRaises(SinMotores):
            correr(c)
        self.assertEqual(caro.pedidos, 2)

    def test_lo_rechazado_no_se_cuenta_y_lo_que_no_contesto_si(self):
        for que, tarda, plazo, usd in ((MotorError("503"), 0, 12, 0), ("nunca", 9, -0.7, 3), ("ok", 0, 12, 3)):
            m = M("m", que, tarda=tarda, plazo=plazo, usd_por_hora=3600)
            c = Cadena([m])
            try:
                correr(c)
            except SinMotores:
                pass
            self.assertAlmostEqual(c.gasto.usd.get("m", 0), usd, msg=str(que))


class Audios(unittest.TestCase):
    def test_remuestreo(self):
        """Lo que entra queda igual; lo que no entra desaparece en vez de volverse ruido sobre la voz."""
        def nivel(x):
            return float(np.sqrt((x[2000:-2000].astype(float) ** 2).mean()))
        for de in (8000, 22050, 44100, 48000):
            t = np.arange(de) / de
            for f in (300, 1000, 3000, 9500, 15000):
                if f < de / 2:
                    y = remuestrear((10000 * np.sin(2 * np.pi * f * t)).astype(np.int16), de, 16000)
                    self.assertEqual(len(y), 16000)
                    if f < 8000:
                        self.assertAlmostEqual(nivel(y) / 7071, 1, delta=0.02, msg=(de, f))
                    else:
                        self.assertLess(nivel(y), 10, (de, f))
        self.assertEqual(len(remuestrear(np.zeros(0, np.int16), 8000, 16000)), 0)


class Texto(unittest.TestCase):
    def test_limpieza(self):
        for crudo, bien in [
            ("  Hola,   ¿cómo   andás ?  ", "Hola, ¿cómo andás?"),
            ("“Dale” — le dije… ¡qué más da!", '"Dale" - le dije... ¡qué más da!'),
            ("[Música] Llego tarde (risas)", "Llego tarde"),
            ("Nos vemos (en casa)", "Nos vemos (en casa)"),
            ("- Comprá leche", "Comprá leche"),
            ("-5 grados hace", "-5 grados hace"),
            ("Dale 😀 joya 👍🏽", "Dale joya"),
            ("Te aviso. Subtítulos por la comunidad de Amara.org", "Te aviso."),
            ("Poné los subtítulos en español que la comunidad los subió. Dale", "Poné los subtítulos en español que la comunidad los subió. Dale"),
            ("Más información en www.anses.gob.ar, fijate ahí", "Más información en www.anses.gob.ar, fijate ahí"),
            ("cafe\u0301 con n\u0303oquis", "café con ñoquis"),
            ("uno\n\n\ndos", "uno\ndos"),
            ("son $1.500,50 al 11-2345-6789", "son $1.500,50 al 11-2345-6789"),
        ]:
            self.assertEqual(texto.limpiar(crudo), bien)
            self.assertEqual(texto.limpiar(texto.limpiar(crudo)), texto.limpiar(crudo), "limpiar dos veces da lo mismo")

    def test_sin_despedida(self):
        for t, bien in (("Llego a las ocho. ¡Gracias por ver el video!", "Llego a las ocho."),
                        ("Mandame el link. No olvides suscribirte al canal. Nos vemos en el próximo video.", "Mandame el link."),
                        ("Gracias por ver el video de Tomi, está hermoso", None), ("Acordate de suscribirte al canal de Juan", None)):
            self.assertEqual(texto.sin_despedida(t), bien or t)
            self.assertEqual(texto.motivo_rechazo(t, 4, 3), texto.COLA if bien else None)

    def test_corta_en_palabra_entera(self):
        t = texto.limpiar("palabra " * 400)
        self.assertLessEqual(len(t), 2600)
        self.assertTrue(t.endswith("palabra..."))

    def test_rechazos(self):
        r = texto.motivo_rechazo
        self.assertEqual(r("", 3, 2), "vacio")
        self.assertEqual(r("¡Suscríbete al canal!", 2, 0.3), texto.FRASE)
        self.assertEqual(r("no sé " * 9, 9, 8), "repeticion")
        self.assertEqual(r("palabras distintas que nadie puede decir en tan poquito tiempo", 0.6, 0.5), "demasiado texto para ese audio")
        for mal in ("Subtítulos por la comunidad", "Más información en www.alimmenta.com", "Subtitles by John Doe",
                    "Спасибо за просмотр", "ご視聴ありがとうございました"):
            self.assertIn(r(mal, 3, 2), (texto.FRASE, "otro idioma"), mal)
        self.assertEqual(r("Mensaje de texto en español rioplatense vos tenés", 4, 2, "Mensaje de texto en español rioplatense: vos, tenés, querés."), "repite la pista")
        self.assertIsNone(r("Dale, che", 1.5, 1, "Mensaje de texto: vos, tenés, dale, che, laburo."))
        self.assertIsNone(r("El CBU es " + "cero " * 14 + "tres uno 0 0 0 0 0 0 0 0 5", 20, 14))
        self.assertEqual(r("0 " * 60, 20, 14), "repeticion")
        self.assertEqual(r("Hola", 12, 10), texto.POCO)
        for bien in ("No, " * 10 + "no vengas hoy que estoy enfermo", "Te amo, " * 5, "Dale " * 7 + "Boca", "Boca " * 8, "Hola, " * 3 + "¿estás?"):
            self.assertIsNone(r(bien, 8, 5), bien)
        for bien in ("Sí", "Dale", "Gracias", "Ok, gracias", "No, no, no, no", "ja ja ja ja ja ja ja ja", "Chau", "11 4567 8901"):
            self.assertIsNone(r(bien, 1.5, 0.6), bien)

    def test_no_se_cuelga_con_textos_raros(self):
        t0 = time.monotonic()
        for t in ("a " * 20000, "[" * 20000, "subtítulos por " * 3000, "\n" * 20000, "ñ" * 20000, "\ud800x"):
            texto.motivo_rechazo(t, 5, 3); texto.limpiar(t)
        self.assertLess(time.monotonic() - t0, 3)


class Configuracion(unittest.TestCase):
    def setUp(self):
        self._d = tempfile.TemporaryDirectory()
        self.addCleanup(self._d.cleanup)
        self.d = Path(self._d.name)
        self.i, self.k = claves_telefono(nueva_clave(self.d / "telefonos.json", "prueba"))

    def toml(self, t):
        (self.d / "c.toml").write_text(t)
        return leer(self.d / "c.toml")

    def test_ejemplo_del_repositorio(self):
        ej = comun.AQUI.parent / "servidor" / "config.ejemplo.toml"
        cfg, cadena = self.toml(ej.read_text(encoding="utf-8"))
        self.assertEqual(cfg.claves, {self.i: self.k})
        self.assertTrue(cadena.motores[-1].piso, "el ejemplo termina en el motor local")
        self.assertGreaterEqual(len(cadena.motores), 3)
        for m in cadena.motores[:-1]:
            self.assertTrue(m.clave_env and m.url.startswith("https://"))

    def test_clave_nueva(self):
        i2, k2 = claves_telefono(nueva_clave(self.d / "telefonos.json", "otro"))
        self.assertEqual(leer_claves(self.d / "telefonos.json"), {self.i: self.k, i2: k2})
        self.assertEqual((self.d / "telefonos.json").stat().st_mode & 0o777, 0o600)
        self.assertEqual((len(i2), len(k2)), (8, 32))

    def test_mismo_telefono_en_dos_servidores(self):
        """El SMS que genero el primero alcanza para cargarlo en el segundo, sin copiar archivos."""
        from vd_servidor.__main__ import leer_sms, sms_configuracion
        sec = os.urandom(16)
        t = sms_configuracion("a.example:7411,b.example:7411", sec)
        self.assertEqual(leer_sms("  " + t.lower() + "\n"), ("a.example:7411,b.example:7411", sec))
        for mal in ("", "hola", t[:-1], t + "A", t.replace("a.ex", "c.ex"), t.rsplit(" ", 1)[0]):
            with self.assertRaisesRegex(ValueError, "no es el SMS completo"):
                leer_sms(mal)
        for _ in range(2):                           # repetirlo no lo duplica
            nueva_clave(self.d / "telefonos.json", "V2000", leer_sms(t)[1])
        self.assertEqual(len(leer_claves(self.d / "telefonos.json")), 2)

    @unittest.skipUnless(os.name == "posix" and os.geteuid() == 0, "hace falta ser root")
    def test_clave_con_sudo_no_le_saca_el_archivo_al_servicio(self):
        f = self.d / "telefonos.json"
        os.chown(f, 4321, 4321)
        nueva_clave(f, "otro")
        self.assertEqual((f.stat().st_uid, f.stat().st_gid, f.stat().st_mode & 0o777), (4321, 4321, 0o600))
        os.chown(self.d, 4322, 4322)
        nueva_clave(self.d / "nuevo.json", "otro")
        self.assertEqual((self.d / "nuevo.json").stat().st_uid, 4322)

    def test_env_al_lado_de_la_configuracion(self):
        from vd_servidor.__main__ import leer_env
        os.environ["VD_YA_KEY"] = "puesta"
        (self.d / ".env").write_text('# nota\nVD_A_KEY=abc=1\nVD_B_KEY="x y"\nVD_YA_KEY=otra\n\nroto\n')
        try:
            leer_env(self.d / ".env"); leer_env(self.d / "no_existe")
            self.assertEqual([os.environ.get(k) for k in ("VD_A_KEY", "VD_B_KEY", "VD_YA_KEY")], ["abc=1", "x y", "puesta"])
        finally:
            for k in ("VD_A_KEY", "VD_B_KEY", "VD_YA_KEY"):
                os.environ.pop(k, None)

    @unittest.skipIf(os.name != "posix", "permisos de Linux")
    def test_no_arranca_si_las_claves_estan_a_la_vista(self):
        (self.d / "telefonos.json").chmod(0o644)
        with self.assertRaisesRegex(ConfigInvalida, "chmod 600"):
            self.toml('[[motor]]\ntipo="falso"\nnombre="x"')

    def test_errores_claros(self):
        for t, msj in [("", "falta al menos un"), ('[servidor]\npuertos=1\n[[motor]]\ntipo="falso"\nnombre="x"', "puertos"),
                       ('[[motor]]\ntipo="magia"\nnombre="x"', "desconocido"),
                       ('[[motor]]\ntipo="falso"\nnombre="x"\n[[motor]]\ntipo="falso"\nnombre="x"', "mismo nombre"),
                       ('[[motor]]\ntipo="http"\nnombre="x"', "mal escrito")]:
            with self.assertRaisesRegex(ConfigInvalida, msj):
                self.toml(t)

    def test_sin_clave_de_servicio_el_motor_se_saltea(self):
        os.environ.pop("VD_NO_EXISTE_KEY", None)
        _, c = self.toml('[[motor]]\ntipo="http"\nnombre="nube"\nurl="https://ejemplo.invalid/v1"\nmodelo="m"\nclave_env="VD_NO_EXISTE_KEY"')

        async def f():
            with self.assertLogs("vd.motores", "ERROR") as lg, self.assertRaises(SinMotores):
                await c.iniciar()
            return lg.output
        self.assertIn("VD_NO_EXISTE_KEY", asyncio.run(f())[0])


if __name__ == "__main__":
    unittest.main()
