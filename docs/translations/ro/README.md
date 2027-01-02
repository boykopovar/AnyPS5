[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | **Română**

# Despre

Instrument pentru portarea automată a executabilelor în Linux și Windows.

[**Convertor web**](https://boykopovar.github.io/AnyPS5/) - fișierele rămân pe dispozitivul dvs.

Include un [relinker](../../../core/relinker) care convertește executabilul în formatul nativ al sistemului țintă și implementări ale [bibliotecilor PRX de sistem](../../../core/libs/prx) adecvate pentru legarea dinamică. Fără emulare și fără un proces separat de rulare.

[**Discord**](https://discord.gg/x9naWVzC6A), [Utilizare](../../user/USAGE.md), [Instrucțiuni de compilare](../../dev/BUILD.md), [Arhitectură](../../dev/ARCHITECTURE.md), [Datoria tehnică a proiectului](../../dev/TechnicalDebt.md), [convenții de stil pentru cod](../../dev/CONVENTIONS.md), [cum să contribuiți](../../../CONTRIBUTING.md)

[**Direcții de dezvoltare**](../../dev/ProjectDirection.md) - [Compararea motoarelor grafice](https://github.com/boykopovar/AnyPS5/discussions/32098), testare

## Stare

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Istoricul progresului](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Biblioteci de sistem: procentajul funcțiilor cunoscute proiectului până în prezent (declarate în [core/libs/prx](../../../core/libs/prx)), nu al tuturor funcțiilor de sistem PS5. Totalul crește pe măsură ce sunt declarate mai multe funcții.</sub>

Stările neacceptate sau neașteptate generează o excepție C++, în mod obișnuit `std::runtime_error`. O excepție pe care nimeni nu o tratează afișează `what()` pe stderr și încheie procesul.

[Recompilatorul de shadere](../../../core/shader/recompiler/Recompiler.cpp) generează cu succes SPIR-V (validat prin [Spirv-Tools](../../../3rdparty/SPIRV-Tools) atunci când este compilat cu `ANYPS5_ENABLE_SPIRV_TOOLS`).

Versiunea care conține exclusiv relinker-ul rulează pe macOS, inclusiv pe Apple silicon.

## Compatibilitate

Starea fiecărui joc și rapoartele de testare sunt disponibile în discuțiile [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), câte un fir pentru fiecare titlu. Vezi și [anyps5.gg](https://anyps5.gg).

## Rularea testelor

[Testele relinker-ului](../../dev/BUILD.md#relinker-only) nu necesită submodule sau GPU.
Din rădăcina depozitului, rulează:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Pentru suita completă de teste, consultă [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Analizați local rapoartele de execuție și urmele de performanță cu Python 3.10 sau o versiune mai recentă. Din rădăcina depozitului, examinați exemplul fără a compila AnyPS5 sau a porni un joc.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

Exemplul arată o oprire anormală înainte de primul cadru. Pentru vizualizare, rulați `python tools/diagnostics.py gui` și alegeți **Open file**. Doar interfața grafică necesită Tkinter și un ecran.

[Ghid de diagnosticare, exemple de automatizare și înregistrarea urmelor](../../dev/TRACING.md#anyps5-diagnostics)

## Maparea comenzilor

Controlerele compatibile cu SDL sunt acceptate, inclusiv stick-urile analogice și triggerele. Controalele de tastatură și mouse pot fi configurate printr-un fișier `anyps5-input.ini`. Consultați [maparea comenzilor](../../user/INPUT_MAPPING.md) pentru dispozitivele acceptate și formatul de configurare.

## Renunțare la răspundere

Acest proiect este destinat interoperabilității, cercetării, conservării și compatibilității. Nu include, nu distribuie și nu necesită software protejat prin drepturi de autor, firmware, chei criptografice sau biblioteci proprietare. Utilizatorii sunt responsabili să se asigure că toate fișierele binare utilizate cu acest proiect sunt obținute și utilizate în conformitate cu legile aplicabile și cu termenii de licență respectivi.

AnyPS5 este un proiect independent și nu este afiliat, autorizat sau aprobat de Sony Interactive Entertainment. „PlayStation” și „PS5” sunt mărcile înregistrate ale Sony Interactive Entertainment Inc.

## Licență

Acest proiect este licențiat exclusiv sub versiunea 2 a GNU General Public License.
