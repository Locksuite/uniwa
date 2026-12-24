# Protocolo de Ingesta de Conocimiento MOCOR

Sigue este flujo cuando el usuario pida: *"mira el proyecto mocor-v2000 y agregale lo que aprendiste"*, o al descubrir cualquier función, struct, crasher, window ID o slot de `mmi_res` en Stock V05.

## Paso 1: Verificar en el binario Stock V05 (NO de memoria)
Inspecciona el desensamblado real en `99_NO_FLASHEAR_DESARROLLO/scratch/fw_b28b/EXEC_USER_IMAGE.bin`:

```powershell
python C:\V2000\.agents\skills\mocor-v2000\scripts\inspect_stock_api.py 0x88XXXXXX --count 35
```

Confirma antes de guardar:
- **Dirección exacta de entrada** (par en Stock; si es Thumb, el puntero de llamada lleva `| 1`).
- **Modo real** (`thumb`, `arm32` para veneers `0x8809xxxx`, o `data`).
- **Firma real** (orden exacto de parámetros `r0..r3` + pila, puntero vs valor, RGB565 vs RGB888, tamaño de structs).
- Si es un **crasher/bug** o firma incompatible, decídete por registrarlo como `forbidden` en vez de `api`.

## Paso 2: Registrar en `mocor_abi_catalog.json` con `add_discovery.py`
Usa el helper (nunca edites el JSON a ciegas; primero puedes probar con `--dry-run`):

- **Nueva API verificada**:
  ```powershell
  python C:\V2000\.agents\skills\mocor-v2000\scripts\add_discovery.py api `
    --addr 0x88XXXXXX --mode thumb --name NombreStock `
    --sig "uint32 NombreStock(uint32 a, void *b)" --category mmk `
    --macro sdk_NombreStock --notes "Verificado en EXEC_USER_IMAGE.bin"
  ```
- **Nueva dirección prohibida / crasher**:
  ```powershell
  python C:\V2000\.agents\skills\mocor-v2000\scripts\add_discovery.py forbidden `
    --addr 0x88XXXXXX --name NombreFuncion `
    --reason "Causa reinicio/assert por..." --replacement "Usar sdk_..."
  ```
- **Nuevo struct u offset / Window ID / Slot `mmi_res` / Nota**:
  - `add_discovery.py struct --name MY_STRUCT_T --size 24 --verified-at 0x88XXXXXX --fields "field:+0x04 (uint16)"`
  - `add_discovery.py window-id --id 0x003E0100 --name WIN_MIAPP_MAIN`
  - `add_discovery.py res-slot --slot 123 --desc "Mi icono o sprite (mod[0])"`
  - `add_discovery.py note --category rtc --summary "Hallazgo verificado..."`

## Paso 3: Documentar y Agregar Regresión
1. Si es una regla arquitectónica importante, agrégala breve y clara a [mocor_architecture.md](./mocor_architecture.md) o [mmi_res_guide.md](./mmi_res_guide.md).
2. Si agregaste un `forbidden`, agrega también su VA par a `SDK_HOOKS` (`FORBIDDEN_*`) en `verify_emulation_v2.py` si aplica.
3. Si descubriste un nuevo `WIN_ID` en `0x003E0100+`, reserva el ID en `window_id_registry.allocated` para evitar colisiones entre apps.

## Paso 4: Validar Integridad Final
```powershell
python C:\V2000\.agents\skills\mocor-v2000\scripts\check_v2000.py
```
El comando debe salir con **código `0`**.
