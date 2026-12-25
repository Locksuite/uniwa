#!/bin/sh
# Compila y corre el simulador host (Linux x86, 32 bits), todo en paralelo:
#   voz simulada y sin voz (sim_main), regresion de errores conocidos (sim_regress) y fuzz.
# Usa `gcc -m32` si hay soporte; si no, el compilador de ziglang (PyPI, trae su libc de 32 bits).
# Variables: SIM_CC (compilador), FUZZ_SEEDS (cantidad de semillas), FUZZ_STEPS (pasos por semilla).
set -e
cd "$(dirname "$0")/.."
python3 -I host_sim/gen_host_sdk.py >/dev/null
SRCS="src/nokia_ui.c src/sms_v2_nv1500.c src/sms_v2_rtc_draft.c src/sms_v2_store.c src/sms_v2_ui_common.c src/sms_v2_ui_list.c src/sms_v2_ui_thread.c src/sms_v2_ui_compose.c src/sms_v2_voice.c src/sms_v2_voice_red.c src/sms_v2_main.c host_sim/host_sdk.c host_sim/gen/host_sdk_stubs.c"
CF="-O1 -g -DV2000_HOST_SIM -Iinclude -Ihost_sim -Ihost_sim/gen -Wall -Wextra -Wno-unused-parameter -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast -fno-strict-aliasing"
mkdir -p out
if [ -z "$SIM_CC" ]; then
    if printf '#include <stdio.h>\nint main(void){return 0;}\n' | gcc -m32 -x c - -o out/.probe32 2>/dev/null; then
        SIM_CC="gcc -m32"
    elif python3 -m ziglang version >/dev/null 2>&1; then
        SIM_CC="python3 -m ziglang cc -target x86-linux-musl -fno-sanitize=all"
    else
        echo "Falta un compilador de 32 bits: pip install ziglang (o gcc con soporte -m32)" >&2
        exit 2
    fi
    rm -f out/.probe32
fi
B=$(mktemp -d); trap 'rm -rf "$B"' EXIT
# 1) objetos: cada fuente una vez por backend
JOBS=$(nproc 2>/dev/null || echo 2)
for v in 0 1; do for f in $SRCS host_sim/sim_main.c host_sim/sim_regress.c host_sim/sim_fuzz.c; do
    echo "$SIM_CC $CF -DSMSV2_VOICE_BACKEND=$v -c $f -o $B/$(basename "$f" .c).$v.o"
done; done | xargs -P "$JOBS" -I{} sh -c '{}'
objs() { for f in $SRCS; do printf '%s ' "$B/$(basename "$f" .c).$1.o"; done; }
O0=$(objs 0); O1=$(objs 1)
$SIM_CC $O1 "$B/sim_main.1.o" -o out/sim_v2_voz_simulada &
$SIM_CC $O0 "$B/sim_main.0.o" -o out/sim_v2_rom_real &
$SIM_CC $O1 "$B/sim_regress.1.o" -o "$B/regresion_voz" &
$SIM_CC $O0 "$B/sim_regress.0.o" -o "$B/regresion_rom" &
$SIM_CC $O1 "$B/sim_fuzz.1.o" -o "$B/fuzz" &
wait
cd host_sim
R="$B/r"; mkdir "$R"
( ../out/sim_v2_voz_simulada ../out/sim > "$R/1" 2>&1 || echo 1 > "$R/bad1" ) &
( ../out/sim_v2_rom_real ../out/sim_rom_real > "$R/2" 2>&1 || echo 1 > "$R/bad2" ) &
( "$B/regresion_voz" ../out/sim > "$R/3" 2>&1 || echo 1 > "$R/bad3" ) &
( "$B/regresion_rom" ../out/sim_rom_real > "$R/4" 2>&1 || echo 1 > "$R/bad4" ) &
( "$B/fuzz" "${FUZZ_SEEDS:-24}" "${FUZZ_STEPS:-5000}" > "$R/5" 2>&1 || echo 1 > "$R/bad5" ) &
wait
n=1
for t in "Voz SIMULADA (demo de la UI completa)" "Voz NONE (igual que la ROM sin dictado)" "Regresion con voz simulada" "Regresion sin voz" "Fuzz"; do
    echo "=== $t ==="; cat "$R/$n"; echo; n=$((n + 1))
done
if ls "$R"/bad* >/dev/null 2>&1; then echo "HAY FALLAS"; exit 1; fi
echo "TODO OK"
