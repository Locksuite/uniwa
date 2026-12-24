---
name: unisoc-mocor-modding
description: >-
  עריכה, התאמה אישית, חילוץ ובנייה של אפליקציות נייטיב, תפריטים, מחרוזות וקבצי מידע
  (.pac, EXEC_USER_IMAGE.bin, MMIRes) למכשירי מקשים Unisoc UMS9117 / Mocor RTOS
  ברזולוציית 240x320.
  יש להשתמש בסקיל זה בכל פעם שמשתמש מבקש לשנות, להוסיף, לתרגם או לתקן אפליקציות,
  תפריטים, הגדרות או קבצים בקושחת .pac למכשיר זה.
---

# סקיל פיתוח ועריכת קושחה למכשירי Unisoc UMS9117 / Mocor RTOS

סקיל זה מספק את תהליך העבודה המדויק, מפת הזיכרון, ממשקי מערכת ההפעלה (APIs) והכלים לבדיקה, עריכה ובנייה של אפליקציות C נייטיב (Thumb-2) וטלאי קושחה עבור קובצי `.pac` של `Unisoc UMS9117` (`MOCOR_20A`, 240x320).

## כלים מהירים

- **כלי PAC לקושחה**: [scripts/pac_tool.py](./scripts/pac_tool.py)
  - בדיקת מחיצות ואימות CRC: `python scripts/pac_tool.py info <file.pac>`
  - חילוץ כל המחיצות: `python scripts/pac_tool.py extract <file.pac> <out_dir>`
  - חיפוש מחרוזות בעברית/אנגלית: `python scripts/pac_tool.py strings <file.pac> [query]`
  - החלפת מחיצה ותיקון CRC: `python scripts/pac_tool.py replace <in.pac> UserImg <new_userimg.bin> <out.pac>`
  - חישוב מחדש של `wCRC1`/`wCRC2` אחרי עריכות בינאריות: `python scripts/pac_tool.py fixcrc <file.pac>`
- **קבצי כותרת של ה-SDK הנייטיב (C)**:
  - [resources/mocor_api.h](./resources/mocor_api.h) — כתובות מאומתות של Mocor RTOS Thumb API (`SFS_*`, `MMK_*`, `GUISTR_*`, `GUILCD_*`, `SCI_ALLOCA/FREE`, קודי מקשים).
  - [resources/linker.ld](./resources/linker.ld) — סקריפט Linker המכוון לאזור ה-`0x88EC5000` (יש להתאים את `ORIGIN` בהתאם לאזורים הפנויים ב-`.pac` היעד).
- **מפת קושחה ו-Hooks מפורטת**: [references/firmware_map.md](./references/firmware_map.md)

## תהליך עבודה 1: בדיקה ועריכה של קבצים / מחרוזות בתוך PAC

1. **בדוק את מבנה ה-`.pac` ואמת CRC** לפני ביצוע שינויים:
   ```bash
   python scripts/pac_tool.py info <path/to/firmware.pac>
   ```
2. **לעולם אל תדרוס מחרוזות ב-`UserImg` או `MMIRes` במחרוזות ארוכות יותר**; יש להיכנס בגבולות ה-buffer הקיים (המסתיים ב-null) או למקם מחרוזת UTF-16LE חדשה באזור `0x00` פנוי וליירט את מזהה הטקסט שלה בשרשרת ה-hook של `MMI_GetLabelTextByLang` (ראה [references/firmware_map.md](./references/firmware_map.md)).
3. **בדוק אזורי `0x00` פנויים** לפני כתיבת קוד/מידע חדש: ודא שכל הטווח המיועד מכיל בתים של `0x00` בקובץ ה-`.pac` הספציפי שאותו אתה עורך (למשל, אם `0x88EC0100..0x88EC4800` כבר תפוס ע"י אפליקציה, מקם קוד חדש ב-`0x88EC5000` או `0x88ED0000`).
4. **חשב תמיד מחדש את ה-CRC של ה-PAC** (`wCRC1` על `pac[:2120]`, ו-`wCRC2` על `pac[2124:]` באמצעות Spreadtrum CRC-16 `0xA001`, ערך התחלתי `0`) אחרי כל שינוי, ואמת עם `pac_tool.py info`.

## תהליך עבודה 2: הוספה או עדכון של אפליקציית C נייטיב (Thumb-2)

1. **Toolchain**: קמפל באמצעות `arm-none-eabi-gcc` (ב-Mac: דרך Homebrew ב-PATH; ב-Windows: `C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin`):
   ```bash
   arm-none-eabi-gcc -mcpu=cortex-a7 -mthumb -Os -Wall -Wextra -ffreestanding -fno-builtin -nostdlib -nostartfiles -T linker.ld entry.S app.c -lgcc -o app.elf
   arm-none-eabi-objcopy -O binary app.elf app.bin
   ```
   - ודא ש-`.data` ו-`.bss` ריקים (גודל 0) או מאופסים במפורש בעלייה (בקוד XIP/ROM יש לשמור קבועים כ-`const` ב-`.rodata` ולהקצות זיכרון משתנה על ה-heap דרך `SCI_ALLOCA`).
   - בחר תמיד `APP_WIN_ID` פנוי (בדוק התנגשויות ב-`UserImg` קודם לכן).
2. **חיבור לתפריטים ולתוויות (Menu & Label Hooking)**:
   - אתר רשומת `MMI_MENU_ITEM_T` ריקה (40 בתים) בקבוצת התפריט הרלוונטית (לתפריט הראשי `0x88140494`: `item_ptr = 0x88D87BF0`, **`item_count` ב-`+0x18` = `0x881404AC`**), או העתק את המערך לאזור פנוי ועדכן את `item_ptr` (`+0x00`) ו-`item_count` (`+0x18`). ודא גם שה-`menu_id` לא חסום בטבלת סינון דינמית אם קיימת בקושחת היעד.
   - התחבר ל-hook הפעלת התפריט בקושחת היעד (או למצביע ההמשך של ה-hook האחרון בשרשרת) כדי לתפוס את ה-`menu_id` החדש שלך ולקרוא ל-`YourApp_Open()`.
   - התחבר ל-hook התוויות ב-`MMI_GetLabelTextByLang` (`0x88B50CE8`, או למצביע ההמשך האחרון בשרשרת) כדי להחזיר את הכותרת שלך ב-UTF-16LE עבור ה-`MMI_TEXT_ID_T` המותאם שלך (למשל `0x4000F002`).
3. **כללי ממשק וקלט עבור Mocor 240x320**:
   - השאר את `y = 0..17` (`STATUS_H = 18`) ללא מגע, אלא אם כן בכוונתך להסתיר את שורת המצב.
   - העבר תמיד את המקש האדום `KEY_RED` (`(msg_id & 0xFF) == 0x18` עם `(msg_id & 0xFB00) == 0xFA00`) בחזרה למערכת ההפעלה (`return 0;`) כדי שמקש הניתוק/חזרה לבית יעבוד כרגיל.
   - ב-`MSG_CLOSE_WINDOW` (`0xF022`), הפעל מחדש כיבוי תאורה (`FN_MMIDEFAULT_AllowTurnOffBackLight(1)`) ושחרר את כל הקצאות הזיכרון (`SCI_FREE`).

## תהליך עבודה 3: אימות לפני מסירת PAC ערוך

1. הרץ `python scripts/pac_tool.py info <out.pac>` ואשר `CRC1: OK`, `CRC2: OK` וגדלי מחיצות תקינים.
2. בעת הוספת קוד בר-הרצה, בדוק את הבינארי המקומפל ואת שרשרת ה-hooks באמולטור **Unicorn** (`UC_ARCH_ARM, UC_MODE_THUMB`) מול קובץ ה-`EXEC_USER_IMAGE.bin` שחולץ מתוך `<out.pac>`, וודא:
   - פריטי תפריט קיימים ומזהי passthrough ממשיכים לעבוד כרגיל.
   - הקצאות ה-heap מאוזנות (`allocs == frees`) בעת `MSG_CLOSE_WINDOW`.
   - Stubs באמולטור ממוקמים בכניסה האמיתית של הפונקציה (או יעד ה-veneer), ולא בכתובת שהמעבד עלול להגיע אליה במצב ARM/Thumb שגוי. בדוק כל API: `ldr pc,[pc,#-4]` (`04 F0 1F E5`) = ARM veneer ← יש לקרוא עם כתובת זוגית (בלי ביט Thumb).
3. הזכר למשתמש לצרוב עם `ResearchDownload` / `UpgradeDownload` ולשמור גיבוי של ה-`.pac` המקורי ושל ה-NV.

- **טבלת יצירת חלון (`MMK_CreateWin`):** השתמש תמיד ב-`MMI_WIN_TAB_ITEM_T` (`{ 0xF001, win_proc }, { 0xF002, win_id }, { 0xF030, 0 }`); מערך שטוח של `uint32_t[]` גורם לקריסה בהפעלה.
- **נראות בתפריט:** הוספת רשומות ל-`0x88140478` / `0x88140494` לבד עשויה שלא להספיק בקושחות עם מסנן תפריט דינמי; בדוק בקושחת היעד אם קיימת פונקציית עטיפה שמסננת או מוסיפה פריטים.
