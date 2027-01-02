[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | **Italiano** | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# Informazioni

Strumento per il porting automatico di eseguibili su Linux e Windows.

[**Convertitore web**](https://boykopovar.github.io/AnyPS5/) - i file rimangono sul tuo dispositivo.

Include un [relinker](../../../core/relinker) che converte l'eseguibile nel formato nativo del sistema di destinazione e implementazioni delle [librerie prx di sistema](../../../core/libs/prx) adatte al linking dinamico. Nessuna emulazione o processo di runtime separato.

[**Discord**](https://discord.gg/x9naWVzC6A), [Utilizzo](../../user/USAGE.md), [Istruzioni di compilazione](../../dev/BUILD.md), [Architettura](../../dev/ARCHITECTURE.md), [Debito tecnico del progetto](../../dev/TechnicalDebt.md), [convenzioni sullo stile del codice](../../dev/CONVENTIONS.md), [come contribuire](../../../CONTRIBUTING.md)

[**Direzioni di sviluppo**](../../dev/ProjectDirection.md) - [Confronto tra motori grafici](https://github.com/boykopovar/AnyPS5/discussions/32098), test

## Stato

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Cronologia dei progressi](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Librerie di sistema: percentuale delle funzioni note al progetto fino ad ora (dichiarate in [core/libs/prx](../../../core/libs/prx)), non di tutte le funzioni di sistema di PS5. Il totale cresce man mano che vengono dichiarate più funzioni.</sub>

Gli stati non supportati o imprevisti lanciano un'eccezione C++, di solito `std::runtime_error`. Un'eccezione che nessuno cattura stampa il suo `what()` su stderr e termina il processo.

Il [recompilatore di shader](../../../core/shader/recompiler/Recompiler.cpp) genera con successo codice SPIR-V (validato tramite [Spirv-Tools](../../../3rdparty/SPIRV-Tools) se compilato con `ANYPS5_ENABLE_SPIRV_TOOLS`).

La compilazione del solo relinker funziona su macOS, inclusi i chip Apple Silicon.

## Compatibilità

Lo stato di ciascun gioco e i report dei test si trovano nelle discussioni di [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), un thread per ciascun titolo. Vedi anche [anyps5.gg](https://anyps5.gg).

## Eseguire i test

I [test del relinker](../../dev/BUILD.md#relinker-only) non richiedono sottomoduli né GPU.
Dalla radice del repository, esegui:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Per la suite di test completa, vedi [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Analizza in locale i rapporti di esecuzione e le tracce delle prestazioni con Python 3.10 o successivo. Esegui il comando dalla radice del repository per esaminare l’esempio senza compilare AnyPS5 o avviare un gioco.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

L’esempio mostra un arresto anomalo prima del primo fotogramma. Per visualizzarlo, esegui `python tools/diagnostics.py gui` e seleziona **Open file**. Solo l’interfaccia grafica richiede Tkinter e uno schermo.

[Guida alla diagnostica, esempi di automazione e acquisizione delle tracce](../../dev/TRACING.md#anyps5-diagnostics)

## Mappatura dei comandi

I controller con mappatura SDL sono supportati, comprese levette analogiche e grilletti. I controlli con tastiera e mouse possono essere configurati tramite un file `anyps5-input.ini`. Consulta la [mappatura dei comandi](../../user/INPUT_MAPPING.md) per i dispositivi supportati e il formato di configurazione.

## Clausola di esclusione della responsabilità

Questo progetto è destinato a scopi di interoperabilità, ricerca, conservazione e compatibilità. Non include, distribuisce né richiede software protetto da copyright, firmware, chiavi crittografiche o librerie proprietarie. Gli utenti sono responsabili di garantire che tutti i file binari utilizzati con questo progetto siano ottenuti e utilizzati in conformità con le leggi applicabili e i rispettivi termini di licenza.

AnyPS5 è un progetto indipendente e non è affiliato, autorizzato o approvato da Sony Interactive Entertainment. "PlayStation" e "PS5" sono marchi registrati di Sony Interactive Entertainment Inc.

## Licenza

Questo progetto è concesso in licenza esclusivamente sotto la GNU General Public License versione 2.
