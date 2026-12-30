**English** | [Português (Brasil)](docs/translations/pt-BR/README.md) | [Español](docs/translations/es/README.md) | [Català](docs/translations/ca/README.md) | [Français](docs/translations/fr/README.md) | [Italiano](docs/translations/it/README.md) | [简体中文](docs/translations/zh-CN/README.md) | [Русский](docs/translations/ru/README.md) | [Bahasa Indonesia](docs/translations/id/README.md) | [Polski](docs/translations/pl/README.md) | [日本語](docs/translations/ja/README.md) | [தமிழ்](docs/translations/ta/README.md) | [العربية](docs/translations/ar/README.md) | [Ελληνικά](docs/translations/el/README.md) | [Türkçe](docs/translations/tr/README.md) | [עברית](docs/translations/he/README.md) | [Deutsch](docs/translations/de/README.md) | [Română](docs/translations/ro/README.md)

# About

Tool for automatic executables porting to Linux and Windows.

[**Web converter**](https://boykopovar.github.io/AnyPS5/) - files stay on your device.

Includes a [relinker](core/relinker) that converts executable to the target system's native format and implementations of [system prx libraries](core/libs/prx) suitable for dynamic linking. No emulation or separate runtime process.

[**Discord**](https://discord.gg/x9naWVzC6A), [Usage](docs/user/USAGE.md), [Build instructions](docs/dev/BUILD.md), [Architecture](docs/dev/ARCHITECTURE.md), [Technical debt of the project](docs/dev/TechnicalDebt.md), [code style conventions](docs/dev/CONVENTIONS.md), [contributing](CONTRIBUTING.md)

[**Project's directions**](docs/dev/ProjectDirection.md): [GPU backend comparison](https://github.com/boykopovar/AnyPS5/discussions/32098), testing...

## Status

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Progress history](https://boykopovar.github.io/AnyPS5/history.html)

<sub>\* System libraries: percentage of the functions known to the project so far (declared in [core/libs/prx](core/libs/prx)), not of every PS5 system function. The total grows as more functions are declared.</sub>

Unsupported or unexpected states throw a C++ exception, usually `std::runtime_error`. An exception that nothing catches prints its `what()` to stderr and ends the process.

The [shader recompiler](core/shader/recompiler/Recompiler.cpp) successfully produces SPIR-V (validated via [Spirv-Tools](3rdparty/SPIRV-Tools) when built with `ANYPS5_ENABLE_SPIRV_TOOLS`).

The relinker-only build runs also on macOS, including Apple silicon.

## Compatibility

Per-game status and test reports live in the [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up) discussions (one thread per title) and on the website [anyps5.gg](https://anyps5.gg).

## Running tests

The [relinker tests](docs/dev/BUILD.md#relinker-only) do not require submodules or a GPU.
From the repository root, run:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

For the full test suite, see [Build and test](CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Inspect run reports and performance traces locally with Python 3.10 or newer. From the repository root,
try the included report without building AnyPS5 or running a game.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

The sample records an abort before the first frame. To inspect it visually, run
`python tools/diagnostics.py gui` and choose **Open file**. Only the GUI needs Tkinter and a display.
See the [diagnostics guide](docs/dev/TRACING.md#anyps5-diagnostics) for the walkthrough,
automation examples and capture instructions.

## Input mapping

SDL-mapped game controllers are supported, including analog sticks and triggers. Keyboard and mouse controls can be configured with an `anyps5-input.ini` file. See [input mapping](docs/user/INPUT_MAPPING.md) for the supported devices and configuration format.

## Disclaimer

This project is intended for interoperability, research, preservation, and compatibility purposes. It does not include, distribute, or require copyrighted software, firmware, cryptographic keys, or proprietary libraries. Users are responsible for ensuring that any binaries used with this project are obtained and used in accordance with applicable laws and their respective license terms.

AnyPS5 is an independent project and is not affiliated with, authorized or endorsed by Sony Interactive Entertainment. "PlayStation" and "PS5" are trademarks of Sony Interactive Entertainment Inc.

## License

This project is licensed under the GNU General Public License version 2 only.
