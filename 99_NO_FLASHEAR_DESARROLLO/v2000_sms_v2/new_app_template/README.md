# Plantilla de Nuevas Apps MOCOR 20A (`new_app_template/`)

Genera aplicaciones nativas Nokia S30+ para el **UNIWA V2000** respetando todas las reglas ABI del firmware (`0x88D24000`, `.data == 0`, `.bss == 0`, pila `<= 512 B`, `WIN_ID` seguro en `0x003E0100+` y barra de estado nativa de `18 px`).

## Uso rápido

```powershell
cd C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2
python new_app_template\create_app.py mi_app --title "Mi App"
```

Qué hace automáticamente `create_app.py`:
1. Reserva un bloque libre de 16 IDs en `0x003E0100..0x003E0FFF` (`WIN_<APP>_MAIN` y `CTRL_<APP>_EDIT`) registrándolo en `mocor_abi_catalog.json` vía `add_discovery.py window-id`.
2. Crea `apps/mi_app/mi_app.h` y `apps/mi_app/mi_app.c` usando los widgets de `include/nokia_ui.h` y `include/v2000_sdk_strict.h`.
3. Registra la app en `apps_registry.json` para que `build_v2000_sms_v2.py`, `emulator/mocor_emu.py`, `sim_run.py`, `sim_gui.py` y `check_v2000.py` la compilen, la validen y puedan abrirla directamente.

## Anatomía segura de una app

- **Cero RAM estática**: todo estado vive en una estructura alojada con `sdk_SCI_ALLOCA` en `<app>_open()`, asociada a la ventana mediante `msdk_mmk_create_win(win_tab, (uint32)st)` y liberada en `MSG_CLOSE_WINDOW` (`0 B` de heap en reposo).
- **Sin direcciones crudas `0x88xxxxxx`**: solo wrappers `msdk_*` / `nokia_*`.
- **Default `return 0u;`** en `win_proc` (nunca llamar handlers globales como `0x8835a992`).
- **Compilación y prueba inmediata**:
  ```powershell
  python build_v2000_sms_v2.py
  python sim_run.py --macro "open_app:mi_app;assert_win:WIN_MI_APP_MAIN;shot:01_mi_app"
  python sim_gui.py --app mi_app
  python C:\V2000\.agents\skills\mocor-v2000\scripts\check_v2000.py
  ```
