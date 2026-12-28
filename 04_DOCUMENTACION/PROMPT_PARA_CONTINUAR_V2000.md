# Traspaso y prompt para continuar: UNIWA V2000, ROM V3

Al día el 28/12/2026, rama `rom-mejorada-v3`. La versión anterior de este archivo describía la SMS V2 del 3/12 y su `.pac`, que se reiniciaba en el teléfono: está en el historial de git.

## 1. Dónde está cada cosa

| Qué | Dónde |
|---|---|
| Qué se hizo, por qué y qué falta | `ARCHIVO_MAESTRO_V2000.md`, secciones 26, 27 y 28 |
| Cómo grabarla y probarla, por etapas | `PLAN_ROM_V3.md` |
| Instalar el servidor de dictado (VPS o Cloudflare Worker) | `99_NO_FLASHEAR_DESARROLLO/dictado/LEEME.md` y `cloudflare_worker/README.md` |
| Cómo hablan el teléfono y el servidor | `99_NO_FLASHEAR_DESARROLLO/dictado/PROTOCOLO.md` |
| Código del teléfono | `99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/src/` y `apps/` (`hebrew_cal`, `zmanim`, `epub_reader`, `games`) |
| Direcciones y estructuras verificadas del Stock V05 | `.agents/skills/mocor-v2000/references/mocor_abi_catalog.json` |

Las ROM (`.pac`) y los archivos del fabricante no están en el repositorio: los excluye `.gitignore`.

## 2. Preparar la PC

1. Python 3.11 o más nuevo, y `pip install pillow capstone unicorn`.
2. Un compilador: `arm-none-eabi-gcc` en `99_NO_FLASHEAR_DESARROLLO\tools\bin\`, o `clang` con `lld` en el PATH. La ROM V3 se compiló con clang y lld 18.1.3, y con esos sale idéntica. Con GCC u otra versión el SHA-256 cambia y hay que repetir las pruebas.
3. Estos archivos, que están en el release `v1.0-roms`:
   - `02_BACKUP_STOCK_V05\CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac`
   - `01_FLASHEAR_AQUI\CT16S_V2000_B28B_FOX_S30.pac` (de ahí salen los íconos y los colores)
4. Las tres piezas del Stock V05 en `99_NO_FLASHEAR_DESARROLLO\scratch\fw_b28b\`. Si falta esa carpeta, desde la raíz del proyecto:

```bash
python -c "import sys, pathlib; sys.path.insert(0, '99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2'); import build_v2000_sms_v2 as b; b.STOCK_DIR.mkdir(parents=True, exist_ok=True); [(b.STOCK_DIR / n).write_bytes(b.extract_pac_entry(b.STOCK_PAC, n)) for n in ('EXEC_USER_IMAGE.bin', 'EXEC_KERNEL_IMAGE.bin', 'mmi_res_240X320.bin')]"
```

## 3. Armar y probar

En Windows, desde `99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2`:

```powershell
python build_v2000_sms_v2.py
python verify_emulation_v2.py
python ..\..\.agents\skills\mocor-v2000\scripts\check_v2000.py
```

Las pruebas que encuentran más errores necesitan Linux o WSL, con `pip install ziglang` y `pip install -r requirements.txt` en `dictado/pruebas`. Desde `99_NO_FLASHEAR_DESARROLLO`:

```bash
sh v2000_sms_v2/host_sim/run_sim.sh            # Mensajes con 1.500 SMS, errores conocidos y pasos al azar
sh v2000_sms_v2/host_sim/comprobar_arm.sh      # el mismo código para el chip: memoria, pila y accesos alineados
python3 dictado/pruebas/correr.py              # dictado: teléfono, servidor, cortes e instalador
node dictado/cloudflare_worker/tests/test_worker.mjs # Cloudflare Worker VD1 (vector, ADPCM, E2E WS)
P=../02_BACKUP_STOCK_V05/CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac
O=v2000_sms_v2/out
python3 dictado/verificacion/lista_real.py $P $O/EXEC_USER_IMAGE.bin $O/sms_v2.elf 2 500     # contra la lista de SMS original
python3 dictado/verificacion/firmware_e2e.py $P $O/EXEC_USER_IMAGE.bin $O/sms_v2.elf         # dictado con el audio original (TCP y WS:8080)
```

## 4. Prompt para pegarle a una IA

```text
Vas a continuar la ROM V3 del UNIWA V2000 (Unisoc UMS9117, Cortex-A7, 48 MiB de RAM, MOCOR 20A, pantalla 240x320), en C:\V2000, rama rom-mejorada-v3.

LEÉ PRIMERO, en este orden:
1. AGENTS.md y .agents/skills/mocor-v2000/SKILL.md
2. 04_DOCUMENTACION/ARCHIVO_MAESTRO_V2000.md, sección 26 (las 9 a 25 son historia)
3. 04_DOCUMENTACION/PLAN_ROM_V3.md
4. Si vas a tocar el dictado: 99_NO_FLASHEAR_DESARROLLO/dictado/LEEME.md y PROTOCOLO.md

ESTADO:
- Base Stock V05. Mensajes con 1.500 SMS en hilos, dictado por 4G (TCP + WebSocket 8080 para Cloudflare Worker), tema Nokia S30+/FOX, Cal. Hebreo (`0x51`), Zmanim (`0x52`), Lector Universal (`0x53`), Juegos Nativos (`0x54`, 15 juegos incl. ajedrez `mcu-max`), Captura de pantalla global (`Verde largo` -> `E:\Screenshots\shot_NNNN.bmp`) y telemetría `sales.c` desactivada (`S1`).
- Pasa las 10 suites de verificación sin teléfono (incl. `verify_emulation_v2.py` TEST 0..13). NO corrió en ningún teléfono: no la llames terminada.
- El tamaño (`46.028.786 B`) y el SHA-256 (`6a627b344d8f2bcb956c6f3a3328c87135b95a730abc2187a5ea346592ce0bed`) del `.pac` están en `PLAN_ROM_V3.md`, etapa 0. Si cambiás código, cambian: actualizalos.
- V09 y las G3 llevan un módulo oculto que arma pedidos con el IMSI (26.1). No las uses de base.

REGLAS:
1. No modifiques 01_FLASHEAR_AQUI, 02_BACKUP_STOCK_V05, 03_MI_BACKUP_CELULAR ni scratch/fw_b28b. No leas ni muestres el IMEI.
2. El código va en 0x88D24000 con .data == 0 y .bss == 0, funciones de hasta 512 B de pila y sin accesos desalineados.
3. No llames a una dirección sin verificarla en el catálogo o desensamblarla. Las de forbidden_apis, nunca.
4. No toques la barra de estado (y < 18), los bloqueos K1 a K8, VoLTE V1 a V4 ni idiomas I1 a I4, ni actives el firewall V5/V6.
5. Cada cambio de estado o borrado de un SMS deja un aviso en una cola de 500 lugares; si se llena, el teléfono se reinicia. Lo masivo va en tandas (JOB_VENTANA).
6. No bloquees la tarea de la pantalla: nada de esperas ni de sci_gethostbyname_ext.
7. Un error corregido lleva una prueba que falle con el código viejo. Preferí las que corren contra el código original del teléfono: las de estados de SMS y reintentos encontraron errores que el simulador no veía.
8. Nada de claves, IMEI ni .pac en el repositorio, que es público.
9. Al terminar: armar, correr todas las pruebas de la parte 3, y actualizar el Archivo Maestro, el PLAN y el catálogo.

QUÉ QUIERO HACER AHORA:
[Por ejemplo: "grabé la ROM y en la etapa 1 pasó esto: ..."]
```

## 5. Lo que sigue

1. Probarla en un V2000 que haya venido con V05, con `PLAN_ROM_V3.md` (incluye etapa 4b: Lector, Juegos, Captura y `sales.c` S1).
2. Desplegar el Cloudflare Worker (`dictado/cloudflare_worker/`) en `locksuite.download` (con plugin de Cloudflare en una nueva conversación o con `CLOUDFLARE_API_TOKEN`) o VPS Python, y medir precisión con `evaluar`.
3. Mezclar el PR #1 cuando la prueba en hardware salga bien.
