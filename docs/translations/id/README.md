[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | **Bahasa Indonesia** | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# Tentang

Alat untuk memindahkan file executable secara otomatis ke Linux dan Windows.

[**Konverter web**](https://boykopovar.github.io/AnyPS5/) - file tetap berada di perangkat Anda.

Berisi [relinker](../../../core/relinker) yang mengubah executable ke format asli sistem tujuan, serta implementasi [library prx sistem](../../../core/libs/prx) yang dapat ditautkan secara dinamis. Tanpa emulasi dan tanpa proses runtime terpisah.

[**Discord**](https://discord.gg/x9naWVzC6A), [Penggunaan](../../user/USAGE.md), [Petunjuk build](../../dev/BUILD.md), [Arsitektur](../../dev/ARCHITECTURE.md), [Technical debt proyek](../../dev/TechnicalDebt.md), [konvensi gaya kode](../../dev/CONVENTIONS.md), [cara berkontribusi](../../../CONTRIBUTING.md)

[**Arah pengembangan**](../../dev/ProjectDirection.md) - [Perbandingan backend grafis](https://github.com/boykopovar/AnyPS5/discussions/32098), pengujian

## Status

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[Riwayat progres](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Library sistem: persentase dari fungsi yang sejauh ini dikenal proyek (dideklarasikan di [core/libs/prx](../../../core/libs/prx)), bukan dari seluruh fungsi sistem PS5. Totalnya bertambah seiring makin banyak fungsi yang dideklarasikan.</sub>

Keadaan yang tidak didukung atau tidak terduga melempar exception C++, biasanya `std::runtime_error`. Exception yang tidak ditangkap mencetak `what()`-nya ke stderr dan mengakhiri proses.

[Shader recompiler](../../../core/shader/recompiler/Recompiler.cpp) berhasil menghasilkan SPIR-V (divalidasi dengan [Spirv-Tools](../../../3rdparty/SPIRV-Tools) bila di-build dengan `ANYPS5_ENABLE_SPIRV_TOOLS`).

Build khusus relinker berjalan di macOS, termasuk Apple silicon.

## Kompatibilitas

Status per game dan laporan pengujian ada di diskusi [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up), satu thread per judul. Lihat juga [anyps5.gg](https://anyps5.gg).

## Menjalankan pengujian

[Pengujian relinker](../../dev/BUILD.md#relinker-only) tidak memerlukan submodule atau GPU.
Dari root repositori, jalankan:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Untuk rangkaian pengujian lengkap, lihat [Build and test](../../../CONTRIBUTING.md#build-and-test).

## AnyPS5 Diagnostics

Gunakan Python 3.10 atau lebih baru untuk memeriksa laporan eksekusi dan rekaman kinerja secara lokal. Jalankan perintah ini dari direktori utama repositori untuk melihat contoh tanpa mengompilasi AnyPS5 atau menjalankan gim.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

Contoh ini menunjukkan proses yang berhenti secara tidak normal sebelum bingkai pertama. Jalankan `python tools/diagnostics.py gui` lalu pilih **Open file**. Hanya antarmuka grafis yang memerlukan Tkinter dan layar.

[Panduan diagnostik, contoh otomatisasi, dan perekaman kinerja](../../dev/TRACING.md#anyps5-diagnostics)

## Pemetaan input

Controller yang dipetakan oleh SDL didukung, termasuk stik analog dan trigger. Kontrol keyboard dan mouse dapat diatur dengan file `anyps5-input.ini`. Lihat [pemetaan input](../../user/INPUT_MAPPING.md) untuk perangkat yang didukung dan format konfigurasinya.

## Penafian

Proyek ini ditujukan untuk interoperabilitas, riset, pelestarian, dan kompatibilitas. Proyek ini tidak menyertakan, mendistribusikan, atau memerlukan perangkat lunak berhak cipta, firmware, kunci kriptografi, maupun library proprietary. Pengguna bertanggung jawab memastikan bahwa setiap binary yang digunakan dengan proyek ini diperoleh dan digunakan sesuai hukum yang berlaku dan ketentuan lisensinya masing-masing.

AnyPS5 adalah proyek independen dan tidak berafiliasi dengan, tidak diizinkan, maupun tidak didukung oleh Sony Interactive Entertainment. "PlayStation" dan "PS5" adalah merek dagang Sony Interactive Entertainment Inc.

## Lisensi

Proyek ini dilisensikan di bawah GNU General Public License versi 2 saja.
