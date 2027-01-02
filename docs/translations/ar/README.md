[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | **العربية** | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# نبذة

أداة لنقل الملفات التنفيذية تلقائيًا إلى Linux وWindows.

[**محوّل الويب**](https://boykopovar.github.io/AnyPS5/) - تبقى الملفات على جهازك.

يتضمن [relinker](../../../core/relinker) يحوّل الملف التنفيذي إلى الصيغة الأصلية للنظام الهدف، وتطبيقات لمكتبات [system prx](../../../core/libs/prx) المناسبة للربط الديناميكي. لا محاكاة ولا عملية runtime منفصلة.

[**Discord**](https://discord.gg/x9naWVzC6A)، [الاستخدام](../../user/USAGE.md)، [تعليمات البناء](../../dev/BUILD.md)، [البنية](../../dev/ARCHITECTURE.md)، [الدين التقني للمشروع](../../dev/TechnicalDebt.md)، [اصطلاحات نمط الكود](../../dev/CONVENTIONS.md)، [المساهمة](../../../CONTRIBUTING.md)

[**توجهات المشروع**](../../dev/ProjectDirection.md) - [مقارنة محركات الرسوميات](https://github.com/boykopovar/AnyPS5/discussions/32098), الاختبارات

## الحالة

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[سجل التقدّم](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* مكتبات النظام: نسبة الدوال المعروفة للمشروع حتى الآن (المعلنة في [core/libs/prx](../../../core/libs/prx))، لا نسبة كل دوال نظام PS5. يزداد الإجمالي كلما أُعلن عن المزيد من الدوال.</sub>

الحالات غير المدعومة أو غير المتوقعة تُطلق استثناءً في C++، عادةً `std::runtime_error`. والاستثناء الذي لا يلتقطه أحد يطبع `what()` الخاص به إلى stderr وينهي العملية.

[مُعيد تجميع الشيدر](../../../core/shader/recompiler/Recompiler.cpp) ينتج SPIR-V بنجاح (يُتحقق منه عبر [Spirv-Tools](../../../3rdparty/SPIRV-Tools) عند البناء مع `ANYPS5_ENABLE_SPIRV_TOOLS`).

بناء relinker فقط يعمل على macOS، بما في ذلك Apple silicon.

## التوافق

حالة كل لعبة وتقارير الاختبار موجودة في نقاشات [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up)، موضوع واحد لكل عنوان. انظر أيضًا [anyps5.gg](https://anyps5.gg).

## تشغيل الاختبارات

لا تتطلب [اختبارات relinker](../../dev/BUILD.md#relinker-only) وحدات فرعية أو بطاقة رسوميات.
من جذر المستودع، نفّذ:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

لمجموعة الاختبارات الكاملة، راجع [البناء والاختبار](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

استخدم Python 3.10 أو أحدث لتحليل تقارير التشغيل وتتبّع الأداء محليًا. نفّذ الأمر التالي من المجلد الرئيسي للمستودع لعرض التقرير المرفق دون بناء AnyPS5 أو تشغيل لعبة.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

يوضّح المثال توقفًا غير طبيعي قبل الإطار الأول. لعرضه شغّل `python tools/diagnostics.py gui` ثم اختر **Open file**. تتطلب الواجهة الرسومية وحدها Tkinter وشاشة عرض.

[دليل التشخيص وأمثلة الأتمتة وتعليمات تسجيل الأداء](../../dev/TRACING.md#anyps5-diagnostics)

## تعيين الإدخال

تُدعم أذرع التحكم المعيّنة عبر SDL، بما في ذلك العصي التناظرية والزنادات. يمكن تهيئة التحكم بلوحة المفاتيح والفأرة عبر ملف `anyps5-input.ini`. راجع [تعيين الإدخال](../../user/INPUT_MAPPING.md) لمعرفة الأجهزة المدعومة وصيغة التهيئة.

## إخلاء المسؤولية

هذا المشروع مخصص لأغراض التشغيل البيني والبحث والحفظ والتوافق. لا يتضمن برمجيات أو firmware أو مفاتيح تشفير أو مكتبات احتكارية محمية بحقوق النشر، ولا يوزّعها أو يتطلبها. المستخدمون مسؤولون عن ضمان أن أي ملفات ثنائية تُستخدم مع هذا المشروع قد حُصل عليها واستُخدمت وفقًا للقوانين السارية وشروط تراخيصها.

AnyPS5 مشروع مستقل، وغير تابع لـ Sony Interactive Entertainment ولا مصرّح به أو معتمد منها. "PlayStation" و"PS5" علامتان تجاريتان لشركة Sony Interactive Entertainment Inc.

## الترخيص

هذا المشروع مرخّص بموجب GNU General Public License الإصدار 2 فقط.
