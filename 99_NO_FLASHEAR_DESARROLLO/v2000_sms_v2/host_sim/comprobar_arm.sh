#!/bin/sh
# Compila el payload para ARM con clang (sin arm-none-eabi-gcc) y corre los gates del repo:
# -Werror, .data/.bss = 0, accesos alineados, frames <= 512 B y cadena de pila.
# No reemplaza a build_v2000_sms_v2.py: solo comprueba. Uso: comprobar_arm.sh [backend de voz]
set -e
cd "$(dirname "$0")/.."
V=${1:-3}
B=$(mktemp -d); trap 'rm -rf "$B"' EXIT
CF="--target=arm-none-eabi -mcpu=cortex-a7 -mthumb -mno-unaligned-access -mfloat-abi=soft -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fstack-usage -Iinclude -Iapps/hebrew_cal -Iapps/zmanim -DSMSV2_VOICE_BACKEND=$V -DSMSV2_VOICE_APIS_VERIFIED=1"
for f in src/nokia_ui.c src/sms_v2_*.c src/voz/*.c apps/hebrew_cal/*.c apps/zmanim/*.c; do
    case $f in apps/*) N=-Wno-string-concatenation ;; *) N= ;; esac
    ( clang $CF $N -c "$f" -o "$B/$(basename "$f" .c).o" || touch "$B/mal" ) &
done
wait
[ ! -e "$B/mal" ] || exit 1
# Division de 64 bits: en la ROM la pone libgcc; aca alcanza con que el enlace cierre
printf '.syntax unified\n.thumb\n.global __aeabi_ldivmod, __aeabi_uldivmod\n.type __aeabi_ldivmod,%%function\n.type __aeabi_uldivmod,%%function\n.thumb_func\n__aeabi_ldivmod:\n.thumb_func\n__aeabi_uldivmod:\nbx lr\n' > "$B/div.s"
clang --target=arm-none-eabi -mcpu=cortex-a7 -c "$B/div.s" -o "$B/zdiv.o"
ld.lld -T custom.ld "$B"/*.o -o "$B/payload.elf"
llvm-size -A "$B/payload.elf" | grep -E "^\.(text|data|bss)"
python3 -I payload_gates.py "$B/payload.elf" "$B"/*.su --objdump llvm-objdump
