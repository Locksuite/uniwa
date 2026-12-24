#!/bin/sh
# Compila y corre el simulador host (Linux x86, requiere gcc-multilib para -m32).
set -e
cd "$(dirname "$0")/.."
python3 -I host_sim/gen_host_sdk.py >/dev/null
SRCS="src/nokia_ui.c src/sms_v2_nv1500.c src/sms_v2_rtc_draft.c src/sms_v2_store.c src/sms_v2_ui_common.c src/sms_v2_ui_list.c src/sms_v2_ui_thread.c src/sms_v2_ui_compose.c src/sms_v2_voice.c host_sim/host_sdk.c host_sim/gen/host_sdk_stubs.c host_sim/sim_main.c"
CF="-m32 -O1 -g -DV2000_HOST_SIM -Iinclude -Ihost_sim -Ihost_sim/gen -Wall -Wextra -Wno-unused-parameter -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast -fno-strict-aliasing"
mkdir -p out
gcc $CF -DSMSV2_VOICE_BACKEND=1 $SRCS -o out/sim_v2_voz_simulada
gcc $CF -DSMSV2_VOICE_BACKEND=0 $SRCS -o out/sim_v2_rom_real
cd host_sim
echo "=== Backend de voz SIMULADO (demo de la UI completa) ==="
../out/sim_v2_voz_simulada ../out/sim
echo
echo "=== Backend de voz NONE (igual que la ROM real) ==="
../out/sim_v2_rom_real ../out/sim_rom_real
