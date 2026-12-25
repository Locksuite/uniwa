"""Servidor TCP: conexiones, limites contra abuso, transcripciones que sobreviven a los cortes y /salud."""
import asyncio
import hashlib
import json
import logging
import os
import socket
import sys
import threading
import time
from collections import deque

from aiohttp import web

from . import VERSION, audio
from .config import Config
from .motores import Cadena, SinMotores, SinVoz
from .sesion import COMPLETO, HECHO, SIN_VOZ, Almacen, Corte, Dictado, Sesion

log = logging.getLogger("vd.servidor")


class LimiteIP:
    """Conexiones simultaneas por IP y castigo corto a la que habla mal el protocolo muchas veces.
    Corto a proposito: en 4G muchos telefonos salen por la misma IP."""

    def __init__(self, simultaneas: int, fallos: int, ventana: float = 600.0, castigo: float = 120.0, reloj=time.monotonic):
        self.simultaneas, self.fallos, self.ventana, self.castigo, self.reloj = simultaneas, fallos, ventana, castigo, reloj
        self.activas: dict[str, int] = {}
        self.malas: dict[str, deque] = {}
        self.hasta: dict[str, float] = {}

    def entra(self, ip: str) -> bool:
        if self.hasta.get(ip, 0.0) > self.reloj() or self.activas.get(ip, 0) >= self.simultaneas:
            return False
        self.hasta.pop(ip, None)
        self.activas[ip] = self.activas.get(ip, 0) + 1
        return True

    def sale(self, ip: str) -> None:
        n = self.activas.get(ip, 1) - 1
        if n > 0:
            self.activas[ip] = n
        else:
            self.activas.pop(ip, None)

    def mala(self, ip: str) -> None:
        t = self.reloj()
        q = self.malas.setdefault(ip, deque(maxlen=self.fallos))
        q.append(t)
        if len(q) == self.fallos and t - q[0] < self.ventana:
            self.hasta[ip] = t + self.castigo
            q.clear()
        if len(self.malas) > 10000:            # tope de memoria ante un barrido de IPs
            self.malas.clear()


class Servidor:
    def __init__(self, cfg: Config, cadena: Cadena):
        self.cfg, self.cadena = cfg, cadena
        self.almacen = Almacen(cfg.vida_s, cfg.max_audio_mb << 20, cfg.max_ram_mb << 20)
        self.limite = LimiteIP(cfg.conexiones_por_ip, cfg.fallos_por_ip)
        self.por_device: dict[bytes, deque] = {}
        self.abiertas = 0
        self.sin_clave: dict[asyncio.StreamWriter, float] = {}      # conexiones que todavia no probaron la clave
        self.echadas: set[asyncio.StreamWriter] = set()
        self.pulso = time.monotonic()
        self.t0 = time.time()
        self.cuenta = {"ok": 0, "sin_voz": 0, "fallidos": 0, "rechazadas": 0}
        self.ultimo_ok = 0.0
        self.latido_s = cfg.latido_s
        self._srv: asyncio.Server | None = None
        self._web: web.AppRunner | None = None
        self._fondo: set[asyncio.Task] = set()

    # ------------------------------------------------------------ ciclo de vida
    async def iniciar(self) -> None:
        await self.cadena.iniciar()
        self._srv = await asyncio.start_server(self._conexion, self.cfg.escuchar, self.cfg.puerto, limit=1 << 16, backlog=256)
        app = web.Application()
        app.router.add_get("/salud", self._salud)
        self._web = web.AppRunner(app, access_log=None)
        await self._web.setup()
        await web.TCPSite(self._web, self.cfg.salud_escuchar, self.cfg.salud_puerto).start()
        self._crear(self._mantenimiento())
        log.info("version=%s escuchando=%s:%d motores=%s", VERSION, self.cfg.escuchar, self.puerto,
                 ",".join(m.nombre for m in self.cadena.motores))
        avisar_systemd("READY=1")

    @property
    def puerto(self) -> int:
        return self._srv.sockets[0].getsockname()[1]

    async def cerrar(self) -> None:
        avisar_systemd("STOPPING=1")
        if self._srv:
            self._srv.close()
        for t in list(self._fondo):
            t.cancel()
        await asyncio.gather(*self._fondo, return_exceptions=True)
        if self._web:
            await self._web.cleanup()
        await self.cadena.cerrar()

    def _crear(self, coro) -> asyncio.Task:
        t = asyncio.create_task(coro)
        self._fondo.add(t)
        t.add_done_callback(self._fondo.discard)
        return t

    async def _mantenimiento(self) -> None:
        while True:
            self.almacen.purgar()
            self.pulso = time.monotonic()
            avisar_systemd("WATCHDOG=1")       # si el lazo se cuelga, systemd reinicia el servicio
            await asyncio.sleep(10)

    def cuidar_pulso(self, plazo: float = 60.0, cada: float = 5.0, salir=os._exit) -> threading.Thread:
        """Docker reinicia lo que se cae, no lo que se cuelga: si el lazo no late, terminar el proceso."""
        def f():
            while True:
                time.sleep(cada)
                if time.monotonic() - self.pulso > plazo:
                    print("el servidor no responde: termino para que lo reinicien", file=sys.stderr, flush=True)
                    salir(70)
                    return
        self.pulso = time.monotonic()
        t = threading.Thread(target=f, daemon=True, name="pulso")
        t.start()
        return t

    # ------------------------------------------------------------ transcripcion
    def _pedir(self, d: Dictado) -> asyncio.Task:
        if d.tarea is None:
            d.tarea = self._crear(self._transcribir(d))
        return d.tarea

    async def _transcribir(self, d: Dictado) -> None:
        quien = hashlib.sha256(d.device).hexdigest()[:6]
        t0 = time.monotonic()
        try:
            try:
                a = await audio.decodificar(d.codec, bytes(d.datos), d.muestras)
            except audio.AudioInvalido as e:
                log.warning("telefono=%s audio invalido: %s", quien, e)
                d.estado = SIN_VOZ
                return
            voz = audio.segundos_de_voz(a)
            if voz < 0.08 and not d.forzar:
                d.estado = SIN_VOZ
                self.cuenta["sin_voz"] += 1
                log.info("telefono=%s segundos=%.1f sin voz", quien, a.segundos)
                return
            espera, respaldo = 1.0, None
            while True:
                try:
                    try:
                        r = await self.cadena.transcribir(a, max(voz, 0.2), self.cfg.idioma or d.idioma, self.cfg.pista)
                    except SinMotores as e:
                        respaldo = e.respaldo or respaldo
                        if not respaldo or time.monotonic() - t0 + espera <= self.cfg.insistir_s:
                            raise
                        r = respaldo           # nadie dio algo mejor en todo este tiempo: que decida quien lo dicto
                    d.texto, d.motor, d.estado = r.texto, r.motor, HECHO
                    self.cuenta["ok"] += 1
                    self.ultimo_ok = time.time()
                    log.info("telefono=%s segundos=%.1f motor=%s ms=%d total_ms=%d letras=%d", quien, a.segundos,
                             r.motor, r.ms, (time.monotonic() - t0) * 1000, len(r.texto))
                    return
                except SinVoz:
                    d.estado = SIN_VOZ
                    self.cuenta["sin_voz"] += 1
                    log.info("telefono=%s segundos=%.1f sin palabras", quien, a.segundos)
                    return
                except SinMotores as e:
                    if time.monotonic() - t0 + espera > self.cfg.insistir_s:
                        self.cuenta["fallidos"] += 1
                        log.error("telefono=%s segundos=%.1f sin motores: %s", quien, a.segundos, e)
                        return                 # queda COMPLETO: el telefono puede volver a pedirlo
                    await asyncio.sleep(espera)
                    espera = min(espera * 2, 8.0)
        finally:
            d.tarea = None
            d.visto = self.almacen.reloj()

    def _permitido(self, device: bytes) -> bool:
        t = time.monotonic()
        q = self.por_device.setdefault(device, deque())
        while q and t - q[0] > 60:
            q.popleft()
        if len(q) >= self.cfg.dictados_por_minuto:
            return False
        q.append(t)
        return True

    # ------------------------------------------------------------ conexiones
    async def _conexion(self, lee: asyncio.StreamReader, esc: asyncio.StreamWriter) -> None:
        ip = (esc.get_extra_info("peername") or ("?",))[0]
        lleno = self.abiertas >= self.cfg.conexiones_max
        if (lleno and not self.sin_clave) or not self.limite.entra(ip):
            self.cuenta["rechazadas"] += 1
            esc.close()
            return
        if lleno:
            # Un telefono de verdad prueba su clave en el primer ida y vuelta. Afuera la mas vieja que no lo hizo.
            viejo = min(self.sin_clave, key=self.sin_clave.get)
            del self.sin_clave[viejo]
            self.echadas.add(viejo)
            viejo.transport.abort()
        self.abiertas += 1
        self.sin_clave[esc] = time.monotonic()
        s = esc.get_extra_info("socket")
        if s is not None:
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        ses = Sesion(self.cfg.claves, self.almacen)
        avisos: set[asyncio.Task] = set()
        limite_saludo = time.monotonic() + 10
        try:
            while True:
                plazo = self.cfg.inactividad_s if ses.autenticada else limite_saludo - time.monotonic()
                b = await asyncio.wait_for(lee.read(8192), max(plazo, 0.01))
                if not b:
                    if ses.device is not None and not ses.autenticada:
                        raise Corte("colgo sin probar la clave")
                    break
                out = ses.recibir(b)
                if ses.autenticada:
                    self.sin_clave.pop(esc, None)
                if out:
                    esc.write(out)
                    await asyncio.wait_for(esc.drain(), 20)
                if ses.pedido is not None:
                    d, ses.pedido = ses.pedido, None
                    t = asyncio.create_task(self._acompanar(ses, d, esc))
                    avisos.add(t)
                    t.add_done_callback(avisos.discard)
        except Corte as e:
            if e.culpa and esc not in self.echadas:
                self.limite.mala(ip)
            log.info("conexion cortada: %s", e)
        except (asyncio.TimeoutError, OSError):
            pass
        except Exception:
            log.exception("error inesperado en una conexion")
        finally:
            for t in avisos:
                t.cancel()
            self.abiertas -= 1
            self.sin_clave.pop(esc, None)
            self.echadas.discard(esc)
            self.limite.sale(ip)
            esc.close()

    async def _acompanar(self, ses: Sesion, d: Dictado, esc: asyncio.StreamWriter) -> None:
        """Mantiene al telefono al tanto y le entrega el resultado. Si la conexion muere, la
        transcripcion sigue y el resultado espera a que el telefono vuelva."""
        if d.estado == COMPLETO:
            if d.tarea is None and not self._permitido(d.device):
                log.warning("demasiados dictados por minuto de un mismo telefono")
                esc.write(ses.fallo(d))
                return
            t = self._pedir(d)
            while not (await asyncio.wait({t}, timeout=self.latido_s))[0]:
                if ses.dic is not d:
                    return
                esc.write(ses.latido())
        if ses.dic is not d:                   # cancelado o empezo otro
            return
        esc.write(ses.resultado(d) if d.estado == HECHO else ses.fallo(d))

    # ------------------------------------------------------------ salud
    async def _salud(self, _req) -> web.Response:
        ms = [{"nombre": m.nombre, "local": m.piso, "estado": m.corta.estado, "ok": m.ok, "fallas": m.mal,
               "ultimo_error": m.ultimo_error, **({"listo": m.listo, "reinicios": m.reinicios} if m.piso else {}),
               "usd_mes": round(self.cadena.gasto.usd.get(m.nombre, 0.0), 4)} for m in self.cadena.motores]
        ms += [{"nombre": n, "local": False, "estado": "sin usar", "ultimo_error": e} for n, e in self.cadena.faltan.items()]
        for m, x in zip(self.cadena.motores, ms):
            if not self.cadena.gasto.alcanza(m):
                x["estado"], x["ultimo_error"] = "sin presupuesto", "llego al tope de gasto del mes"
        sirven = [m for m in ms if (m.get("listo") if m["local"] else m["estado"] in ("cerrado", "a_prueba"))]
        avisos = [f"{m['nombre']}: {m['ultimo_error'] or m['estado']}" for m in ms
                  if (not m.get("listo") if m["local"] else m["estado"] != "cerrado")]
        if not any(m["local"] for m in ms):
            avisos.append("no hay motor local: si fallan los de internet no hay dictado")
        # Un motor de reserva sin clave es un aviso; el principal o el piso local, un problema.
        criticos = {m["nombre"] for m in ms if m["local"]} | {self.cadena.principal}
        mal = [x for x in avisos if x.split(":")[0] in criticos or x.startswith("no hay motor local")]
        estado = "caido" if not sirven else "degradado" if mal else "bien"
        return web.Response(
            status=200 if sirven else 503, content_type="application/json",
            text=json.dumps({"estado": estado, "avisos": avisos, "version": VERSION, "activo_s": int(time.time() - self.t0),
                             "conexiones": self.abiertas, "dictados_en_memoria": len(self.almacen.d),
                             "ultimo_ok_hace_s": int(time.time() - self.ultimo_ok) if self.ultimo_ok else None,
                             **self.cuenta, "motores": ms}, ensure_ascii=False))


def avisar_systemd(msj: str) -> None:
    ruta = os.environ.get("NOTIFY_SOCKET")
    if not ruta:
        return
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as s:
            s.sendto(msj.encode(), "\0" + ruta[1:] if ruta[0] == "@" else ruta)
    except OSError:
        pass
