"""Que el texto que llega al SMS sea lo que se dijo: detecta inventos tipicos de los modelos
y deja solo caracteres que un SMS manda bien."""
import re
import unicodedata

# Frases que Whisper inventa con silencio o ruido (vienen de subtitulos de su entrenamiento).
# SIEMPRE: solo lo que lleva la firma de amara.org, que nadie dicta. Se borra aunque aparezca pegado a texto bueno.
_SIEMPRE = [
    r"subt[ií]tulos?\b[^.!?\n]{0,80}\bamara\.org[.!?]?",
    r"(?:www\.)?amara\.org",
]
# TODO EL TEXTO es una de estas: se descarta. Adentro de un mensaje mas largo puede ser cierto y se deja.
_ENTERAS = [
    r"subt[ií]tulos?\s+(?:realizados?|creados?|hechos?|por|de|en)\b.{0,60}(?:comunidad|zeoranger|aitor).{0,40}",
    r"m[aá]s informaci[oó]n\s+(?:en\s+)?www\.\S+",
    r"subtitles?\s+by\b.{0,60}",
]
# SOLO SI ES TODO EL TEXTO y duro mucho menos de lo que se tarda en decirlo.
_SOLAS = {
    "gracias por ver el video", "gracias por ver", "gracias por ver el vídeo", "muchas gracias por ver el video",
    "suscribete", "suscribete al canal", "no olvides suscribirte", "gracias por su atencion", "hasta la proxima",
    "nos vemos en el proximo video", "musica", "aplausos", "thank you", "thanks for watching",
}
_RE_SIEMPRE = [re.compile(p, re.I) for p in _SIEMPRE]
_RE_ENTERAS = [re.compile(p, re.I) for p in _ENTERAS]
_RE_MARCAS = re.compile(r"[\[(*♪][^\])*♪]{0,40}[\])*♪]")
_MARCAS = {"musica", "música", "risas", "aplausos", "silencio", "inaudible", "ruido", "music", "applause", "laughter",
           "blank_audio", "tos", "suspiro", "sonido", "ininteligible"}

_CAMBIOS = {
    "\u2018": "'", "\u2019": "'", "\u201a": "'", "\u00b4": "'", "\u201c": '"', "\u201d": '"', "\u201e": '"',
    "\u00ab": '"', "\u00bb": '"', "\u2013": "-", "\u2014": "-", "\u2212": "-", "\u2026": "...", "\u00a0": " ",
    "\u202f": " ", "\u2009": " ", "\u200b": "", "\ufeff": "", "\u2022": "-", "\u200e": "", "\u200f": "",
}


_TOPE = 8000                 # dos minutos hablando rapido no llegan a 2.500 letras: mas que esto es un motor roto


def _plano(t: str) -> str:
    t = "".join(c for c in unicodedata.normalize("NFD", t.lower()) if not unicodedata.combining(c))
    return re.sub(r"\s+", " ", re.sub(r"[^\w\s]", " ", t)).strip()


def _sin_marcas(t: str) -> str:
    def f(m):
        return " " if _plano(m.group()) in {_plano(x) for x in _MARCAS} or "♪" in m.group() else m.group()
    return _RE_MARCAS.sub(f, t)


def limpiar(t: str, maximo: int = 2600) -> str:
    t = unicodedata.normalize("NFC", t[:_TOPE])
    for a, b in _CAMBIOS.items():
        t = t.replace(a, b)
    t = _sin_marcas(t)
    for r in _RE_SIEMPRE:
        t = r.sub(" ", t)
    # UCS-2 del SMS: sin emoji ni caracteres fuera del plano basico, sin controles
    t = "".join(c for c in t if ord(c) < 0xD800 or 0xE000 <= ord(c) <= 0xFFFD)
    t = "".join(c if c == "\n" or not unicodedata.category(c).startswith("C") else " " for c in t)
    t = re.sub(r"[ \t]+", " ", t)
    t = re.sub(r" *\n+ *", "\n", t)
    t = re.sub(r"\s+([,.;:!?])", r"\1", t)
    t = re.sub(r"^[-\s]+(?!\d)|^\s+|[-\s]+$", "", t)      # guion de dialogo; "-5 grados" queda como esta
    if len(t) > maximo:
        corte = t.rfind(" ", 0, maximo - 3)
        t = t[:corte if corte > maximo // 2 else maximo - 3].rstrip() + "..."
    return t


_NUMEROS = {"cero", "uno", "dos", "tres", "cuatro", "cinco", "seis", "siete", "ocho", "nueve"}


def _bucle(palabras: list[str]) -> bool:
    """Un modelo trabado repite lo mismo: algun grupo de 1 a 8 palabras 5 o mas veces seguidas. Un CBU dictado
    cifra por cifra ("cero cero cero...") o una risa ("ja ja ja...") tambien repiten: necesitan muchas mas."""
    n = len(palabras)
    for g in range(1, 9):
        for i in range(0, n - g * 5 + 1):
            base = palabras[i:i + g]
            if all(x.isdigit() or x in _NUMEROS for x in base):
                veces = 25
            elif g == 1:
                veces = 15 if len(base[0]) <= 3 else 7
            else:
                veces = 5
            if i + g * veces <= n and all(palabras[i + k * g:i + (k + 1) * g] == base for k in range(1, veces)):
                return True
    return False


def _repite_pista(pal: list[str], pista: str) -> bool:
    """Con ruido, algunos modelos devuelven la pista en vez de lo que se dijo."""
    pp = _plano(pista).split()
    if len(pp) < 5 or len(pal) < 5:
        return False
    junta = " " + " ".join(pp) + " "
    if " " + " ".join(pal) + " " in junta:
        return True
    return any(" " + " ".join(pal[i:i + 8]) + " " in junta for i in range(len(pal) - 7))


def _otro_alfabeto(t: str) -> bool:
    letras = [c for c in t if c.isalpha()]
    return len(letras) >= 3 and sum(ord(c) > 0x24F for c in letras) * 3 > len(letras)


POCO = "muy poco texto para tanta voz"      # puede ser cierto (ruido de fondo): sirve si nadie dice algo mejor


def motivo_rechazo(crudo: str, segundos: float, voz: float, pista: str = "") -> str | None:
    """None = el texto es creible. Si no, por que no: el que llama prueba con otro motor."""
    if len(crudo) > _TOPE:
        return "demasiado texto para ese audio"
    limpio = limpiar(crudo, _TOPE)
    if not limpio or not re.search(r"\w", limpio):
        return "vacio"
    p = _plano(limpio)
    if p in _SOLAS and voz < 0.05 * len(p):          # hablando rapido son unas 18 letras por segundo
        return "frase inventada"
    if any(r.fullmatch(limpio) for r in _RE_ENTERAS):
        return "frase inventada"
    if _otro_alfabeto(limpio):
        return "otro idioma"
    pal = p.split()
    if _bucle(pal):
        return "repeticion"
    if _repite_pista(pal, pista):
        return "repite la pista"
    if len(limpio) > 40 and len(limpio) > 32 * max(segundos, 0.5):
        return "demasiado texto para ese audio"
    if voz >= 6 and len(p) < 1.5 * voz:
        return POCO
    return None
