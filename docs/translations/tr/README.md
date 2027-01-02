[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | [日本語](../ja/README.md) | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | **Türkçe** | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# Hakkında

Çalıştırılabilir dosyaları Linux ve Windows'a otomatik olarak taşıyan bir araç.

[**Web dönüştürücü**](https://boykopovar.github.io/AnyPS5/) - dosyalar cihazınızda kalır.

Projede, çalıştırılabilir dosyayı hedef sistemin kendi formatına dönüştüren bir [relinker](../../../core/relinker) ve [sistem prx kütüphanelerinin](../../../core/libs/prx) dinamik bağlamaya uygun implementasyonları bulunur. Emülasyon ya da ayrı bir çalışma zamanı süreci kullanılmaz.

[**Discord**](https://discord.gg/x9naWVzC6A), [Kullanım](USAGE.md), [Derleme talimatları](../../dev/BUILD.md), [Mimari](../../dev/ARCHITECTURE.md), [Projenin teknik borcu](../../dev/TechnicalDebt.md), [kod stili kuralları](../../dev/CONVENTIONS.md), [katkıda bulunma](../../../CONTRIBUTING.md)

[**Projenin öncelikleri**](../../dev/ProjectDirection.md) - [Grafik motorlarının karşılaştırılması](https://github.com/boykopovar/AnyPS5/discussions/32098), testler

## Durum

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[İlerleme geçmişi](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* Sistem kütüphaneleri: Oran, PS5'teki tüm sistem fonksiyonlarına göre değil, projenin şu ana kadar bildiği fonksiyonlara ([core/libs/prx](../../../core/libs/prx) içinde deklare edilenler) göre hesaplanır. Daha fazla fonksiyon deklare edildikçe toplam sayı artar.</sub>

Desteklenmeyen ya da beklenmeyen bir durumda C++ istisnası (genellikle `std::runtime_error`) fırlatılır. Hiçbir yerde yakalanmayan bir istisna `what()` mesajını stderr'e yazdırır ve programı sonlandırır.

[Shader recompiler](../../../core/shader/recompiler/Recompiler.cpp) başarıyla SPIR-V üretir (`ANYPS5_ENABLE_SPIRV_TOOLS` ile derlendiğinde [Spirv-Tools](../../../3rdparty/SPIRV-Tools) ile doğrulanır).

Yalnızca relinker'dan oluşan derleme macOS'ta da çalışır, Apple silicon dahil.

## Uyumluluk

Oyunların tek tek durumu ve test raporları [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up) tartışmalarında yer alır; her oyun için ayrı bir konu açılır. Ayrıca bkz. [anyps5.gg](https://anyps5.gg).

## Testleri çalıştırma

[relinker testleri](../../dev/BUILD.md#relinker-only) alt modül veya GPU gerektirmez.
Depo kökünden şunu çalıştırın:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

Tam test paketi için [Build and test](../../../CONTRIBUTING.md#build-and-test) bölümüne bakın.

## AnyPS5 Diagnostics

Çalıştırma raporlarını ve performans izlerini yerel olarak incelemek için Python 3.10 veya üstünü kullanın. AnyPS5’i derlemeden veya oyun başlatmadan örnek raporu depo kökünde inceleyebilirsiniz.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

Örnekte işlem ilk kareden önce sonlanır. Görsel inceleme için `python tools/diagnostics.py gui` komutunu çalıştırıp **Open file** seçeneğini seçin. Yalnızca grafik arayüzü Tkinter ve ekran gerektirir.

[Örnek inceleme, otomasyon ve iz kaydı](../../dev/TRACING.md#anyps5-diagnostics)

## Kontrol eşleme

SDL eşlemesi bulunan oyun kontrolcüleri, analog çubuklar ve tetik tuşları dahil, desteklenir. Klavye ve fare kontrolleri `anyps5-input.ini` dosyasıyla yapılandırılabilir. Desteklenen cihazlar ve yapılandırma formatı için [kontrol eşleme](INPUT_MAPPING.md) sayfasına bakın.

## Yasal Uyarı

Bu proje birlikte çalışabilirlik, araştırma, arşivleme ve uyumluluk amacıyla hazırlanmıştır. Telif hakkıyla korunan yazılım, bellenim (firmware), şifreleme anahtarı ya da kapalı kaynaklı kütüphane içermez, dağıtmaz ve gerektirmez. Bu projeyle kullanılan ikili dosyaların (binary) yürürlükteki yasalara ve ilgili lisans şartlarına uygun biçimde edinilmesi ve kullanılması kullanıcıların kendi sorumluluğundadır.

AnyPS5 bağımsız bir projedir. Sony Interactive Entertainment ile bağlantılı değildir; Sony tarafından yetkilendirilmemiş veya onaylanmamıştır. "PlayStation" ve "PS5", Sony Interactive Entertainment Inc. şirketinin ticari markalarıdır.

## Lisans

Bu proje, GNU Genel Kamu Lisansı'nın yalnızca 2. sürümü kapsamında lisanslanmıştır.
