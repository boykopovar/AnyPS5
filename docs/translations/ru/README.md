[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | **Русский** | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# О проекте

Инструмент для автоматического портирования исполняемых файлов на Linux и Windows.

[**Веб-конвертер**](https://boykopovar.github.io/AnyPS5/) - файлы остаются на вашем устройстве.

Включает [relinker](../../../core/relinker), который преобразует исполняемый файл в нативный формат целевой системы, и реализации [системных prx-библиотек](../../../core/libs/prx), подходящие для динамической линковки. Без эмуляции и отдельного процесса среды выполнения.

[**Discord**](https://discord.gg/x9naWVzC6A), [Использование](../../user/USAGE.md), [Инструкции по сборке](../../dev/BUILD.md), [Архитектура](../../dev/ARCHITECTURE.md), [Технический долг проекта](../../dev/TechnicalDebt.md), [соглашения о стиле кода](../../dev/CONVENTIONS.md), [участие в разработке](../../../CONTRIBUTING.md)

[**Направления развития**](../../dev/ProjectDirection.md) - [Сравнение графических движков](https://github.com/boykopovar/AnyPS5/discussions/32098), тестирование

## Статус

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[История прогресса](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Системные библиотеки: процент функций, известных проекту на данный момент (объявленных в [core/libs/prx](../../../core/libs/prx)), а не всех системных функций PS5. Общее число растёт по мере объявления новых функций.</sub>

Неподдерживаемые или неожиданные состояния выбрасывают исключение C++, обычно `std::runtime_error`. Исключение, которое никто не перехватил, выводит свой `what()` в stderr и завершает процесс.

[Рекомпилятор шейдеров](../../../core/shader/recompiler/Recompiler.cpp) успешно генерирует SPIR-V (проверяется через [Spirv-Tools](../../../3rdparty/SPIRV-Tools) при сборке с `ANYPS5_ENABLE_SPIRV_TOOLS`).

Сборка только relinker работает на macOS, включая Apple silicon.

## Совместимость

Статус каждой игры и отчёты о тестировании находятся в обсуждениях [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), по одной теме на игру. См. также [anyps5.gg](https://anyps5.gg).

## Запуск тестов

[Тесты релинкера](../../dev/BUILD.md#relinker-only) не требуют субмодулей или GPU.
Из корня репозитория выполните:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Полный набор тестов описан в разделе [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Для локального анализа отчётов о запуске и трассировок производительности нужен Python 3.10 или новее. Выполните команду в корне репозитория. Собирать AnyPS5 и запускать игру не нужно.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

В примере процесс аварийно завершился до первого кадра. Для просмотра запустите `python tools/diagnostics.py gui` и выберите **Open file**. Только графическому интерфейсу нужны Tkinter и дисплей.

[Запись трассировок, разбор примера и автоматизация](../../dev/TRACING.md#anyps5-diagnostics)

## Назначение управления

Поддерживаются игровые контроллеры с раскладкой SDL, включая аналоговые стики и триггеры. Управление с клавиатуры и мыши настраивается файлом `anyps5-input.ini`. Поддерживаемые устройства и формат конфигурации описаны в разделе [назначение управления](INPUT_MAPPING.md).

## Отказ от ответственности

Проект предназначен для целей совместимости, взаимодействия, исследований и сохранения. Он не содержит, не распространяет и не требует программного обеспечения, защищённого авторским правом, прошивок, криптографических ключей или проприетарных библиотек. Пользователи несут ответственность за то, чтобы любые бинарные файлы, используемые с этим проектом, были получены и использовались в соответствии с применимым законодательством и условиями соответствующих лицензий.

AnyPS5 — независимый проект, не связанный с Sony Interactive Entertainment, не уполномоченный и не одобренный ею. «PlayStation» и «PS5» являются товарными знаками Sony Interactive Entertainment Inc.

## Лицензия

Проект распространяется по лицензии GNU General Public License только версии 2.
