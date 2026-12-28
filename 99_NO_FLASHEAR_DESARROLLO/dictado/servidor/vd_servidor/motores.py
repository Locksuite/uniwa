"""Motores de transcripcion y la cadena que decide cual usar.

Idea: el telefono nunca tiene que enterarse de que un motor fallo. Se prueban en orden; si uno
falla se pasa al siguiente en el acto, si tarda se lanza el siguiente EN PARALELO y gana el primero
que conteste algo creible. Un motor que viene fallando se saltea un rato (cortacircuitos). El ultimo
es local y no tiene cuotas ni depende de internet: es el piso que evita quedarse sin dictado."""
import asyncio
import dataclasses
import io
import json
import logging
import os
import random
import struct
import sys
import time
from dataclasses import dataclass, field
from email.utils import parsedate_to_datetime
from pathlib import Path

import aiohttp

from . import texto
from .audio import Audio

log = logging.getLogger("vd.motores")


class MotorError(Exception):
    def __init__(self, motivo: str, espera: float | None = None, cuota: bool = False):
        super().__init__(motivo)
        self.espera = espera      # segundos que pidio el servicio (Retry-After)
        self.cuota = cuota        # 429: el servicio anda, pero no hoy, no tanto


class SinVoz(Exception):
    pass


class SinMotores(Exception):
    respaldo: "Resultado | None" = None      # texto dudoso, para cuando ya no quede tiempo de insistir


@dataclass
class Resultado:
    texto: str
    motor: str
    ms: int


# ---------------------------------------------------------------- cortacircuitos
class Cortacircuitos:
    """Abre tras `fallas` seguidas; espera creciente con azar; deja pasar UNA prueba para cerrar."""

    def __init__(self, fallas: int = 3, base: float = 5.0, tope: float = 300.0, reloj=time.monotonic):
        self.fallas_max, self.base, self.tope, self.reloj = fallas, base, tope, reloj
        self.seguidas = 0
        self.aperturas = 0
        self.abierto_hasta = 0.0
        self.probando = False
        self.lentas = 0

    @property
    def estado(self) -> str:
        if self.reloj() < self.abierto_hasta:
            return "abierto"
        return "a_prueba" if self.aperturas else "cerrado"

    def permite(self) -> bool:
        e = self.estado
        if e == "abierto":
            return False
        if e == "a_prueba":
            return not self.probando
        return True

    def tomar(self) -> None:
        if self.aperturas:
            self.probando = True

    def bien(self) -> None:
        self.seguidas = self.aperturas = self.lentas = 0
        self.abierto_hasta = 0.0
        self.probando = False

    def mal(self, espera: float | None = None) -> None:
        self.seguidas += 1
        reabrir = self.probando
        self.probando = False
        if espera is not None or reabrir or self.seguidas >= self.fallas_max:
            d = min(self.tope, self.base * 2 ** min(self.aperturas, 10)) * random.uniform(0.8, 1.2)
            if espera is not None:
                d = min(max(espera, 1.0), 24 * 3600.0)
            self.aperturas += 1
            self.abierto_hasta = max(self.abierto_hasta, self.reloj() + d)

    def soltar(self) -> None:
        """El pedido se cancelo antes de tiempo: ni bien ni mal."""
        self.probando = False

    def lento(self) -> None:
        """Se le dio la ventaja y gano otro. Una vez no es nada; tres seguidas es un servicio colgado, y sin
        esto cada dictado esperaria de nuevo la ventaja completa."""
        self.lentas += 1
        if self.probando or self.lentas >= 3:
            self.mal(espera=min(self.tope, 30.0 * 2 ** min(self.aperturas, 4)))
        self.probando = False


# ---------------------------------------------------------------- motores
class Motor:
    piso = False
    listo = True

    def __init__(self, nombre: str, plazo: float = 12.0, usd_por_hora: float = 0.0, presupuesto_usd_mes: float = 0.0,
                 minimo_s: float = 0.0, corta: Cortacircuitos | None = None):
        self.nombre, self.plazo = nombre, plazo
        self.usd_por_hora, self.presupuesto, self.minimo_s = usd_por_hora, presupuesto_usd_mes, minimo_s
        self.corta = corta or Cortacircuitos()
        self.ok = self.mal = 0
        self.ultimo_error = ""

    async def iniciar(self) -> None: ...
    async def cerrar(self) -> None: ...

    async def transcribir(self, a: Audio, idioma: str, pista: str) -> str:
        raise NotImplementedError

    def plazo_para(self, a: Audio) -> float:
        return self.plazo + a.segundos * 0.25

    def costo(self, a: Audio) -> float:
        return max(a.segundos, self.minimo_s) / 3600.0 * self.usd_por_hora


def _espera_de(h) -> float | None:
    v = h.get("retry-after")
    if not v:
        return None
    try:
        return float(v)
    except ValueError:
        try:
            return max(0.0, parsedate_to_datetime(v).timestamp() - time.time())
        except (TypeError, ValueError):
            return None


class MotorHTTP(Motor):
    """POST {url}/audio/transcriptions, el formato de OpenAI: sirve para Groq, OpenAI y servidores propios.
    estilo "whisper": campos language + temperature. estilo "gpt": gpt-transcribe usa languages[] y keywords[]."""

    def __init__(self, nombre: str, url: str, modelo: str, clave_env: str = "", estilo: str = "whisper", **kw):
        super().__init__(nombre, **kw)
        self.url = url.rstrip("/") + "/audio/transcriptions"
        self.modelo, self.clave_env, self.estilo = modelo, clave_env, estilo
        self._s: aiohttp.ClientSession | None = None

    async def iniciar(self) -> None:
        if self.clave_env and not os.environ.get(self.clave_env):
            raise MotorError(f"falta la variable {self.clave_env}")
        self._s = aiohttp.ClientSession(
            connector=aiohttp.TCPConnector(limit=8, ttl_dns_cache=300, keepalive_timeout=55),
            timeout=aiohttp.ClientTimeout(total=None, sock_connect=4.0))

    async def cerrar(self) -> None:
        if self._s:
            await self._s.close()

    async def transcribir(self, a: Audio, idioma: str, pista: str) -> str:
        f = aiohttp.FormData()
        f.add_field("file", io.BytesIO(a.wav()), filename="dictado.wav", content_type="audio/wav")
        f.add_field("model", self.modelo)
        f.add_field("response_format", "json")
        if self.estilo == "gpt":
            f.add_field("languages[]", idioma)
        else:
            f.add_field("language", idioma)
            f.add_field("temperature", "0")
        if pista:
            f.add_field("prompt", pista)
        h = {}
        if self.clave_env:
            h["Authorization"] = "Bearer " + os.environ[self.clave_env]
        try:
            async with self._s.post(self.url, data=f, headers=h, allow_redirects=False) as r:
                if r.status != 200:
                    await r.read()
                    if r.status == 429:
                        raise MotorError("429", espera=_espera_de(r.headers) or 30.0, cuota=True)
                    if r.status in (401, 403):   # clave vencida o revocada: no insistir en cada dictado
                        raise MotorError(str(r.status), espera=600.0)
                    raise MotorError(str(r.status), espera=_espera_de(r.headers))
                d = await r.json(content_type=None)
        except (aiohttp.ClientError, OSError, json.JSONDecodeError, UnicodeDecodeError) as e:
            raise MotorError(type(e).__name__) from e
        t = d.get("text") if isinstance(d, dict) else None
        if not isinstance(t, str):
            raise MotorError("respuesta sin texto")
        return t


class MotorLocal(Motor):
    """Modelo abierto en esta misma maquina, en un proceso aparte (trabajador.py): si el modelo se cae
    o se traba se lo reinicia y el pedido se repite, sin tirar el servidor."""
    piso = True

    def __init__(self, nombre: str, tipo: str, modelo: str = "", hilos: int = 0, opciones: dict | None = None,
                 plazo: float = 60.0, arranque: float = 900.0, factor: float = 3.0, **kw):
        super().__init__(nombre, plazo=plazo, **kw)
        self.cfg = {"tipo": tipo, "modelo": modelo, "hilos": hilos, "opciones": opciones or {}}
        self.arranque, self.factor = arranque, factor
        self._p: asyncio.subprocess.Process | None = None
        self._cola = asyncio.Lock()
        self.reinicios = 0
        self._cargado = False
        self._tareas: set[asyncio.Task] = set()

    @property
    def listo(self) -> bool:
        return self._cargado and self._p is not None and self._p.returncode is None

    def plazo_para(self, a: Audio) -> float:
        return self.plazo + a.segundos * self.factor

    async def iniciar(self) -> None:
        async with self._cola:
            if not self.listo:
                await self._levantar()

    async def vigilar(self) -> None:
        """Lo carga al arrancar y lo vuelve a cargar cuando se cae, aunque nadie este dictando."""
        espera = 5.0
        while True:
            t0 = time.monotonic()
            try:
                await self.iniciar()
                log.info("motor local %s listo", self.nombre)
                if self._p is not None:
                    await self._p.wait()
                self.ultimo_error = "se cayo el modelo local"
                if time.monotonic() - t0 > 600:
                    espera = 5.0
                    continue                         # venia andando bien: reponerlo ya
            except Exception as e:                   # tambien "sin procesos libres": esta tarea no puede morir
                self.ultimo_error = str(e) or type(e).__name__
            log.error("motor %s: %s; lo cargo de nuevo en %.0f s", self.nombre, self.ultimo_error, espera)
            await asyncio.sleep(espera)
            espera = min(espera * 2, 600.0)

    async def _levantar(self) -> None:
        await self._matar()
        raiz = str(Path(__file__).resolve().parent.parent)
        env = {k: v for k, v in os.environ.items() if not k.endswith("_API_KEY")}
        env["PYTHONPATH"] = raiz + os.pathsep + env.get("PYTHONPATH", "")
        try:
            self._p = await asyncio.create_subprocess_exec(
                sys.executable, "-m", "vd_servidor.trabajador", stdin=asyncio.subprocess.PIPE,
                stdout=asyncio.subprocess.PIPE, env=env, limit=1 << 20)
            r = await asyncio.wait_for(self._ida_y_vuelta(self.cfg, b""), self.arranque)
        except (asyncio.TimeoutError, OSError, EOFError, ValueError) as e:
            await self._matar()
            raise MotorError(f"el modelo local no arranco ({type(e).__name__})") from e
        if not r.get("ok"):
            await self._matar()
            raise MotorError("el modelo local no arranco: " + str(r.get("error"))[:200])
        self._cargado = True

    async def _matar(self) -> None:
        p, self._p, self._cargado = self._p, None, False
        if p and p.returncode is None:
            p.kill()
            await p.wait()

    async def cerrar(self) -> None:
        for t in list(self._tareas):
            t.cancel()
        await asyncio.gather(*self._tareas, return_exceptions=True)
        await self._matar()

    async def _ida_y_vuelta(self, cab: dict, cuerpo: bytes) -> dict:
        p = self._p
        j = json.dumps(cab).encode()
        p.stdin.write(struct.pack("<II", len(j), len(cuerpo)) + j + cuerpo)
        await p.stdin.drain()
        n, = struct.unpack("<I", await p.stdout.readexactly(4))
        if n > 1 << 20:
            raise ValueError("respuesta fuera de tamaño")
        return json.loads(await p.stdout.readexactly(n))

    async def transcribir(self, a: Audio, idioma: str, pista: str) -> str:
        # Si gana otro motor o vence el plazo, el pedido termina solo en segundo plano: matar el proceso
        # obligaria a recargar el modelo (muchos segundos) justo antes del proximo dictado.
        # Si todavia estaba en la cola ya no le sirve a nadie: no hacer esperar por el a los que siguen.
        pedido = {"vivo": True}
        t = asyncio.create_task(self._trabajo(a, {"idioma": idioma, "pista": pista}, pedido))
        self._tareas.add(t)
        t.add_done_callback(self._listo_en_segundo_plano)
        try:
            return await asyncio.shield(t)
        except asyncio.CancelledError:
            pedido["vivo"] = False
            raise

    def _listo_en_segundo_plano(self, t: asyncio.Task) -> None:
        self._tareas.discard(t)
        if not t.cancelled():
            t.exception()                            # ya lo informo quien esperaba

    async def _trabajo(self, a: Audio, cab: dict, pedido: dict) -> str:
        cuerpo = (await asyncio.to_thread(a.a_16k)).astype("<i2").tobytes()
        async with self._cola:                       # un dictado por vez: el modelo usa todos los nucleos
            for intento in (1, 2):
                if not pedido["vivo"]:
                    return ""
                try:
                    if self._p is None or self._p.returncode is not None:
                        self.reinicios += 1
                        await self._levantar()
                    r = await asyncio.wait_for(self._ida_y_vuelta(cab, cuerpo), self.plazo_para(a))
                    if r.get("ok"):
                        return str(r.get("texto", ""))
                    raise MotorError(str(r.get("error"))[:200])
                except (asyncio.TimeoutError, OSError, EOFError, ValueError) as e:
                    await self._matar()              # trabado o caido: proceso nuevo (vigilar lo repone)
                    if intento == 2:
                        raise MotorError(f"el modelo local fallo dos veces ({type(e).__name__})") from e
        raise MotorError("inalcanzable")


# ---------------------------------------------------------------- gasto
class Gasto:
    """Cuenta estimada por motor y mes. Al llegar al presupuesto el motor se saltea y sigue el proximo:
    el dictado no para y la factura no sorprende."""

    def __init__(self, archivo: Path | None):
        self.archivo = archivo
        self.mes = ""
        self.usd: dict[str, float] = {}
        if archivo and archivo.exists():
            try:
                d = json.loads(archivo.read_text())
                self.mes, self.usd = str(d["mes"]), {str(k): float(v) for k, v in d["usd"].items()}
            except (OSError, ValueError, KeyError, TypeError, AttributeError):
                log.warning("archivo de gasto ilegible: empiezo de cero")

    def _hoy(self) -> None:
        m = time.strftime("%Y-%m")
        if m != self.mes:
            self.mes, self.usd = m, {}

    def alcanza(self, m: Motor) -> bool:
        self._hoy()
        return m.presupuesto <= 0 or self.usd.get(m.nombre, 0.0) < m.presupuesto

    def sumar(self, m: Motor, a: Audio) -> None:
        c = m.costo(a)
        if c <= 0:
            return
        self._hoy()
        self.usd[m.nombre] = self.usd.get(m.nombre, 0.0) + c
        if self.archivo:
            try:
                tmp = self.archivo.with_suffix(".tmp")
                tmp.write_text(json.dumps({"mes": self.mes, "usd": self.usd}))
                tmp.replace(self.archivo)
            except OSError as e:
                log.warning("no pude guardar el gasto: %s", type(e).__name__)


# ---------------------------------------------------------------- cadena
@dataclass
class Cadena:
    motores: list[Motor]
    ventaja: float = 2.5        # si el primero no contesto en esto, larga el siguiente en paralelo
    cortesia: float = 0.6       # si contesto uno de menor orden, espera esto al mejor antes de usarlo
    gasto: Gasto = field(default_factory=lambda: Gasto(None))
    faltan: dict = field(default_factory=dict)   # motores de la configuracion que no se pueden usar: nombre -> por que
    _principal: str = ""
    _fondo: list = field(default_factory=list, repr=False)

    @property
    def principal(self) -> str:
        return self._principal or (self.motores[0].nombre if self.motores else "")

    async def iniciar(self) -> None:
        self._principal = self.principal
        vivos = []
        for m in self.motores:
            if m.piso:                 # cargar el modelo tarda: el servidor atiende desde ya con los demas
                self._fondo.append(asyncio.create_task(m.vigilar() if isinstance(m, MotorLocal) else m.iniciar()))
            else:
                try:
                    await m.iniciar()
                except MotorError as e:
                    log.error("motor %s fuera de la lista: %s", m.nombre, e)
                    self.faltan[m.nombre] = str(e)
                    continue
            vivos.append(m)
        self.motores = vivos
        if not vivos:
            raise SinMotores("ningun motor configurado")
        if not any(m.piso for m in vivos):
            log.warning("no hay motor local: si fallan los de internet no hay dictado")

    async def cerrar(self) -> None:
        for t in self._fondo:
            t.cancel()
        await asyncio.gather(*self._fondo, return_exceptions=True)
        await asyncio.gather(*(m.cerrar() for m in self.motores), return_exceptions=True)

    def _orden(self) -> list[Motor]:
        # El tope de gasto lo puso el dueño: no se pasa ni aunque sea lo unico que queda.
        pagos = [m for m in self.motores if self.gasto.alcanza(m)]
        si = [m for m in pagos if m.listo and (m.piso or m.corta.permite())]
        # Todo cortado: mejor probar igual que no intentar. Un local que todavia carga va ultimo.
        return si or sorted(pagos, key=lambda m: not m.listo)

    async def _uno(self, m: Motor, a: Audio, voz: float, idioma: str, pista: str) -> Resultado:
        t0 = time.monotonic()
        m.corta.tomar()
        try:
            crudo = await asyncio.wait_for(m.transcribir(a, idioma, pista), m.plazo_para(a))
            self.gasto.sumar(m, a)                   # un pedido rechazado no se cobra; uno sin respuesta, quizas
        except asyncio.CancelledError:
            self.gasto.sumar(m, a)
            if time.monotonic() - t0 >= self.ventaja_para(a):
                m.corta.lento()
                if m.corta.estado == "abierto":
                    m.ultimo_error = "tarda demasiado"
                    log.warning("motor=%s lo salteo un rato: %s", m.nombre, m.ultimo_error)
            else:
                m.corta.soltar()
            raise
        except asyncio.TimeoutError as e:
            self.gasto.sumar(m, a)
            self._falla(m, "sin respuesta a tiempo", None)
            raise MotorError("sin respuesta a tiempo") from e
        except MotorError as e:
            self._falla(m, str(e), e.espera)
            raise
        except Exception as e:                       # un motor con un error propio no tumba al resto
            self._falla(m, type(e).__name__, None)
            log.exception("error inesperado en %s", m.nombre)
            raise MotorError(type(e).__name__) from e
        m.corta.bien()                               # contesto: el servicio anda, aunque el texto no sirva
        m.ok += 1
        ms = int((time.monotonic() - t0) * 1000)
        mot = texto.motivo_rechazo(crudo, a.segundos, voz, pista)
        if mot:
            log.info("motor=%s ms=%d descartado: %s", m.nombre, ms, mot)
            raise _Dudoso(mot, Resultado(texto.limpiar(crudo), m.nombre, ms) if mot in texto.CON_RESPALDO else None)
        return Resultado(texto.limpiar(crudo), m.nombre, ms)

    @staticmethod
    def _falla(m: Motor, motivo: str, espera: float | None) -> None:
        m.mal += 1
        m.ultimo_error = motivo
        m.corta.mal(espera)
        log.warning("motor=%s fallo: %s", m.nombre, motivo)

    @staticmethod
    def _respaldo(guardados: list, contestaron: int, voz: float) -> tuple[Resultado | None, bool]:
        """Ningun motor dio un texto creible: elegir entre los dudosos antes de decir "no se escucho nada".
        El segundo valor dice si alcanza ya, o si conviene insistir con los motores que fallaron."""
        for i, (mot, r) in enumerate(guardados):     # dos coinciden: es eso
            if mot == texto.FRASE and not texto.cuadra(r.texto, voz):
                continue                             # las frases inventadas tambien coinciden: que dure lo que se hablo
            if any(texto.igual(r.texto, x.texto) for _, x in guardados[i + 1:]):
                return r, True
        colas = [r for mot, r in guardados if mot == texto.COLA]
        if len(colas) > 1:
            return colas[0], True                    # los dos escucharon la despedida: se dijo
        if colas:
            return dataclasses.replace(colas[0], texto=texto.sin_despedida(colas[0].texto)), True
        pocos = [r for mot, r in guardados if mot == texto.POCO]
        if pocos:                                    # ruido de fondo: lo mas largo
            return max(pocos, key=lambda r: len(r.texto)), True
        if contestaron == 1 and guardados and texto.cuadra(guardados[0][1].texto, voz):
            return guardados[0][1], False
        return None, False

    def ventaja_para(self, a: Audio) -> float:
        return self.ventaja + a.segundos * 0.02      # dos minutos de audio son 4 MB para subir

    async def transcribir(self, a: Audio, voz: float, idioma: str = "es", pista: str = "") -> Resultado:
        orden = self._orden()
        ventaja = self.ventaja_para(a)
        guardados: list[tuple[str, Resultado]] = []
        tareas: dict[asyncio.Task, int] = {}
        sig, dudosos, fallas = 0, 0, 0
        mejor: tuple[int, Resultado] | None = None
        fin_cortesia = 0.0
        try:
            while True:
                if not tareas and mejor is None:
                    if sig >= len(orden):
                        break
                    tareas[asyncio.create_task(self._uno(orden[sig], a, voz, idioma, pista))] = sig
                    sig += 1
                    lanzado = time.monotonic()
                if mejor is not None:
                    espera = fin_cortesia - time.monotonic()
                    if espera <= 0 or not any(i < mejor[0] for i in tareas.values()):
                        return mejor[1]
                elif sig < len(orden):
                    espera = max(0.0, lanzado + ventaja - time.monotonic())
                else:
                    espera = None
                hechas, _ = await asyncio.wait(tareas, timeout=espera, return_when=asyncio.FIRST_COMPLETED)
                fallo = False
                for t in hechas:
                    i = tareas.pop(t)
                    e = t.exception()
                    if e is None:
                        if mejor is None or i < mejor[0]:
                            mejor = (i, t.result())
                            fin_cortesia = time.monotonic() + self.cortesia
                    else:
                        fallo = True
                        dudosos += isinstance(e, _Dudoso)
                        fallas += not isinstance(e, _Dudoso)
                        if isinstance(e, _Dudoso) and e.util:
                            guardados.append((str(e), e.util))
                if mejor is None and sig < len(orden) and (fallo or not hechas):
                    tareas[asyncio.create_task(self._uno(orden[sig], a, voz, idioma, pista))] = sig
                    sig += 1
                    lanzado = time.monotonic()
        finally:
            for t in tareas:
                t.cancel()
            if tareas:
                await asyncio.gather(*tareas, return_exceptions=True)
        r, alcanza = self._respaldo(guardados, dudosos, voz)
        if r and (alcanza or not fallas):
            return r
        if dudosos and not fallas:
            raise SinVoz("ningun motor entendio palabras")
        if dudosos and not r and voz < 0.6:
            raise SinVoz("casi no hay voz")
        e = SinMotores(f"fallaron {fallas} motores")
        e.respaldo = r
        raise e


class _Dudoso(MotorError):
    def __init__(self, motivo: str, util: Resultado | None = None):
        super().__init__(motivo)
        self.util = util


def crear(d: dict) -> Motor:
    d = dict(d)
    tipo = d.pop("tipo")
    if tipo == "http":
        return MotorHTTP(**d)
    if tipo in ("faster_whisper", "parakeet_onnx", "sherpa_onnx", "falso"):
        return MotorLocal(tipo=tipo, **d)
    raise ValueError(f"tipo de motor desconocido: {tipo}")
