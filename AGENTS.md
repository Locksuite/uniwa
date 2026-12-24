# Reglas de Trabajo — Proyecto UNIWA V2000 (MOCOR 20A)

Antes de editar código C, `build_v2000_sms_v2.py`, `nokia_theme_res.py` o investigar binarios Stock en `C:\V2000`:

1. **Activa y sigue el skill [mocor-v2000](file:///c:/V2000/.agents/skills/mocor-v2000/SKILL.md)** (`C:\V2000\.agents\skills\mocor-v2000\SKILL.md`).
2. **Backups intocables**: Nunca modifiques `01_FLASHEAR_AQUI/`, `02_BACKUP_STOCK_V05/`, `03_MI_BACKUP_CELULAR/` ni `99_NO_FLASHEAR_DESARROLLO/scratch/fw_b28b/`.
3. **Invariantes obligatorios**:
   - Código inyectado en `0x88D24000` (`v2000_sms_v2/`) debe mantener **`.data == 0`**, **`.bss == 0`**, pila `<= 512 B` y compilar con `-O2 -Wall -Wextra -Werror`.
   - Mantener intacta la barra de estado nativa de `18 px` (`y = 0..17`).
   - Preservar `mmi_res_240X320.bin == 11,598,348 B` y **NO** aplicar firewall PDP `V5/V6` en `0x88B093FE`.
   - Nunca llamar ninguna dirección de `forbidden_apis` ni inventar direcciones `0x88xxxxxx` sin verificarlas en `mocor_abi_catalog.json` / `inspect_stock_api.py`.
4. **Verificación obligatoria tras editar código o recursos**:
   - `python build_v2000_sms_v2.py`
   - `python verify_emulation_v2.py`
   - `python C:\V2000\.agents\skills\mocor-v2000\scripts\check_v2000.py`
5. **Plan maestro y aprendizaje continuo**: Consulta [PLAN_ENTORNO_MOCOR_V2000.md](file:///c:/V2000/04_DOCUMENTACION/PLAN_ENTORNO_MOCOR_V2000.md) para ejecutar las Fases 2–4 o incorporar nuevos hallazgos de MOCOR con `add_discovery.py`, y actualiza [ARCHIVO_MAESTRO_V2000.md](file:///c:/V2000/04_DOCUMENTACION/ARCHIVO_MAESTRO_V2000.md) al cerrar cambios.
