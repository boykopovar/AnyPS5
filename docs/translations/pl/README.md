[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | **Polski** | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# O projekcie

Narzędzie do automatycznego portowania plików wykonywalnych na systemy Linux i Windows.

[**Konwerter w przeglądarce**](https://boykopovar.github.io/AnyPS5/) - pliki pozostają na Twoim urządzeniu.

Zawiera [relinker](../../../core/relinker), który konwertuje plik wykonywalny do natywnego formatu systemu docelowego, oraz implementacje [systemowych bibliotek prx](../../../core/libs/prx) przystosowane do dynamicznego linkowania. Bez emulacji i bez osobnego procesu środowiska uruchomieniowego.

[**Discord**](https://discord.gg/x9naWVzC6A), [Użycie](../../user/USAGE.md), [Instrukcja kompilacji](../../dev/BUILD.md), [Architektura](../../dev/ARCHITECTURE.md), [Dług techniczny projektu](../../dev/TechnicalDebt.md), [konwencje stylu kodu](../../dev/CONVENTIONS.md), [współtworzenie projektu](../../../CONTRIBUTING.md)

[**Kierunki rozwoju**](../../dev/ProjectDirection.md) - [Porównanie silników graficznych](https://github.com/boykopovar/AnyPS5/discussions/32098), testy

## Stan prac

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Historia postępów](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Biblioteki systemowe: odsetek funkcji znanych dotąd projektowi (zadeklarowanych w [core/libs/prx](../../../core/libs/prx)), a nie wszystkich funkcji systemowych PS5. Łączna liczba rośnie w miarę deklarowania kolejnych funkcji.</sub>

W nieobsługiwanych lub nieoczekiwanych stanach rzucany jest wyjątek C++, zwykle `std::runtime_error`. Nieprzechwycony wyjątek wypisuje komunikat z `what()` na stderr i kończy proces.

[Rekompilator shaderów](../../../core/shader/recompiler/Recompiler.cpp) z powodzeniem generuje kod SPIR-V (weryfikowany za pomocą [Spirv-Tools](../../../3rdparty/SPIRV-Tools) przy kompilacji z `ANYPS5_ENABLE_SPIRV_TOOLS`).

Wersja z samym relinkerem działa na macOS, także na procesorach Apple silicon.

## Kompatybilność

Stan poszczególnych gier i raporty z testów znajdują się w dyskusjach [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), po jednym wątku na tytuł. Zobacz też [anyps5.gg](https://anyps5.gg).

## Uruchamianie testów

[Testy relinkera](../../dev/BUILD.md#relinker-only) nie wymagają submodułów ani GPU.
Z katalogu głównego repozytorium uruchom:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Pełny zestaw testów opisano w sekcji [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Do lokalnej analizy raportów z uruchomień i śladów wydajności użyj Pythona 3.10 lub nowszego. Uruchom polecenie w głównym katalogu repozytorium. Przykład nie wymaga kompilowania AnyPS5 ani uruchamiania gry.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

Przykład pokazuje przerwanie działania przed pierwszą klatką. Aby go wyświetlić, uruchom `python tools/diagnostics.py gui` i wybierz **Open file**. Tylko interfejs graficzny wymaga Tkinter i ekranu.

[Instrukcja diagnostyki, przykłady automatyzacji i rejestrowanie śladów](../../dev/TRACING.md#anyps5-diagnostics)

## Mapowanie sterowania

Obsługiwane są kontrolery do gier zmapowane przez SDL, łącznie z gałkami analogowymi i spustami. Sterowanie klawiaturą i myszą można skonfigurować w pliku `anyps5-input.ini`. Listę obsługiwanych urządzeń i format konfiguracji znajdziesz w dokumencie [mapowanie sterowania](../../user/INPUT_MAPPING.md).

## Zastrzeżenia

Ten projekt jest przeznaczony do celów interoperacyjności, badań, archiwizacji i kompatybilności. Nie zawiera, nie rozpowszechnia ani nie wymaga oprogramowania chronionego prawem autorskim, firmware'u, kluczy kryptograficznych ani bibliotek własnościowych. Użytkownicy odpowiadają za to, by każdy plik binarny, którego używają z tym projektem, został pozyskany i był wykorzystywany zgodnie z obowiązującym prawem oraz warunkami jego licencji.

AnyPS5 jest niezależnym projektem. Nie jest powiązany z firmą Sony Interactive Entertainment ani przez nią autoryzowany czy popierany. „PlayStation” i „PS5” są znakami towarowymi Sony Interactive Entertainment Inc.

## Licencja

Ten projekt jest udostępniany na licencji GNU General Public License wyłącznie w wersji 2.
