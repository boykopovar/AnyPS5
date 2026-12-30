[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | **Deutsch** | [Română](../ro/README.md)

# Über das Projekt

Werkzeug zur automatischen Portierung ausführbarer Dateien auf Linux und Windows.

[**Web-Konverter**](https://boykopovar.github.io/AnyPS5/) - die Dateien bleiben auf deinem Gerät.

Enthält einen [Relinker](../../../core/relinker), der die ausführbare Datei in das native Format des Zielsystems umwandelt, sowie Implementierungen der [System-prx-Bibliotheken](../../../core/libs/prx), die sich für dynamisches Linken eignen. Keine Emulation und kein separater Laufzeitprozess.

[**Discord**](https://discord.gg/x9naWVzC6A), [Verwendung](USAGE.md), [Build-Anleitung](../../dev/BUILD.md), [Architektur](../../dev/ARCHITECTURE.md), [Technische Schulden des Projekts](../../dev/TechnicalDebt.md), [Code-Stil-Konventionen](../../dev/CONVENTIONS.md), [Mitwirken](../../../CONTRIBUTING.md)

[**Entwicklungsschwerpunkte**](../../dev/ProjectDirection.md) - [Vergleich der Grafik-Backends](https://github.com/boykopovar/AnyPS5/discussions/32098), Tests

## Stand

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Fortschrittsverlauf](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Systembibliotheken: Anteil der Funktionen, die dem Projekt bisher bekannt sind (deklariert in [core/libs/prx](../../../core/libs/prx)), nicht aller PS5-Systemfunktionen. Die Gesamtzahl wächst, je mehr Funktionen deklariert werden.</sub>

Nicht unterstützte oder unerwartete Zustände lösen eine C++-Ausnahme aus, meist `std::runtime_error`. Eine Ausnahme, die nicht abgefangen wird, gibt ihr `what()` auf stderr aus und beendet den Prozess.

Der [Shader-Recompiler](../../../core/shader/recompiler/Recompiler.cpp) erzeugt erfolgreich SPIR-V (validiert mit [Spirv-Tools](../../../3rdparty/SPIRV-Tools), wenn mit `ANYPS5_ENABLE_SPIRV_TOOLS` gebaut wird).

Der Build, der nur den Relinker enthält, läuft auch unter macOS, einschließlich Apple Silicon.

## Kompatibilität

Status und Testberichte einzelner Spiele finden sich in den Diskussionen unter [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), ein Thread pro Titel. Siehe auch [anyps5.gg](https://anyps5.gg).

## Tests ausführen

Die [Relinker-Tests](../../dev/BUILD.md#relinker-only) brauchen weder Submodule noch eine GPU.
Führe im Stammverzeichnis des Repositorys aus:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Zur vollständigen Testsuite siehe [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Mit Python ab 3.10 lassen sich Laufberichte und Leistungsdaten lokal auswerten. Führe diesen Befehl im Stammverzeichnis des Repositorys aus. Dafür musst du weder AnyPS5 bauen noch ein Spiel starten.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

Das Beispiel zeigt einen Abbruch vor dem ersten Bild. Starte `python tools/diagnostics.py gui` und wähle **Open file**. Nur die grafische Oberfläche benötigt Tkinter und einen Bildschirm.

[Anleitung, Automatisierungsbeispiele und Aufzeichnung](../../dev/TRACING.md#anyps5-diagnostics)

## Eingabezuordnung

Von SDL zugeordnete Gamecontroller werden unterstützt, einschließlich Analogsticks und Trigger. Tastatur- und Maussteuerung lassen sich über eine Datei `anyps5-input.ini` konfigurieren. Die unterstützten Geräte und das Konfigurationsformat sind unter [Eingabezuordnung](INPUT_MAPPING.md) beschrieben.

## Haftungsausschluss

Dieses Projekt dient der Interoperabilität, Forschung, Archivierung und Kompatibilität. Es enthält, verbreitet oder benötigt keine urheberrechtlich geschützte Software, Firmware, kryptografischen Schlüssel oder proprietären Bibliotheken. Die Nutzer sind dafür verantwortlich, dass alle Binärdateien, die sie mit diesem Projekt verwenden, im Einklang mit geltendem Recht und den jeweiligen Lizenzbedingungen beschafft und genutzt werden.

AnyPS5 ist ein unabhängiges Projekt und steht in keiner Verbindung zu Sony Interactive Entertainment, das es weder autorisiert noch unterstützt. „PlayStation“ und „PS5“ sind Marken der Sony Interactive Entertainment Inc.

## Lizenz

Dieses Projekt steht ausschließlich unter der GNU General Public License Version 2.
