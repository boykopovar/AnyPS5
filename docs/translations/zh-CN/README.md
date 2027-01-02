[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | **简体中文** | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# 简介

将可执行文件自动移植到 Linux 和 Windows 的工具。

[**网页转换器**](https://boykopovar.github.io/AnyPS5/) - 文件保留在你的设备上。

包含一个 [relinker](../../../core/relinker)，可将可执行文件转换为目标系统的原生格式，以及适用于动态链接的[系统 prx 库](../../../core/libs/prx)实现。无需模拟，也没有独立的运行时进程。

[**Discord**](https://discord.gg/x9naWVzC6A)、[使用说明](../../user/USAGE.md)、[构建说明](../../dev/BUILD.md)、[架构](../../dev/ARCHITECTURE.md)、[项目技术债务](../../dev/TechnicalDebt.md)、[代码风格约定](../../dev/CONVENTIONS.md)、[贡献指南](../../../CONTRIBUTING.md)

[**项目发展方向**](../../dev/ProjectDirection.md) - [图形后端对比](https://github.com/boykopovar/AnyPS5/discussions/32098), 测试

## 状态

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[进度历史](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* 系统库：项目目前已知函数（在 [core/libs/prx](../../../core/libs/prx) 中声明）的百分比，而非 PS5 全部系统函数的百分比。随着声明的函数增多，总数会增长。</sub>

不支持或意外的状态会抛出 C++ 异常，通常是 `std::runtime_error`。没有被捕获的异常会把其 `what()` 输出到 stderr，然后进程终止。

[着色器重编译器](../../../core/shader/recompiler/Recompiler.cpp)可成功生成 SPIR-V（使用 `ANYPS5_ENABLE_SPIRV_TOOLS` 构建时通过 [Spirv-Tools](../../../3rdparty/SPIRV-Tools) 验证）。

仅 relinker 的构建可在 macOS 上运行，包括 Apple silicon。

## 兼容性

每个游戏的状态和测试报告都在 [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up) 讨论区，每个游戏一个帖子。 另见 [anyps5.gg](https://anyps5.gg).

## 运行测试

[relinker 测试](../../dev/BUILD.md#relinker-only)不需要子模块或 GPU。
在仓库根目录运行：

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

完整测试套件见 [Build and test](../../../CONTRIBUTING.md#build-and-test)。

## AnyPS5 Diagnostics

使用 Python 3.10 或更高版本在本地分析运行报告和性能跟踪数据。在仓库根目录执行以下命令即可查看示例报告，无需构建 AnyPS5 或启动游戏。

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

示例记录了程序在第一帧之前异常终止的情况。运行 `python tools/diagnostics.py gui` 并选择 **Open file** 即可在图形界面中查看。只有图形界面需要 Tkinter 和显示器。

[诊断指南、自动化示例和跟踪数据采集说明](../../dev/TRACING.md#anyps5-diagnostics)

## 输入映射

支持 SDL 映射的游戏手柄，包括摇杆和扳机。键盘和鼠标操作可通过 `anyps5-input.ini` 文件配置。支持的设备和配置格式请参阅[输入映射](../../user/INPUT_MAPPING.md)。

## 免责声明

本项目旨在用于互操作性、研究、保存和兼容性目的。本项目不包含、不分发也不需要任何受版权保护的软件、固件、加密密钥或专有库。用户有责任确保与本项目一起使用的任何二进制文件均按照适用法律及其各自的许可条款获取和使用。

AnyPS5 是一个独立项目，与 Sony Interactive Entertainment 没有关联，也未获得其授权或认可。“PlayStation”和“PS5”是 Sony Interactive Entertainment Inc. 的商标。

## 许可证

本项目仅依据 GNU General Public License 第 2 版授权。
