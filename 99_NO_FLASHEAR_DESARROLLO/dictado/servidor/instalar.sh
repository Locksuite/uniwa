#!/bin/sh
# Instala el servidor de dictado en un Ubuntu 24.04 recien creado, con Docker.
#   sudo sh instalar.sh                                    primer servidor: pregunta la IP y las claves
#   sudo sh instalar.sh --direccion IP1:7411,IP2:7411      primero de dos: el SMS ya lleva las dos direcciones
#   sudo sh instalar.sh --sms "DICTADO1 ..."               el segundo, con el SMS que mostro el primero
#   sudo sh instalar.sh --nueva-clave [--direccion ...]    borra los telefonos cargados y hace un SMS nuevo
#   sudo sh instalar.sh --estado                           solo mira como esta, sin tocar nada
# Se puede correr de nuevo sin miedo: no pisa config.toml ni .env, y sin opciones tampoco toca los telefonos.
set -eu
cd "$(dirname "$0")"
DIRECCION="" SMS="" NUEVA="" ESTADO=""
while [ $# -gt 0 ]; do
    case "$1" in
        --direccion) DIRECCION="${2:?falta la direccion}"; shift 2 ;;
        --sms) SMS="${2:?falta el SMS, entre comillas}"; shift 2 ;;
        --nueva-clave) NUEVA=1; shift ;;
        --estado) ESTADO=1; shift ;;
        *) echo "No conozco la opcion $1" >&2; exit 2 ;;
    esac
done
[ "$(id -u)" = 0 ] || { echo "Correlo con sudo: sudo sh instalar.sh" >&2; exit 2; }

salud() { # termina bien cuando ya no hay nada cargando
    docker compose exec -T dictado python -c "
import json, sys, urllib.request, urllib.error
try: r = urllib.request.urlopen('http://127.0.0.1:7412/salud', timeout=4)
except urllib.error.HTTPError as e: r = e
d = json.loads(r.read())
print(d['estado'])
for x in d['avisos']: print('  -', x)
sys.exit(any(m['local'] and not m['listo'] for m in d['motores']))" 2>/dev/null
}
if [ -n "$ESTADO" ]; then
    s=$(salud) || true
    echo "Estado: ${s:-no contesta}"
    case "$s" in bien*) ;; *) echo "Para ver que pasa: sudo docker compose logs --tail 50" ;; esac
    exit 0
fi

echo "== 1 de 5: Docker"
if ! docker compose version >/dev/null 2>&1; then
    export DEBIAN_FRONTEND=noninteractive        # en un servidor recien creado apt suele estar ocupado: esperarlo
    apt-get -o DPkg::Lock::Timeout=300 update -q || { sleep 20; apt-get -o DPkg::Lock::Timeout=300 update -q; }
    apt-get -o DPkg::Lock::Timeout=300 install -y -q docker.io docker-compose-v2
    docker compose version >/dev/null || { echo "No pude instalar Docker. Hace falta Ubuntu 24.04." >&2; exit 1; }
fi

echo "== 2 de 5: configuracion"
[ -f config.toml ] || cp config.ejemplo.toml config.toml
preguntar() { # variable, texto: no se ve en pantalla lo que se escribe
    v=""
    if [ -t 0 ]; then
        printf '%s (Enter = no usar): ' "$2" >&2
        stty -echo; IFS= read -r v || true; stty echo; echo >&2
    fi
    printf '%s=%s\n' "$1" "$v"
}
if [ ! -f .env ]; then
    (umask 077; { preguntar GROQ_API_KEY "Clave de Groq"; preguntar OPENAI_API_KEY "Clave de OpenAI"; } > .env.nuevo)
    mv .env.nuevo .env
fi
kb=$(awk '/^MemTotal/ {print $2}' /proc/meminfo)
[ "$kb" -ge 3500000 ] || echo "OJO: este servidor tiene menos de 4 GB de RAM. El motor local puede no entrar." >&2

echo "== 3 de 5: armar la imagen (tarda unos minutos)"
docker compose build -q

echo "== 4 de 5: el telefono"
TEXTO=""
mostrar() {
    echo
    echo "Mandale este SMS al V2000, tal cual. Alla: abrir el mensaje, Opciones, Activar dictado, Aceptar."
    echo "Es la llave de tu servidor: no lo compartas."
    echo
    echo "$TEXTO"
    echo
}
LISTA=/datos/telefonos.json
if [ -n "$NUEVA" ]; then     # aparte, y recien al final pisa la vieja: si algo sale mal, todo queda como estaba
    LISTA=/datos/telefonos.nuevo.json
    docker compose run --rm -T --entrypoint rm dictado -f "$LISTA"
fi
if [ -n "$SMS" ]; then
    docker compose run --rm -T dictado clave --archivo "$LISTA" --nombre V2000 --sms "$SMS"
elif [ -z "$DIRECCION$NUEVA" ] && docker compose run --rm -T --entrypoint test dictado -s /datos/telefonos.json; then
    echo "Ya habia un telefono cargado: lo dejo como esta. Si perdiste el SMS: sudo sh instalar.sh --nueva-clave"
else
    if [ -z "$DIRECCION" ]; then
        ip=$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p')
        case "$ip" in 10.*|192.168.*|172.1[6-9].*|172.2[0-9].*|172.3[01].*|100.6[4-9].*|100.[7-9]?.*|100.1[01]?.*|100.12[0-7].*) ip="" ;; esac
        if [ -t 0 ]; then
            printf 'IP publica de este servidor%s: ' "${ip:+ (Enter = $ip)}" >&2
            IFS= read -r r || true
            [ -z "$r" ] || ip="$r"
        fi
        [ -n "$ip" ] || { echo "No se cual es la IP publica. Corre: sudo sh instalar.sh --direccion LA_IP:7411" >&2; exit 2; }
        DIRECCION="$ip:7411"
    fi
    TEXTO=$(docker compose run --rm -T dictado clave --archivo "$LISTA" --nombre V2000 --direccion "$DIRECCION" 2>/dev/null) || { echo "La direccion va como IP:7411, o dos separadas por coma: $DIRECCION" >&2; exit 2; }
fi
[ -z "$NUEVA" ] || docker compose run --rm -T --entrypoint mv dictado -f "$LISTA" /datos/telefonos.json
[ -z "$TEXTO" ] || mostrar      # ya: si se corta la conexion mientras baja el modelo, el SMS no se pierde

echo "== 5 de 5: arrancar"
if command -v ufw >/dev/null 2>&1 && ufw status 2>/dev/null | grep -q '^Status: active'; then ufw allow 7411/tcp; fi
docker compose up -d --force-recreate
n=0
until s=$(salud); do
    n=$((n + 1)); [ "$n" -lt "${ESPERA:-90}" ] || break
    [ "$n" -ne 1 ] || echo "Preparando el motor local. La primera vez baja el modelo: puede tardar varios minutos."
    sleep "${CADA:-10}"
done
echo
echo "Estado: ${s:-no contesta}"
case "$s" in bien*) ;; *) echo "Para ver que pasa: sudo docker compose logs --tail 50" ;; esac
[ -z "$TEXTO" ] || mostrar
grep -q '^presupuesto_usd_mes = 0' config.toml && echo "OJO: en config.toml hay un motor sin tope de gasto (presupuesto_usd_mes = 0)." || true
