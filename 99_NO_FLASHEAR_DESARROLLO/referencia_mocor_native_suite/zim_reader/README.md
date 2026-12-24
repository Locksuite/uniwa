# קורא ZIM (Kiwix אופליין) ל־Mocor RTOS

בתפריט הראשי פותחים **כלים ← חבדפדיה** (או מפעיל ה־ZIM). מעתיקים קובץ `.zim` (כגון קובץ חב״דפדיה) לתיקייה `ZIM` בשורש כרטיס הזיכרון, בוחרים את הקובץ ולוחצים 2 לפתיחת העמוד הראשי.

לבנייה מהמקור משתמשים ב־Arm GNU Toolchain (`arm-none-eabi-gcc`) ומקשרים עם `linker.ld`.

מפענח Zstd משתמש בחלון מוצהר של עד 8 MiB ובמאגר פלט של 2 MiB לכל מקבץ. גרסאות ארכיון אחרות עשויות לחרוג מהמגבלה.

Zstandard 1.5.7 is included under the BSD license in third_party/ZSTD_LICENSE.
