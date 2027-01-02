[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | **Català** | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# Sobre

Eina per portar executables automàticament a Linux i Windows.

[**Convertidor web**](https://boykopovar.github.io/AnyPS5/) - els fitxers es queden al teu dispositiu.

Inclou un [relinker](../../../core/relinker) que converteix l'executable al format natiu del sistema de destinació i implementacions de les [biblioteques prx del sistema](../../../core/libs/prx) aptes per a l'enllaçament dinàmic. Sense emulació ni un procés a part en temps d'execució.

[**Discord**](https://discord.gg/x9naWVzC6A), [Ús](../../user/USAGE.md), [Instruccions de compilació](../../dev/BUILD.md), [Arquitectura](../../dev/ARCHITECTURE.md), [Deute tècnic del projecte](../../dev/TechnicalDebt.md), [convencions d'estil de codi](../../dev/CONVENTIONS.md), [com contribuir](../../../CONTRIBUTING.md)

[**Línies de desenvolupament**](../../dev/ProjectDirection.md) - [Comparació de motors gràfics](https://github.com/boykopovar/AnyPS5/discussions/32098), proves

## Estat

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Historial de progrés](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Biblioteques del sistema: percentatge de les funcions que el projecte coneix fins ara (declarades a [core/libs/prx](../../../core/libs/prx)), no de totes les funcions del sistema de la PS5. El total creix a mesura que es declaren més funcions.</sub>

Les situacions no suportades o inesperades llancen una excepció de C++, normalment `std::runtime_error`. Una excepció que no es captura imprimeix el seu `what()` a stderr i acaba el procés.

El [recompilador de shaders](../../../core/shader/recompiler/Recompiler.cpp) genera SPIR-V correctament (validat amb [Spirv-Tools](../../../3rdparty/SPIRV-Tools) quan es compila amb `ANYPS5_ENABLE_SPIRV_TOOLS`).

La compilació que només inclou el relinker funciona a macOS, inclòs Apple silicon.

## Compatibilitat

L'estat de cada joc i els informes de proves són a les discussions de [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), un fil per títol. Vegeu també [anyps5.gg](https://anyps5.gg).

## Execució de proves

Les [proves del relinker](../../dev/BUILD.md#relinker-only) no requereixen submòduls ni GPU.
Des de l'arrel del repositori, executeu:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Per al conjunt complet de proves, consulteu [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Analitzeu els informes d’execució i les traces de rendiment en local amb Python 3.10 o posterior. Des de l’arrel del repositori, consulteu l’exemple sense compilar l’AnyPS5 ni iniciar cap joc.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

L’exemple mostra una interrupció abans del primer fotograma. Per veure’l, executeu `python tools/diagnostics.py gui` i seleccioneu **Open file**. Només la interfície gràfica necessita Tkinter i una pantalla.

[Guia de diagnòstic, exemples d’automatització i captura de traces](../../dev/TRACING.md#anyps5-diagnostics)

## Assignació de controls

S'admeten els comandaments assignats per SDL, inclosos els sticks analògics i els gatells. Els controls de teclat i ratolí es poden configurar amb un fitxer `anyps5-input.ini`. Consulta [assignació de controls](../../user/INPUT_MAPPING.md) per veure els dispositius admesos i el format de configuració.

## Avís legal

Aquest projecte té com a finalitat la interoperabilitat, la recerca, la preservació i la compatibilitat. No inclou, no distribueix ni requereix programari protegit per drets d'autor, firmware, claus criptogràfiques ni biblioteques propietàries. Els usuaris són responsables d'assegurar-se que qualsevol binari que facin servir amb aquest projecte s'obté i s'utilitza d'acord amb les lleis aplicables i els termes de llicència corresponents.

AnyPS5 és un projecte independent i no està afiliat, autoritzat ni avalat per Sony Interactive Entertainment. "PlayStation" i "PS5" són marques comercials de Sony Interactive Entertainment Inc.

## Llicència

Aquest projecte té llicència GNU General Public License versió 2 únicament.
