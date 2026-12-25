"""Que el texto que llega al SMS sea lo que se dijo: detecta inventos tipicos de los modelos
y deja solo caracteres que un SMS manda bien."""
import re
import unicodedata

# Frases que Whisper inventa con silencio o ruido (vienen de subtitulos de su entrenamiento).
# SIEMPRE: nadie dicta esto en un SMS. Se borra tambien pegado al final de un texto bueno.
_SIEMPRE = [
    r"subt[ií]tulos?\b[^.!?\n]{0,80}\bamara\.org[.!?]?",
    r"(?:www\.)?amara\.org",
]
# Despedidas de videos como todo el texto o como ultima oracion. Alguien puede dictarlas de verdad ("Gracias por
# ver el video" despues de mandar uno): no se borran sin pedirle opinion a otro motor.
_FINALES = re.compile(
    r"(?:^|(?<=[.!?\n])|(?<=[.!?]\s))\s*¡?\s*(?:(?:muchas\s+)?gracias\s+por\s+ver\s+(?:el|este|mi|mis|los)\s+v[ií]deos?"
    r"|(?:no\s+(?:te\s+)?olvid(?:es|en)\s+(?:de\s+)?)?suscr[ií]b(?:ete|anse|ansen|irte|irse)\s+(?:al|a\s+(?:mi|nuestro|este))\s+canal"
    r"|nos\s+vemos\s+en\s+(?:el|un)\s+pr[oó]ximo\s+v[ií]deo|thanks?\s+(?:you\s+)?for\s+watching)\s*[.!]*\s*$", re.I)
# DUDOSAS si son todo el texto: pueden ser ciertas. Se pide otra opinion, y valen si nadie dice algo mejor y hubo voz.
_ENTERAS = [
    r"subt[ií]tulos?\s+(?:realizados?|creados?|hechos?|por|de|en)\b.{0,60}(?:comunidad|zeoranger|aitor).{0,40}",
    r"m[aá]s informaci[oó]n\s+(?:en\s+)?www\.\S+",
    r"subtitles?\s+by\b.{0,60}",
]
_SOLAS = {"gracias por su atencion", "hasta la proxima", "musica", "aplausos", "thank you", "gracias por ver",
          "suscribete", "no olvides suscribirte"}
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


def sin_despedida(t: str) -> str:
    for _ in range(3):                                      # suelen venir varias juntas
        k = max(0, len(t) - 120)                            # solo la cola: en un texto roto y enorme tardaria minutos
        t = (t[:k] + _FINALES.sub("", t[k:])).rstrip()
    return t


_NUMEROS = {"cero", "uno", "dos", "tres", "cuatro", "cinco", "seis", "siete", "ocho", "nueve"}


def _bucle(palabras: list[str]) -> bool:
    """Un modelo trabado repite lo mismo: algun grupo de 1 a 8 palabras 5 o mas veces seguidas. Un CBU dictado
    cifra por cifra ("cero cero cero...") o una risa ("ja ja ja...") tambien repiten: necesitan muchas mas."""
    n = len(palabras)
    for g in range(1, 9):
        for i in range(0, n - g * 5 + 1):
            base = palabras[i:i + g]
            if g > 1 and len(set(base)) == 1:
                continue                             # es una sola palabra: ya la miro g = 1
            if all(x.isdigit() or x in _NUMEROS for x in base):
                veces = 25
            elif g == 1:
                veces = 15 if len(base[0]) <= 3 else 9
            else:
                veces = 6 if g <= 2 else 5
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


# Motivos que pueden equivocarse: ese texto se guarda por si ningun motor da uno mejor.
POCO = "muy poco texto para tanta voz"
REPITE = "repeticion"
FRASE = "frase tipica de invento"
COLA = "despedida de video al final"
CON_RESPALDO = {POCO, REPITE, FRASE, COLA}


def igual(a: str, b: str) -> bool:
    return _plano(a) == _plano(b)


def cuadra(t: str, voz: float) -> bool:
    """El largo del texto es el que se dice en ese tiempo (entre 4 y 28 letras por segundo)."""
    return 4 * voz <= len(t) + 4 and len(t) <= 28 * max(voz, 0.5)


def motivo_rechazo(crudo: str, segundos: float, voz: float, pista: str = "") -> str | None:
    """None = el texto es creible. Si no, por que no: el que llama prueba con otro motor."""
    if len(crudo) > _TOPE:
        return "demasiado texto para ese audio"
    limpio = limpiar(crudo, _TOPE)
    if not limpio or not re.search(r"\w", limpio):
        return "vacio"
    p = _plano(limpio)
    corto = sin_despedida(limpio)
    if p in _SOLAS or not corto or any(r.fullmatch(limpio) for r in _RE_ENTERAS):
        return FRASE
    if _otro_alfabeto(limpio):
        return "otro idioma"
    pal = p.split()
    if _repite_pista(pal, pista):
        return "repite la pista"
    if len(limpio) > 40 and len(limpio) > 32 * max(segundos, 0.5):
        return "demasiado texto para ese audio"
    if _bucle(pal):
        return REPITE
    if voz >= 6 and len(p) < 1.5 * voz:
        return POCO
    return COLA if corto != limpio else None
