#!/usr/bin/env bash
# Despliegue en 1 comando del Worker de dictado VD1 en dictado.locksuite.download:8080.
# Requiere: CLOUDFLARE_API_TOKEN (con permisos Workers Scripts:Edit, Workers Routes:Edit,
#           DNS:Edit y Zone Configuration Rules:Edit sobre locksuite.download).
# Opcionales: GROQ_API_KEY, OPENAI_API_KEY, CF_DOMAIN (default locksuite.download),
#             CF_SUBDOMAIN (default dictado), CF_PORT (default 8080).
set -euo pipefail
cd "$(dirname "$0")"

DOMAIN="${CF_DOMAIN:-locksuite.download}"
SUB="${CF_SUBDOMAIN:-dictado}"
HOST="${SUB}.${DOMAIN}"
PORT="${CF_PORT:-8080}"
NAME="uniwa-dictado"

if [ -z "${CLOUDFLARE_API_TOKEN:-}" ]; then
  echo "Falta CLOUDFLARE_API_TOKEN en el entorno." >&2
  exit 1
fi

cf_api() {
  local method="$1" path="$2" body="${3:-}"
  if [ -n "$body" ]; then
    curl -fsS -X "$method" "https://api.cloudflare.com/client/v4${path}" \
      -H "Authorization: Bearer ${CLOUDFLARE_API_TOKEN}" \
      -H "Content-Type: application/json" \
      --data "$body"
  else
    curl -fsS -X "$method" "https://api.cloudflare.com/client/v4${path}" \
      -H "Authorization: Bearer ${CLOUDFLARE_API_TOKEN}"
  fi
}

echo "== 1/6: Buscando zona ${DOMAIN} en Cloudflare"
ZONE_ID=$(cf_api GET "/zones?name=${DOMAIN}" | node -e "const d=JSON.parse(require('fs').readFileSync(0,'utf8')); if(!d.success||!d.result.length) process.exit(1); console.log(d.result[0].id);")
echo "Zona OK"

echo "== 2/6: Verificando registro DNS proxied para ${HOST}"
REC_CNT=$(cf_api GET "/zones/${ZONE_ID}/dns_records?name=${HOST}" | node -e "const d=JSON.parse(require('fs').readFileSync(0,'utf8')); console.log(d.result ? d.result.length : 0);")
if [ "$REC_CNT" = "0" ]; then
  cf_api POST "/zones/${ZONE_ID}/dns_records" "{\"type\":\"AAAA\",\"name\":\"${HOST}\",\"content\":\"100::\",\"proxied\":true,\"ttl\":1,\"comment\":\"UNIWA V2000 VD1 dictation Worker\"}" >/dev/null
  echo "DNS AAAA 100:: (proxied) creado para ${HOST}"
else
  echo "Registro DNS para ${HOST} ya existe (no se modifica)."
fi

echo "== 3/6: Permitiendo HTTP WS solo en ${HOST} sin perder HTTPS en el resto de ${DOMAIN}"
AUH_VAL=$(cf_api GET "/zones/${ZONE_ID}/settings/always_use_https" | node -e "const d=JSON.parse(require('fs').readFileSync(0,'utf8')); console.log(d.result && d.result.value ? d.result.value : 'off');")
if [ "$AUH_VAL" = "on" ]; then
  REDIR_JSON=$(cf_api GET "/zones/${ZONE_ID}/rulesets/phases/http_request_dynamic_redirect/entrypoint" 2>/dev/null || echo '{"result":{"rules":[]}}')
  REDIR_PAYLOAD=$(HOST="$HOST" node -e "
    const d = JSON.parse(process.argv[1] || '{}');
    const rules = (d.result && Array.isArray(d.result.rules)) ? d.result.rules : [];
    const expr = 'not ssl and http.host ne \"' + process.env.HOST + '\"';
    const filtered = rules.filter(r => r.description !== 'Force HTTPS except UNIWA dictado');
    filtered.push({
      action: 'redirect',
      action_parameters: {
        from_value: {
          status_code: 301,
          target_url: { expression: 'concat(\"https://\", http.host, http.request.uri.path)' },
          preserve_query_string: true
        }
      },
      expression: expr,
      description: 'Force HTTPS except UNIWA dictado',
      enabled: true
    });
    console.log(JSON.stringify({ rules: filtered }));
  " "$REDIR_JSON")
  cf_api PUT "/zones/${ZONE_ID}/rulesets/phases/http_request_dynamic_redirect/entrypoint" "$REDIR_PAYLOAD" >/dev/null
  cf_api PATCH "/zones/${ZONE_ID}/settings/always_use_https" '{"value":"off"}' >/dev/null
  echo "Always Use HTTPS movido a Redirect Rule (excluye ${HOST})."
fi
RULESET_JSON=$(cf_api GET "/zones/${ZONE_ID}/rulesets/phases/http_config_settings/entrypoint" 2>/dev/null || echo '{"result":{"rules":[]}}')
RULE_PAYLOAD=$(HOST="$HOST" node -e "
  const d = JSON.parse(process.argv[1] || '{}');
  const rules = (d.result && Array.isArray(d.result.rules)) ? d.result.rules : [];
  const expr = 'http.host eq \"' + process.env.HOST + '\"';
  const filtered = rules.filter(r => r.expression !== expr && r.description !== 'UNIWA V2000 dictado HTTP WS');
  filtered.push({
    action: 'set_config',
    action_parameters: { automatic_https_rewrites: false },
    expression: expr,
    description: 'UNIWA V2000 dictado HTTP WS',
    enabled: true
  });
  console.log(JSON.stringify({ rules: filtered }));
" "$RULESET_JSON")
cf_api PUT "/zones/${ZONE_ID}/rulesets/phases/http_config_settings/entrypoint" "$RULE_PAYLOAD" >/dev/null
echo "Regla HTTP solo para ${HOST} aplicada."

echo "== 4/6: Desplegando Worker ${NAME} y ruta ${HOST}/*"
npx -y wrangler@latest deploy --name "$NAME" --route "${HOST}/*"

echo "== 5/6: Generando clave de telefono y cargando secretos"
SEC_HEX=$(node -e "console.log(require('crypto').randomBytes(16).toString('hex'))")
TEL_JSON=$(node scripts/generar_sms.mjs --direccion "${HOST}:${PORT}" --secreto-hex "$SEC_HEX" --solo-json)
SMS_LINE=$(node scripts/generar_sms.mjs --direccion "${HOST}:${PORT}" --secreto-hex "$SEC_HEX" --solo-sms)
printf '%s' "$TEL_JSON" | npx -y wrangler@latest secret put TELEFONOS_JSON --name "$NAME"
if [ -n "${GROQ_API_KEY:-}" ]; then
  printf '%s' "$GROQ_API_KEY" | npx -y wrangler@latest secret put GROQ_API_KEY --name "$NAME"
fi
if [ -n "${OPENAI_API_KEY:-}" ]; then
  printf '%s' "$OPENAI_API_KEY" | npx -y wrangler@latest secret put OPENAI_API_KEY --name "$NAME"
fi

echo "== 6/6: Probando http://${HOST}:${PORT}/salud"
sleep 2
curl -fsS "http://${HOST}:${PORT}/salud" && echo

echo
echo "LISTO. Mandale este SMS al UNIWA V2000 (NO lo compartas):"
echo "$SMS_LINE"
