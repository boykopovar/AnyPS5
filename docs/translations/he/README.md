[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | **עברית** | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# אודות

כלי להמרה אוטומטית של קובצי הרצה ל-Linux ול-Windows.

[**ממיר הרשת**](https://boykopovar.github.io/AnyPS5/) - הקבצים נשארים במכשיר שלך.

כולל [relinker](../../../core/relinker) שממיר את קובץ ההרצה לפורמט המקורי של מערכת היעד, ומימושים של [ספריות ה-prx של המערכת](../../../core/libs/prx) המתאימים לקישור דינמי. אין אמולציה ואין תהליך runtime נפרד.

[**Discord**](https://discord.gg/x9naWVzC6A), [שימוש](../../user/USAGE.md), [הוראות בנייה](../../dev/BUILD.md), [ארכיטקטורה](../../dev/ARCHITECTURE.md), [החוב הטכני של הפרויקט](../../dev/TechnicalDebt.md), [מוסכמות סגנון הקוד](../../dev/CONVENTIONS.md), [תרומה לפרויקט](../../../CONTRIBUTING.md)

[**כיווני פיתוח**](../../dev/ProjectDirection.md) - [השוואת מנועים גרפיים](https://github.com/boykopovar/AnyPS5/discussions/32098), בדיקות

## מצב

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[היסטוריית ההתקדמות](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* ספריות מערכת: אחוז הפונקציות המוכרות לפרויקט עד כה (המוצהרות ב-[core/libs/prx](../../../core/libs/prx)), ולא מכלל פונקציות המערכת של PS5. הסך הכולל גדל ככל שמוצהרות פונקציות נוספות.</sub>

מצבים שאינם נתמכים או שאינם צפויים זורקים חריגת C++, בדרך כלל `std::runtime_error`. חריגה שאיש אינו תופס מדפיסה את ה-`what()` שלה ל-stderr ומסיימת את התהליך.

[מהדר ה-shaders מחדש](../../../core/shader/recompiler/Recompiler.cpp) מפיק SPIR-V בהצלחה (מאומת באמצעות [Spirv-Tools](../../../3rdparty/SPIRV-Tools) בבנייה עם `ANYPS5_ENABLE_SPIRV_TOOLS`).

בניית ה-relinker בלבד רצה על macOS, כולל Apple silicon.

## תאימות

מצב כל משחק ודוחות הבדיקה נמצאים בדיונים של [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), שרשור אחד לכל כותר. ראו גם [anyps5.gg](https://anyps5.gg).

## הרצת בדיקות

[בדיקות ה-relinker](../../dev/BUILD.md#relinker-only) אינן דורשות תתי-מודולים או GPU.
משורש המאגר, הריצו:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

לסוויטת הבדיקות המלאה, ראו [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

אפשר לנתח דוחות הרצה ונתוני ביצועים מקומית באמצעות Python 3.10 ומעלה. הריצו את הפקודה מתיקיית השורש של המאגר כדי לבדוק את הדוח המצורף בלי לבנות את AnyPS5 או להפעיל משחק.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

בדוגמה התהליך הופסק באופן חריג לפני הפריים הראשון. לתצוגה גרפית הריצו `python tools/diagnostics.py gui` ובחרו **Open file**. רק הממשק הגרפי דורש Tkinter ומסך.

[מדריך אבחון, דוגמאות לאוטומציה והוראות להקלטת נתוני ביצועים](../../dev/TRACING.md#anyps5-diagnostics)

## מיפוי קלט

בקרי משחק הממופים דרך SDL נתמכים, כולל ג'ויסטיקים אנלוגיים והדקים. אפשר להגדיר שליטה במקלדת ובעכבר באמצעות קובץ `anyps5-input.ini`. ראו [מיפוי קלט](../../user/INPUT_MAPPING.md) לרשימת ההתקנים הנתמכים ולפורמט ההגדרות.

## הבהרה

פרויקט זה מיועד למטרות של יכולת פעולה הדדית, מחקר, שימור ותאימות. הוא אינו כולל, מפיץ או דורש תוכנה, קושחה, מפתחות הצפנה או ספריות קנייניות המוגנים בזכויות יוצרים. המשתמשים אחראים לוודא שכל קובץ בינארי שבו הם משתמשים עם הפרויקט הושג ונעשה בו שימוש בהתאם לחוקים החלים ולתנאי הרישיון שלו.

AnyPS5 הוא פרויקט עצמאי ואינו קשור ל-Sony Interactive Entertainment, ואינו מורשה או נתמך על ידה. "PlayStation" ו-"PS5" הם סימנים מסחריים של Sony Interactive Entertainment Inc.

## רישיון

פרויקט זה מורשה תחת GNU General Public License גרסה 2 בלבד.
