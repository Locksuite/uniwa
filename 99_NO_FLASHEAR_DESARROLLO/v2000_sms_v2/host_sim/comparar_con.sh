#!/bin/sh
# Corre sim_regress.c contra el codigo de un commit anterior, para comprobar que
# cada prueba de regresion fallaba antes del arreglo.  Uso: comparar_con.sh [commit]
set -e
cd "$(dirname "$0")/.."
C=${1:-d57ca43}
D=$(mktemp -d)
P=$(git rev-parse --show-prefix)
git -C "$(git rev-parse --show-toplevel)" archive "$C" "${P}src" "${P}include" | tar -x -C "$D"
O="$D/$P"
python3 -I host_sim/gen_host_sdk.py >/dev/null
# El sms_v2_main.c anterior no compilaba en el simulador: se deja solo la logica en C
python3 -I - "$O/src/sms_v2_main.c" <<'PY'
import sys
p = sys.argv[1]; s = open(p, encoding="utf-8").read()
if "V2000_HOST_SIM" not in s:
    def cut(s, a, b, new=""):
        i = s.index(a); return s[:i] + new + s[s.index(b):]
    s = cut(s, '#include "../apps/hebrew_cal', "/* Classic SMS main menu window ID")
    s = cut(s, "/* Resume Stock EnterMainSms", "void sms_v2_hook_enter_main(void)", "static void enter_main_stock_resume(void) { }\n")
    s = s[:s.index("/* --- Hook 5: Signal Switch Wrappers")]
    open(p, "w", encoding="utf-8").write(s)
PY
[ -n "$SIM_CC" ] || SIM_CC="python3 -m ziglang cc -target x86-linux-musl -fno-sanitize=all"
S=""
for f in nokia_ui sms_v2_nv1500 sms_v2_rtc_draft sms_v2_store sms_v2_ui_common sms_v2_ui_list sms_v2_ui_thread sms_v2_ui_compose sms_v2_voice sms_v2_main; do S="$S $O/src/$f.c"; done
CC="$SIM_CC -O1 -g -w -DV2000_HOST_SIM -DCODIGO_ANTERIOR -DSMSV2_VOICE_BACKEND=1 -I$O/include -Ihost_sim -Ihost_sim/gen -fno-strict-aliasing"
$CC $S host_sim/host_sdk.c host_sim/gen/host_sdk_stubs.c host_sim/sim_regress.c -o "$D/regresion" &
$CC $S host_sim/host_sdk.c host_sim/gen/host_sdk_stubs.c host_sim/sim_fuzz.c -o "$D/fuzz" &
wait
cd host_sim
"$D/regresion" || true
echo; "$D/fuzz" 8 4000 || true
rm -rf "$D"
