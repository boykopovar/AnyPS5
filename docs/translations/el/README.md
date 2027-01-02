[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | **Ελληνικά** | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# Σχετικά

Εργαλείο για την αυτόματη μεταφορά (porting) εκτελέσιμων αρχείων σε Linux και Windows.

[**Μετατροπέας Web**](https://boykopovar.github.io/AnyPS5/) – τα αρχεία παραμένουν στη συσκευή σας.

Περιλαμβάνει έναν [relinker](../../../core/relinker) που μετατρέπει το εκτελέσιμο αρχείο στη εγγενή (native) μορφή του συστήματος-στόχου, καθώς και υλοποιήσεις των [βιβλιοθηκών συστήματος prx](../../../core/libs/prx) κατάλληλες για δυναμική σύνδεση (dynamic linking). Χωρίς εξομοίωση (emulation) ή ξεχωριστή διεργασία κατά τον χρόνο εκτέλεσης.

[**Discord**](https://discord.gg/x9naWVzC6A), [Χρήση](../../user/USAGE.md), [Οδηγίες μεταγλώττισης (Build)](../../dev/BUILD.md), [Αρχιτεκτονική](../../dev/ARCHITECTURE.md), [Τεχνικό χρέος του έργου](../../dev/TechnicalDebt.md), [Κανόνες στυλ κώδικα](../../dev/CONVENTIONS.md), [Πώς να συνεισφέρετε](../../../CONTRIBUTING.md)

[**Κατευθύνσεις ανάπτυξης**](../../dev/ProjectDirection.md) - [Σύγκριση μηχανών γραφικών](https://github.com/boykopovar/AnyPS5/discussions/32098), δοκιμές

## Κατάσταση

[![Libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Ιστορικό προόδου](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Βιβλιοθήκες συστήματος: ποσοστό των συναρτήσεων που είναι γνωστές στο έργο μέχρι στιγμής (δηλωμένες στο [core/libs/prx](../../../core/libs/prx)), και όχι του συνόλου των συναρτήσεων συστήματος του PS5. Το σύνολο αυξάνεται καθώς δηλώνονται περισσότερες συναρτήσεις.</sub>

Οι μη υποστηριζόμενες ή απροσδόκητες καταστάσεις προκαλούν μια εξαίρεση (exception) της C++, συνήθως std::runtime_error. Μια εξαίρεση που δεν συλλαμβάνεται εκτυπώνει το what() της στο stderr και τερματίζει τη διεργασία.

Ο [αναμεταγλωττιστής shaders (shader recompiler)](../../../core/shader/recompiler/Recompiler.cpp) παράγει επιτυχώς SPIR-V (επικυρωμένο μέσω [Spirv-Tools](../../../3rdparty/SPIRV-Tools)) όταν χτίζεται με το ANYPS5_ENABLE_SPIRV_TOOLS.

Το build που περιλαμβάνει μόνο τον relinker εκτελείται και σε macOS, συμπεριλαμβανομένων των επεξεργαστών Apple silicon.

## Συμβατότητα

Η κατάσταση κάθε παιχνιδιού και οι αναφορές δοκιμών βρίσκονται στις συζητήσεις του [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), ένα νήμα ανά τίτλο. Δείτε επίσης [anyps5.gg](https://anyps5.gg).

## Εκτέλεση δοκιμών

Οι [δοκιμές του relinker](../../dev/BUILD.md#relinker-only) δεν απαιτούν submodules ή GPU.
Από τη ρίζα του αποθετηρίου, εκτελέστε:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Για την πλήρη σουίτα δοκιμών, δείτε [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Αναλύστε τοπικά αναφορές εκτέλεσης και ίχνη επιδόσεων με Python 3.10 ή νεότερη έκδοση. Εκτελέστε την εντολή από τη ρίζα του αποθετηρίου για να δείτε το παράδειγμα χωρίς να μεταγλωττίσετε το AnyPS5 ή να ξεκινήσετε παιχνίδι.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

Το παράδειγμα δείχνει μη φυσιολογικό τερματισμό πριν από το πρώτο καρέ. Εκτελέστε `python tools/diagnostics.py gui` και επιλέξτε **Open file**. Μόνο η γραφική διεπαφή απαιτεί Tkinter και οθόνη.

[Οδηγός διάγνωσης, παραδείγματα αυτοματοποίησης και καταγραφή ιχνών](../../dev/TRACING.md#anyps5-diagnostics)

## Αντιστοίχιση εισόδου (Input mapping)

Υποστηρίζονται χειριστήρια παιχνιδιών με αντιστοίχιση SDL, συμπεριλαμβανομένων των αναλογικών μοχλών και των σκανδαλών. Ο έλεγχος με πληκτρολόγιο και ποντίκι μπορεί να ρυθμιστεί μέσω ενός αρχείου `anyps5-input.ini`. Δείτε την [αντιστοίχιση εισόδου](../../user/INPUT_MAPPING.md) για τις υποστηριζόμενες συσκευές και τη μορφή ρύθμισης.

## Αποποίηση ευθυνών

Αυτό το έργο προορίζεται για σκοπούς διαλειτουργικότητας, έρευνας, διατήρησης και συμβατότητας. Δεν περιλαμβάνει, δεν διανέμει και δεν απαιτεί λογισμικό που προστατεύεται από πνευματικά δικαιώματα, υλικολογισμικό (firmware), κρυπτογραφικά κλειδιά ή ιδιόκτητες βιβλιοθήκες. Οι χρήστες είναι υπεύθυνοι να διασφαλίζουν ότι οποιοδήποτε εκτελέσιμο αρχείο χρησιμοποιείται με αυτό το έργο έχει αποκτηθεί και χρησιμοποιείται σύμφωνα με τους ισχύοντες νόμους και τους αντίστοιχους όρους άδειας χρήσης.

Το AnyPS5 είναι ένα ανεξάρτητο έργο και δεν συνδέεται, δεν εξουσιοδοτείται και δεν υποστηρίζεται από τη Sony Interactive Entertainment. Τα «PlayStation» και «PS5» είναι εμπορικά σήματα της Sony Interactive Entertainment Inc.

## Άδεια χρήσης

Αυτό το έργο διανέμεται υπό την άδεια GNU General Public License έκδοση 2 μόνο.
