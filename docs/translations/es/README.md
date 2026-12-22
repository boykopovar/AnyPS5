[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | **Español** | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# Acerca de

Herramienta para portar ejecutables automáticamente a Linux y Windows.

La compilación que solo incluye el relinker funciona en macOS, incluido Apple silicon.

[**Conversor web**](https://boykopovar.github.io/AnyPS5/) - los archivos permanecen en tu dispositivo.

Incluye un [relinker](../../../core/relinker) que convierte el ejecutable al formato nativo del sistema de destino e implementaciones de las [bibliotecas prx del sistema](../../../core/libs/prx) aptas para el enlazado dinámico. Sin emulación ni un proceso aparte en tiempo de ejecución.

[**Discord**](https://discord.gg/x9naWVzC6A), [Uso](../../user/USAGE.md), [Instrucciones de compilación](../../dev/BUILD.md), [Arquitectura](../../dev/ARCHITECTURE.md), [Deuda técnica del proyecto](../../dev/TechnicalDebt.md), [convenciones de estilo de código](../../dev/CONVENTIONS.md), [cómo contribuir](../../../CONTRIBUTING.md)

## Estado

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Historial de progreso](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Bibliotecas del sistema: porcentaje de las funciones conocidas por el proyecto hasta ahora (declaradas en [core/libs/prx](../../../core/libs/prx)), no de todas las funciones del sistema de PS5. El total crece a medida que se declaran más funciones.</sub>

Las situaciones no soportadas o inesperadas lanzan una excepción de C++, normalmente `std::runtime_error`. Una excepción que no se captura imprime su `what()` en stderr y termina el proceso.

El [recompilador de shaders](../../../core/shader/recompiler/Recompiler.cpp) produce SPIR-V correctamente (validado mediante [Spirv-Tools](../../../3rdparty/SPIRV-Tools) cuando se compila con `ANYPS5_ENABLE_SPIRV_TOOLS`).

## Compatibilidad

El estado de cada juego y los informes de prueba están en las discusiones de [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), un hilo por título.

## Asignación de controles

Se admiten mandos mapeados por SDL, incluidos los sticks analógicos y los gatillos. Los controles de teclado y ratón se pueden configurar con un archivo `anyps5-input.ini`. Consulta [asignación de controles](../../user/INPUT_MAPPING.md) para ver los dispositivos admitidos y el formato de configuración.

## Aviso legal

Este proyecto está destinado a fines de interoperabilidad, investigación, preservación y compatibilidad. No incluye, distribuye ni requiere software protegido por derechos de autor, firmware, claves criptográficas ni bibliotecas propietarias. Los usuarios son responsables de garantizar que cualquier binario utilizado con este proyecto se obtenga y utilice de acuerdo con las leyes aplicables y sus respectivos términos de licencia.

AnyPS5 es un proyecto independiente y no está afiliado, autorizado ni respaldado por Sony Interactive Entertainment. "PlayStation" y "PS5" son marcas comerciales de Sony Interactive Entertainment Inc.

## Licencia

Este proyecto se distribuye bajo la licencia GNU General Public License, solo en su versión 2.
