[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | **Français** | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# À propos

Outil de portage automatique d'exécutables vers Linux et Windows.

[**Convertisseur web**](https://boykopovar.github.io/AnyPS5/) - les fichiers restent sur votre appareil.

Inclut un [relinker](../../../core/relinker) qui convertit l'exécutable au format natif du système cible ainsi que des implémentations des [bibliothèques prx système](../../../core/libs/prx) adaptées à l'édition de liens dynamique. Aucune émulation ni processus d'exécution séparé.

[**Discord**](https://discord.gg/x9naWVzC6A), [Utilisation](../../user/USAGE.md), [Instructions de compilation](../../dev/BUILD.md), [Architecture](../../dev/ARCHITECTURE.md), [Dette technique du projet](../../dev/TechnicalDebt.md), [conventions de style de code](../../dev/CONVENTIONS.md), [contribuer](../../../CONTRIBUTING.md)

[**Orientations du projet**](../../dev/ProjectDirection.md) - [Comparaison des moteurs graphiques](https://github.com/boykopovar/AnyPS5/discussions/32098), tests

## État

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Historique de progression](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Bibliothèques système : pourcentage des fonctions connues du projet jusqu'à présent (déclarées dans [core/libs/prx](../../../core/libs/prx)), et non de toutes les fonctions système de la PS5. Le total augmente à mesure que de nouvelles fonctions sont déclarées.</sub>

Les états non pris en charge ou inattendus lèvent une exception C++, généralement `std::runtime_error`. Une exception non interceptée affiche son `what()` sur `stderr` et termine le processus.

Le [recompilateur de shaders](../../../core/shader/recompiler/Recompiler.cpp) produit avec succès du SPIR-V (validé via [Spirv-Tools](../../../3rdparty/SPIRV-Tools) lors d'une compilation avec `ANYPS5_ENABLE_SPIRV_TOOLS`).

La compilation en mode relinker seul fonctionne sur macOS, y compris sur Apple silicon.

## Compatibilité

L'état par jeu et les rapports de test se trouvent dans les discussions [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), un fil par titre. Voir aussi [anyps5.gg](https://anyps5.gg).

## Exécuter les tests

Les [tests du relinker](../../dev/BUILD.md#relinker-only) ne nécessitent ni sous-modules ni GPU.
Depuis la racine du dépôt, exécutez :

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Pour la suite de tests complète, consultez [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Analysez les rapports d’exécution et les traces de performance en local avec Python 3.10 ou une version ultérieure. Depuis la racine du dépôt, examinez le rapport fourni sans compiler AnyPS5 ni lancer de jeu.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

L’exemple montre un arrêt anormal avant la première image. Pour le visualiser, lancez `python tools/diagnostics.py gui` puis sélectionnez **Open file**. Seule l’interface graphique nécessite Tkinter et un écran.

[Guide de diagnostic, exemples d’automatisation et capture de traces](../../dev/TRACING.md#anyps5-diagnostics)

## Mappage des entrées

Les manettes mappées par SDL sont prises en charge, y compris les sticks analogiques et les gâchettes. Les contrôles clavier et souris peuvent être configurés avec un fichier `anyps5-input.ini`. Consultez [mappage des entrées](../../user/INPUT_MAPPING.md) pour connaître les périphériques pris en charge et le format de configuration.

## Avertissement

Ce projet est destiné à des fins d'interopérabilité, de recherche, de préservation et de compatibilité. Il n'inclut, ne distribue ni ne requiert aucun logiciel protégé par le droit d'auteur, firmware, clé cryptographique ou bibliothèque propriétaire. Les utilisateurs sont responsables de s'assurer que tout binaire utilisé avec ce projet est obtenu et utilisé conformément aux lois applicables et aux conditions de licence respectives.

AnyPS5 est un projet indépendant et n'est ni affilié à, ni autorisé ou approuvé par Sony Interactive Entertainment. « PlayStation » et « PS5 » sont des marques déposées de Sony Interactive Entertainment Inc.

## Licence

Ce projet est sous licence GNU General Public License version 2 uniquement.
