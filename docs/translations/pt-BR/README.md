[English](../../../README.md) | **Português (Brasil)** | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# Sobre

Ferramenta para portar executáveis automaticamente para Linux e Windows.

[**Conversor web**](https://boykopovar.github.io/AnyPS5/) - os arquivos ficam no seu dispositivo.

Inclui um [relinker](../../../core/relinker) que converte o executável para o formato nativo do sistema de destino e implementações das [bibliotecas prx do sistema](../../../core/libs/prx) adequadas para linkagem dinâmica. Sem emulação nem processo de runtime separado.

[**Discord**](https://discord.gg/x9naWVzC6A), [Uso](../../user/USAGE.md), [Instruções de build](../../dev/BUILD.md), [Arquitetura](../../dev/ARCHITECTURE.md), [Dívida técnica do projeto](../../dev/TechnicalDebt.md), [convenções de estilo de código](../../dev/CONVENTIONS.md), [como contribuir](../../../CONTRIBUTING.md)

[**Rumos do projeto**](../../dev/ProjectDirection.md) - [Comparação de motores gráficos](https://github.com/boykopovar/AnyPS5/discussions/32098), testes

## Status

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Histórico de progresso](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Bibliotecas do sistema: porcentagem das funções conhecidas pelo projeto até agora (declaradas em [core/libs/prx](../../../core/libs/prx)), não de todas as funções de sistema do PS5. O total cresce à medida que mais funções são declaradas.</sub>

Estados não suportados ou inesperados lançam uma exceção C++, normalmente `std::runtime_error`. Uma exceção que nada captura imprime seu `what()` no stderr e encerra o processo.

O [recompilador de shaders](../../../core/shader/recompiler/Recompiler.cpp) produz SPIR-V com sucesso (validado via [Spirv-Tools](../../../3rdparty/SPIRV-Tools) quando compilado com `ANYPS5_ENABLE_SPIRV_TOOLS`).

O build somente do relinker roda no macOS, incluindo Apple silicon.

## Compatibilidade

O status de cada jogo e os relatórios de teste ficam nas discussões de [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), uma thread por título. Veja também [anyps5.gg](https://anyps5.gg).

## Executando testes

Os [testes do relinker](../../dev/BUILD.md#relinker-only) não exigem submódulos nem GPU.
Na raiz do repositório, execute:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Para a suíte completa de testes, veja [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Analise relatórios de execução e rastros de desempenho localmente com Python 3.10 ou superior. Na raiz do repositório, examine o relatório de exemplo sem compilar o AnyPS5 nem iniciar um jogo.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

O exemplo mostra uma interrupção antes do primeiro quadro. Para visualizá-lo, execute `python tools/diagnostics.py gui` e selecione **Open file**. Apenas a interface gráfica requer Tkinter e uma tela.

[Guia de diagnóstico, exemplos de automação e captura de rastros](../../dev/TRACING.md#anyps5-diagnostics)

## Mapeamento de entrada

Controles mapeados pelo SDL são suportados, incluindo analógicos e gatilhos. Os controles de teclado e mouse podem ser configurados com um arquivo `anyps5-input.ini`. Veja [mapeamento de entrada](../../user/INPUT_MAPPING.md) para os dispositivos suportados e o formato de configuração.

## Aviso legal

Este projeto destina-se a fins de interoperabilidade, pesquisa, preservação e compatibilidade. Ele não inclui, distribui nem exige software protegido por direitos autorais, firmware, chaves criptográficas ou bibliotecas proprietárias. Os usuários são responsáveis por garantir que quaisquer binários usados com este projeto sejam obtidos e utilizados de acordo com as leis aplicáveis e os respectivos termos de licença.

O AnyPS5 é um projeto independente e não é afiliado, autorizado nem endossado pela Sony Interactive Entertainment. "PlayStation" e "PS5" são marcas registradas da Sony Interactive Entertainment Inc.

## Licença

Este projeto é licenciado sob a GNU General Public License versão 2 apenas.
