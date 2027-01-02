# Çalıştırma raporu

`anyps5-report.json`, tek bir çalıştırmanın yapılandırılmış özetidir. [`run-report.schema.json`](../../run-report.schema.json) biçiminin tek doğruluk kaynağıdır; [`run-report-fixtures/`](../../run-report-fixtures/) içindeki örnek raporların hepsi ona göre doğrulanır. Bu sürüm 1'dir. Bir alan eklemek sürüm 1'i korur; bir alanı yeniden adlandırmak ya da kaldırmak veya anlamını değiştirmek sürüm 2'dir.

Bir raporun okunabilir özetini şununla yazdırın:

```sh
python3 tools/run_report_summary.py path/to/anyps5-report.json
```

Özet çalıştırmanın sonucunu, ulaşılan son aşamayı, çizim sayılarını, sistem bilgilerini ve varsa eksik işlev ve gölgelendirici tanılarını içerir. Toplanmayan bölümleri ve kısaltılan listeleri belirtir. Araç yerel raporu okur ve yüklemeden standart çıktıya UTF-8 yazar.

Raporlanan çalıştırma başarısız olsa bile özet yazıldığında komut 0 ile çıkar. Rapor okunamaz veya yorumlanamazsa çıkış kodu 2’dir. Uygulamanın nasıl sonlandığını öğrenmek için özetteki `Result` satırına veya JSON raporundaki `run.exit` alanına bakın.

Windows PowerShell 5.1, `>` ile yönlendirmede varsayılan olarak UTF-16LE yazar. Özeti UTF-8 kaydetmek için yönlendirmeyi `cmd` ile yapın.

```powershell
cmd /d /c 'python tools/run_report_summary.py "path to/anyps5-report.json" > summary.txt'
```

Dosya makinenizde kalır. Paylaşmadıkça hiçbir şey yüklenmez.

Metin özeti her eksik işlev veya desteklenmeyen gölgelendirici listesinin ilk beş satırını gösterir.
Tam raporda başka satırların bulunduğu iletisi JSON içindeki diğer girdileri belirtir.
Atlanan gözlem sayısı ise çalışma zamanının JSON’a eklemediği gözlemleri gösterir.

## Birden çok raporu inceleme

Uygulama başlatmadan JSON özeti almak için raporları `--triage` seçeneğine verin.

```sh
python3 tools/run_report_summary.py --triage run-a/anyps5-report.json run-b/anyps5-report.json
```

`anyps5-run-triage` sürüm 1 çıktısı girdi sayısını, benzersiz çalıştırmaları ve yinelenen raporları içerir. Raporlar uygulama kimliği, içerik sürümü, derleme commit’i, sürüm ve değişiklik durumuna göre gruplanır. Bilinmeyen değerler `null` kalır. Aynı grupta olmak aynı donanımın veya ayarların kullanıldığını göstermez.

Her grupta çıkış türleri, aşamalar ve durma nedenleri sayılır. Her eksik işlev için onu gözlemleyen çalıştırma sayısı ve kaydedilen toplam çağrı sayısı verilir. Kapsam sayıları tam listeleri, kısmi listeleri ve veri toplanmayan çalıştırmaları ayırır. Veri toplanmışsa kurtarılan, eksik kalan veya eksik işlevlerden bazılarını dışarıda bırakan raporların kapsamı kısmidir. Yalnızca tam ve boş listeler `complete_without_observations` altında sayılır. Olmayan bir rapordan sonuç çıkarılamaz.

`missing_functions` dizisi `library` ve `name` çiftine göre gruplar. Kütüphanesi null olan işlev, aynı adlı ancak kütüphanesi bilinen işlevden ayrı tutulur.
Aynı çift için bir çalıştırmadaki üç çağrı ve diğerindeki bir çağrı
`observed_calls: 4` ve `runs: 2` üretir.
Grupları karşılaştırırken bu toplamlarla birlikte kapsam sayılarını kullanın.

Çalıştırma kimliği ve inceleme verileri aynı olan kopyalar bir kez sayılır. Aynı çalıştırma için çelişen veriler varsa komut 2 ile çıkar ve çelişen girdinin sırasını belirtir. Okunamayan veya yorumlanamayan bir rapor da kısmi özet yazılmadan 2 ile sonuçlanır. Özette çalıştırma kimlikleri, dosya yolları, sistem ayrıntıları ve serbest metin durma iletileri bulunmaz.

## Kapatma

Rapor varsayılan olarak yazılır. Başlatma bayrağı `--aps5-report=off` ya da ortam değişkeni `APS5_REPORT=0` ile kapatın. Bayrak ortam değişkenine, ortam değişkeni de varsayılana (açık) üstündür. Bir ini ayarı yoktur. Bayrak, yeterince yeni bir relinker ile dönüştürülmüş bir oyun gerektirir; ortam değişkeni eski dönüştürmelerle de çalışır. Çalışma zamanı bayrağı komut satırından okur ve kaldırmaz, bu yüzden oyun argümanlarında `--aps5-report=...` değerini görebilir. Oyun kendini yeniden başlattığında seçim `APS5_REPORT` ile iletilir.

## Nereye yazılır

`anyps5-report.json` uygulamanın çalıştırılabilir dosyasının yanına yazılır. Yazılamazsa işletim sisteminizin AnyPS5 veri dizinindeki `reports/<run id>/` klasörüne bakın.

- Windows’ta `%LOCALAPPDATA%\AnyPS5` kullanılır.
- Linux’ta `XDG_DATA_HOME` mutlak bir yolsa `$XDG_DATA_HOME/AnyPS5`, değilse `$HOME/.local/share/AnyPS5` kullanılır.
- macOS’ta `~/Library/Application Support/AnyPS5` kullanılır.

Normal çıkışta başarı iletisi yalnızca rapor dosyasının adını gösterir. Yedek klasörün adı, küçük harfli 32 onaltılık basamaktan oluşan rastgele `run.id` değeridir.

Rapor, konuk uygulama `exit` veya `_exit` çağırdığında bir kez yazılır. Linux ve macOS’ta giriş işlevinden dönüldüğünde veya ana sistem `std::exit` çağırdığında da yazılır. Windows’ta DLL çıkış işleyicileri yükleyici kilidi altında çalıştığından girişten dönüş rapor yazmaz. Windows ve macOS kodu ile dizin bağlantısı testi çalıştırılmadı. Uygulanmamış bir işlev çağrısı gibi yakalanmayan bir istisna (`std::terminate`) durumunda rapor `abort` sonucuyla sonlandırma işleyicisinden önce veya uygulama kendi işleyicisini kurduysa ondan sonra yazılır. Zorla sonlandırılan veya çöken işlem rapor yazmaz.

## `anyps5.modified` ne anlama gelir

İzlenen dosyalarda değişiklik, yok sayılmayan izlenmemiş dosya veya değiştirilmiş alt modül varsa değer `true` olur. Kaynağı denetlenen kayıtlı bir kütüphane başka bir commit’ten veya değiştirilmiş bir ağaçtan derlenmişse de `true` olur. Derleme ve denetlenen tüm kütüphaneler temiz ve uyumluysa değer `false` olur. Git durumu bilinmiyorsa veya temiz bir derlemede gerekli bir kütüphane doğrulanamıyorsa değer `null` olur.

## Bilinmeyen null'dur

Çalışma zamanının bilemeyeceği bir değer, hiçbir zaman tahmin değil, `null`'dır. Bu `anyps5.*`, her `game.*` ve `system.*` alanı, `system.gpu` nesnesinin tamamı, `run.exitCode`, `stop.source` ve komut ayrıntıları için geçerlidir. Null'u yanlış ya da sıfır olarak değil, "bilinmiyor" olarak okuyun.

Rapordaki her metin değeri, kullanıcı adları, ana bilgisayar adları, adresler ve hesap numaraları için aynı süzgeçten geçer. Noktalarla ayrılmış dört sayıdan oluşan bir sürüm (`1.2.3.4`) bir IPv4 adresine benzer, bu yüzden bir adres yazma riskini almak yerine dışarıda bırakılır (null); üç sayılı sürümler (`01.002.000`) ve sürüm etiketleri (`v0.1.3`) korunur.

Çalıştırma kimliği ve commit yalnızca onaltılık desenlerine göre denetlenir. Rapor her zaman `run.id` içerir. Derleme commit'i `anyps5.commit` `null` olabilir. Biliniyorsa commit raporda 40 onaltılık basamaktır ve özet ilk 12 basamağı gösterir. Commit, sürüm ve değişiklik durumunun tümü bilinmiyorsa, `missing-metadata-gpu.json` dosyasında olduğu gibi, özette `Build` satırı yer almaz.

`game.titleId`, yalnızca `PPSA` ya da `CUSA` biçimiyle eşleştiğinde (dört büyük harf ve beş rakam) kopyalanır; aksi halde null'dır.

## Çalıştırma (Run)

Özet, ulaşılan en ileri aşamayı toplam çalıştırma süresiyle eşleştirir. `stop-none.json` dosyasında `Progress: presents after 312.4 seconds`, çalıştırmanın 312,4 saniye sürdüğü anlamına gelir. İlk kare 9,3. saniyede sunuldu (`milestones.firstPresent`) ve ortalama FPS hesaplamak için kullanılan pencere 303,1 saniye sürdü (`fpsWindowSeconds`).

Aynı örnek, `Frame times` satırı olmadan `Rendering: 12580 frames, 41.50 average FPS` gösterir. `frameMs` ve `longestFrameMs` alanları sürüm 1'de isteğe bağlıdır. Özet mevcut olan ölçümleri gösterir ve her iki alan da yoksa veya `null` ise satırı atlar.

| Alan | Anlamı |
|---|---|
| `seconds` | Çalıştırmanın başlangıcından itibaren saniye cinsinden toplam geçen süre. |
| `stage` | Çalışma zamanının gözlemlediği en ileri dönüm noktası. `unknown` başlangıç değeridir. Çalışma zamanı hiçbir zaman `converts` iddia etmez: dönüştürme dönüştürücüde gerçekleşir. |
| `loads` | Giriş köprüsü başlatma devrine ulaştı. Windows’ta bu, başlangıç kütüphanelerinin yüklenmesinden ve hemen gerekli içe aktarmaların çözümlenmesinden sonradır. Diğerleri daha sonra yüklenebilir. |
| `starts` | Giriş köprüsü uygulamanın ana giriş noktasını çağırma aşamasına ulaştı. |
| `first-draw` | GPU'ya gerçek bir oyun çizimi ya da dispatch'i gönderildi. |
| `presents` | GPU görüntülenmek üzere bir oyun karesini kabul etti. Bu, karenin görünür ya da siyah olmadığını kanıtlamaz. |
| `milestones` | Başlangıçtan itibaren saniye. Ulaşılmayan dönüm noktaları dışarıda bırakılır. |
| `exit` | Şema `clean`, `crash`, `abort` veya `killed` değerlerini kabul eder. Oyunun sıfırdan farklı bir çıkış kodu otomatik olarak bir çökme değildir. |
| `exitCode` | Biliniyorsa işlemin çıkış kodu, aksi halde null. |
| `averageFps`, `fpsWindowSeconds` | İlk sunulan kareden sonuncusuna kadar ölçülen saniyedeki kare sayısı ve o pencerenin saniye cinsinden uzunluğu. İkisi de ikiden az sunulan karede null'dır. |
| `frameMs` | Sunulan kareler arasındaki son 2048 aralığın milisaniye cinsinden `p50`, `p90` ve `p99` değerleri. İkiden az kare veya dönüm noktası kapsamı yoksa null. Sıralı `n` aralıkta `p` yüzdeliği sıfır tabanlı `floor(p * n)` konumundaki değerdir. Dizi aşılırsa son değer kullanılır. Performans izi de aynı yöntemi kullanır. 10 aralıkta `p50` altıncı, `p90` onuncu değerdir. En yakın sıra yöntemi beşinci ve dokuzuncu değerleri verir. Bu yöntemi kullanan `tools/presentmon_compare.py` aynı karelerde `p99` için bir alt sırayı verebilir. |
| `longestFrameMs` | Tüm çalıştırma boyunca sunulan iki kare arasındaki en uzun süre, milisaniye cinsinden. Uygulama donduğunda veya ekran yenilenmediğinde `averageFps` ve `frameMs` normal görünse bile uzun bekleme burada görünür. İkiden az kare sunulmuşsa veya dönüm noktaları kapsam dışıysa null. Eski derlemelerde bu alan yoktur. |
| `redZone` | Windows'ta yürütülebilir dosyanın `.rzframe` bölümünden okunan red-zone çerçeveleme sayıları: `leaves` (bulunan red-zone yaprak işlevleri), `unframed` (çerçevesiz bırakılan yaprak işlevler) ve `imagesWithoutBounds` (`.eh_frame` sınırları olmayan görüntüler). Diğer platformlarda veya yürütülebilir dosyada `.rzframe` bölümü olmadığında atlanır. |
| `recovered` | Çalıştırma rapor yazmadan sona erdikten sonra yeniden oluşturulan bir rapor için true. Bu durumda sürüm 1 şeması `exit` değerinin `killed`, `exitCode` değerinin `null` ve `stop.reason` değerinin `unclean-unknown` olmasını gerektirir. |
| `incomplete` | Çalışma zamanı bir gözlemi attığında bu bayrağı ayarlar. Şema ayrıca kurtarılan her raporda bunun true olmasını gerektirir. |

Mevcut çalışma zamanı, zorla sonlandırılan veya çöken bir çalıştırmada rapor yazmaz. Yapay `killed-recovered.json` örneği, sürüm 1 şemasının kabul ettiği kurtarılmış bir raporu gösterir. Özet aracı bu örneği okur ve `Result: killed` ile bir kurtarma uyarısı yazdırır.

## Çalıştırma tarifi (Run recipe)

Çalışma zamanı `anyps5-report.json` yazdıktan sonra yanına `anyps5-recipe.json` yazmayı dener. Tarif `run.id`, `anyps5.commit` (derleme commit’i veya null), `argv` (işlem argümanları) ve `environment` (işlem başlatıldığında ayarlı olan ve ad süzgecini geçen `ANYPS5_*` değişkenleri; [ayarlar dosyasındaki](../../user/USAGE.md#settings-file) değerler bunların arasında değildir ve günlük onları ayrıca adlandırır) alanlarını içerir. `configFiles` yalnızca belirtilmişse `ANYPS5_INPUT_CONFIG` dosya adını kaydeder. Varsayılan eşlemeler ve uygulama profilleri otomatik olarak aranmaz.

`input` kumanda girdisinin kaynağını belirtir. Kayıt raporun yanına yazıldıysa `recording` alanı `anyps5-pad.txt`, aksi halde null olur. Boyut sınırına ulaşıldığında `recordingTruncated` true olur. `script`, `replay` ve `record` alanları sırasıyla `APS5_PAD_SCRIPT`, `APS5_PAD_REPLAY` ve `APS5_PAD_RECORD` değişkenlerindeki dizinsiz dosya adları veya null değeridir. Döngüde `scriptLoopMs` değeri `APS5_PAD_SCRIPT_LOOP_MS` olur. `APS5_PAD_INPUT_FILE` veya `APS5_PAD_SCRIPT_LIVE` ayarlandıysa `live` true olur. Bu durumda çalışma sırasında gelen girdiyi yalnızca kayıt saklar. `APS5_NO_PAD_INPUT` ayarlandıysa `keyboardIgnored` true olur.

Rapor açık ve `APS5_PAD_RECORD` ayarlanmamışsa çalışma zamanı 0 numaralı porttan okunan tüm düğme, çubuk ve analog tetik değişikliklerini kaydeder. Girdi kumandadan, klavyeden, betikten veya `APS5_PAD_INPUT_FILE` üzerinden gelebilir. Raporun yanına `APS5_PAD_RECORD` biçiminde `anyps5-pad.txt` yazılır. İlk okumadan itibaren aynı girdiyi aynı zamanlarda uygulamak için `APS5_PAD_REPLAY=anyps5-pad.txt` kullanın. Dosya 4 MiB ile sınırlıdır. Sonraki değişiklikler atlanır ve son kaydedilen durum korunur. Kumanda hiç okunmadıysa dosya yazılmaz ve varsa eski kayıt kaldırılır. Çökme gibi rapor yazılmayan durumlarda girdi dosyası da yazılmaz.

Değerler raporla aynı metin süzgecinden geçer, bu yüzden bir yol ya da kullanıcı adı `[redacted]` olarak görünür. Adı `TOKEN`, `KEY`, `PASSWORD` veya `SECRET` içeren bir değişken, değeri ne olursa olsun hiçbir zaman yazılmaz. Tarif yazılamasa bile rapor kullanılabilir durumdadır.

## Durma (Stop)

`stop.kind`, çıkış yoluyla biten bir çalıştırma için `none` ve `stop.reason` `guest-exit`'tir. Ana bilgisayar önce oyundan çıkmasını istediğinde `stop.reason` `quit-requested`'dır: pencere kapatıldığında mesaj `The window was closed.` olur ve isteğin başka bir yoldan geldiğini, örneğin `timeout`'tan SIGTERM, Ctrl+C ya da bir Quit komutu, pencere kapatılmadan çıkması istendiğini söyler. `std::terminate` ile biten bir çalıştırmanın `stop.reason` değeri `runtime-stop`'tur: uygulanmamış bir fonksiyon fırlattığında `stop.kind`, fonksiyon ve `source` ile `missing-function`'dır; aksi halde istisnanın metni mesaj olarak `other`'dır. Şema diğer türleri ve nedenleri listeler; bu derleme yalnızca bunları yazar.

## `system` neyi tutar

`system.osVersion` işletim sistemi adı ve sürümüdür (Linux'ta dağıtımın `os-release` içindeki `NAME` ve `VERSION_ID` değeri ile çekirdek sürümünün ilk üç sayısı, örneğin `Ubuntu 24.04 (kernel 5.15.153)`; satıcının ya da kullanıcının çekirdek sürümüne eklediği her şey dışarıda bırakılır), `system.cpu` CPU model adıdır (` @ 3.50GHz` gibi sondaki saat hızı olmadan), `system.ramGiB` tam GiB cinsinden kurulu bellektir ve `system.gpu` çalışma zamanının seçtiği grafik aygıtıdır: `vendor` (PCI satıcı kimliğinden: `AMD`, `NVIDIA`, `Intel`, `Apple` veya `Other`), `name`, `driver` (sürücünün kendi adı ve sürüm metni) ve `vulkan` (aygıtın API sürümü). `gpu`, aygıt seçildiğinde ayarlanır; bu yüzden ondan önce duran bir çalıştırmanın raporunda null'dır. Bunların model ve sürüm adları olması amaçlanır ve diğer her metin gibi süzülürler: oturum adınızı, ev klasörünüzün adını, bir adresi, bir hesap numarasını, bir UUID'yi, bir yolu, bir e-posta adresini ya da seri numarasına benzer bir belirteci içeren bir dize rapordan çıkarılır (o alan null olur). Ana bilgisayar adınız da karşılaştırılır, tek bir istisnayla: yalnızca `system.osVersion` içinde, bir ana bilgisayar adı kaynaktaki sabit bir listeden (`ubuntu`, `debian`, `fedora`, `arch`, `cachyos`, `manjaro`, `nixos` vb.) herkese açık bir dağıtımın tanımlayıcısına eşitse ve makinenin `os-release` dosyasındaki `ID` aynı girdiyse izin verilir (CachyOS çalıştıran `cachyos` adlı bir makine `CachyOS`'u korur). `ID`, sahibinin düzenleyebileceği bir metindir, bu yüzden yalnızca ayrıştırılıyorsa (eşleşen tırnaklar ya da hiç tırnak yok) ve listedeyse sayılır; `NAME` ve `ID_LIKE` hiçbir zaman sayılmaz. Listede olmayan bir dağıtımın adını taşıyan ya da `os-release` dosyası başka bir şey söyleyen bir ana bilgisayar, `system.osVersion` içindeki işletim sistemi adını kaybeder. Eşleşmeyen tırnaklı bir `os-release` değeri kullanılmaz ve işletim sistemi sürümü o zaman kalana geri döner (örneğin `Linux (kernel 6.8.0)`). `cpu`, `gpu.name` ve `gpu.driver` içinde her ad karşılaştırılır. Bir oturum adına bu izin hiçbir zaman verilmez, bu yüzden dağıtımın adındaki bir sözcüğe eşit bir oturum adı (Arch Linux'ta `arch`) `system.osVersion`'ı null yapar. Oturum adınızı içeren herhangi bir makine dizesi bütün olarak temizlenir, bu yüzden `arc` oturum adı `Intel Arc`'ı da temizler. Seri numarasına benzer kural (ikisi de bulunan on iki ya da daha fazla harf ve rakam), Mesa'nın geliştirme derlemelerinin yaptığı gibi uzun bir git karması taşıyan bir sürücü dizesini de düşürür.

## Bir sistemin hangi dönüm noktalarını kaydettiği

| Sistem | `loaded`, `started` | `firstDraw`, `firstPresent` | `stage`, `framesPresented`, kare hızı |
|---|---|---|---|
| Linux | hiçbir zaman kaydedilmez | kaydedilir | kaydedilir |
| Windows | güncel relinker ve rapor kancasını destekleyen çalışma zamanı ile kaydedilir | kaydedilir | kaydedilir |
| macOS | kaydedilir | kaydedilir | kaydedilir |

Mevcut çalışma zamanı tablodaki her sistemde `coverage.milestones` değerini true olarak ayarlar. Eksik bir dönüm noktası çalıştırmanın daha erken bittiğini veya sistemin ya da dönüştürmenin o noktayı desteklemediğini gösterebilir. Linux ve eski Windows dönüştürmeleri `loaded` veya `started` olmadan `first-draw` veya `presents` aşamasına ulaşabilir. Tek başına gönderilip beklenen hesaplama işi `firstDraw` değerini ayarlamaz.

`run.framesPresented` içindeki bir sıfırı yorumlamadan önce `coverage.milestones` değerini kontrol edin. Kapsam false olduğunda, `missing-metadata-gpu.json` dosyasında olduğu gibi, aşama `unknown`, dönüm noktaları boş ve sıfır bir yer tutucudur. Özet `Rendering: milestone data was not collected` der. Kapsam açıkken `zero-present.json` ölçülmüş bir sıfır kaydeder ve özet `Rendering: 0 frames` der.

## Çalışma zamanının saydıkları

- `milestones.firstDraw`, kaydedilmiş bir guest çizimi ya da dispatch'i taşıyan bir batch GPU kuyruğu tarafından kabul edildiğinde ayarlanır. Bir guest çizimi, çalışma zamanının gönderdiği her iki tür batch'te de sayılır; bir guest hesaplama dispatch'i yalnızca çalışma zamanının ana batch'ine kaydedildiğinde sayılır (tek başına gönderilip beklenen bir dispatch dönüm noktasını ayarlamaz). `firstPresent` ve `framesPresented`, swapchain kuyruğunun kabul ettiği guest ekran arabelleklerini sayar (suboptimal olan da dahil); dahili temizlemeler, test pikselleri ve reddedilen sunumlar sayılmaz. Windows’ta `loaded`, konuk başlatıcıları çalıştırılmadan veya ana giriş argümanları hazırlanmadan önce kaydedilir. `started` ise denetim ana girişe aktarılmadan hemen önce kaydedilir.
- `missing.functions`, çalışma zamanının uygulamadığı bir fonksiyona çağrıları sayar. Kütüphane, stub'ın derlendiği klasördür; çağrının nerede yapıldığını söylemeyen eski koddan gelen bir çağrının kütüphanesi null'dır. Ad, çalışma zamanının sonekinden arındırılmış export adıdır; şemaya uymayan bir ad listelenmez ve `truncated.functions` içinde sayılır.
- `shaders.compiled` ve `failed`, derlemeleri gerçekleştikleri yerde sayar (varyant başına bir kez); bir varyantın bellekte ya da disk önbelleğinden yeniden kullanımı bir önbellek isabeti sayılır.
- `shaders.compileMs`, başarısız olanlar dahil bu derlemelerde harcanan toplam duvar saati süresidir, milisaniye cinsinden. `shaders.slowCompiles`, 100 ms'den fazla süren derlemeleri sayar. Shader kapsamı kapalıyken ikisi de dışarıda bırakılır. Bunlar oyunu çalıştıran makinede ölçülür, bu yüzden yalnızca aynı makinede karşılaştırın.
- `shaders.unsupported`, yeniden derleyicinin çeviremediği komutları, kodlama ailesi ve sayısal opcode'a göre listeler (ad null'dır). Ayrıca hazırlanıp hiç kullanılmayan shader'larda karşılaşılan komutları da listeler; bu yüzden bir girdi tek başına çalıştırmanın onda durduğu anlamına gelmez; durmayı `stop` söyler.
- `shaders.imageFormats`, başlangıçtaki aygıt yetenek kontrolleri hariç guest biçim aramalarını, kullanımı `other` olarak gösterilerek ve çalışma zamanının reddettiği biçimlerle birlikte sayar. Bir biçimin kaç kez arandığını ölçer, kaç imajın onu kullandığını değil. `shaders.descriptors`, shader'ların bir çizim için hazırlandığı şekliyle bağlamalarını sayar; sayı kullanımı ölçer, ayrı shader'ları değil.
- `truncated`, atılan girdileri (bir fonksiyon, bir komut, bir biçim, bir bağlama türü), kaç çağrı yaptıklarından bağımsız olarak her biri için bir kez sayar. Toplayıcı meşgul olduğu için bir kanca bir gözlemden vazgeçmek zorunda kaldığında, eşleşen sayı en az 1'dir ve rapor `incomplete` olarak işaretlenir.
- Rapor kapalıyken bu listedeki hiçbir şey toplanmaz, sayılmaz ya da taranmaz.

## Grafik uyarıları

`graphics.warnings`, çalıştırma devam etse de görüntünün yanlış olabileceği olayları sayar. Bir oyun çalışıp yanlış bir şey gösterdiğinde önce buraya bakın. Bir girdi kanıt değil, işarettir: bazı oyunlar sonuçların üzerine bilerek yazar ve doğru görünür.

| `id` | Ne oldu |
|---|---|
| `image-results-dropped` | Bir görüntünün belleğine, görüntü aynı blok veya sayfa için hâlâ GPU sonuçları tutarken yazıldı. Yazılan baytlar korundu ve o blok veya sayfanın sonuçları atıldı. Bir oyun tümünün üzerine yazdığında bu normaldir. Çalışma zamanının karşılaştırabildiği sonuçlar yalnızca yazmanın çevresindeki 16 baytta atılır ve bunlar sayılmaz. |
| `image-destroyed-with-results` | Bir görüntü, sonuçları uygulamanın belleğine ulaşmadan serbest bırakıldı. Bir çalıştırmanın en sonunda bu normaldir. |
| `shadow-results-lost` | Çalışma zamanının içe aktarılan belleğin yanında tuttuğu sonuçlar, içe aktarma bittiğinde veya değiştiğinde kayboldu. |
| `multisample-target-not-published` | Çoklu örneklemeli bir renk hedefi, GPU onu orada okumadan önce belleğe yazılamadı. |
| `write-back-failed` | GPU işi bittikten sonraki bir adım başarısız oldu, bu yüzden sonuçları uygulamanın belleğinde eksik olabilir. |
| `labels-dropped` | Uygulamanın bekleyebileceği etiketlerin kaydedilmesi başarısız oldu. Bazıları yazılmamış olabilir. |
| `occlusion-samples-lost` | Bir occlusion sorgusunun sayılan örnekleri atılan işle birlikte kayboldu. |
| `snapshot-changed` | Sabitler veya tanımlayıcılar, onları okuyan çizim veya dispatch hazırlandıktan sonra değişti. |
| `draw-skipped`, `dispatch-skipped` | `APS5_SKIP_REFUSED_DRAWS`, `APS5_SKIP_REFUSED_DISPATCHES` veya `APS5_SKIP_SHADER` gibi bir anahtar bir çizimi veya dispatch'i atladı. |
| `draw-not-compiled`, `dispatch-not-compiled` | Bir çizim veya dispatch, gölgelendiricisi hâlâ derlendiği için atlandı. |
| `viewport-index-ignored`, `layer-export-ignored` | Bir gölgelendirici, çizimin izlemediği bir viewport veya katman seçebilir. |
| `mip-dcc-keys-ignored` | Mipmap'li bir dizi veya 3B renk hedefinin sıkıştırma meta verileri okunmaz. |

`count` olayın kaç kez gerçekleştiğini, `firstSeconds` ise başlangıçtan itibaren ilk gerçekleşme zamanını saniye cinsinden verir. Son üç kimlik ayardır: `count` değeri ayarın kaç çizimi değiştirdiğini değil, kaç kez çözüldüğünü söyler. Hiçbir şey kaydedilmediyse liste boştur. Uygulama bir grafik kütüphanesi yüklemediğinde ve eski derlemelerin raporlarında `graphics` yoktur.

## Listeler, kapsam ve kısaltma

- `missing.functions[]`: `library` null olabilir. `calls`, eksik fonksiyona ulaşan çağrıları sayar. İlki genellikle çalıştırmayı bitirir, bu yüzden 1 yaygındır; bu uygulanmamış her şeyin listesi değildir.
- `coverage.shaders` true olduğunda `shaders.compiled` ve `failed`, önbellek isabetleri hariç derlemeleri sayar. `missing-metadata-gpu.json` dosyasında isteğe bağlı `cacheHits`, `compileMs` ve `slowCompiles` alanları olmasa da özet `Shaders: 0 compiled, 0 failures` gösterir. Kapsam false olduğunda her iki sayı sıfır yer tutucudur ve özet `Shaders: compilation data was not collected` der.
- `shaders.unsupported[]` içinde `encoding`, `opcode` (ad) ve `modifiers` vardır; başarısızlık tek bir guest komutuna sabitlenemediğinde her biri null'dır. Bilinmeyen bir sayısal opcode, null bir `opcode` ile numarasını `opcodeValue` içinde korur.
- `shaders.imageFormats[]` ve `descriptors[]` içinde `status` (`accepted`, `rejected` veya `unknown`), `usage` ve `count` vardır. `count` pikselleri değil, denetimleri sayar. Kabul edilmiş olmak her kullanımın çalıştığını kanıtlamaz.
  - İmaj biçimi `usage`: `sampled`, `storage`, `color-target`, `depth-target`, `transfer`, `other`.
  - Tanımlayıcı (descriptor) `usage` erişimdir: `read`, `write`, `atomic`, `other`.
- `coverage`, çalışma zamanının bu çalıştırma için hangi bölümleri topladığını söyler. Bir liste, hiçbir şey olmadığı için ya da bu derleme onu toplamadığı için boş olabilir. Bir bölümün kapsamı kapalıyken, boş listesini "eksik bir şey yok" olarak okumayın.
- `truncated`, sınırlandırılmış her listeden atılan girdileri sayar; böylece sınırlandırılmış bir liste hiçbir zaman eksiksiz görünmez.

Listeler sayıya göre azalan sıradadır. `missing.functions` ve `shaders.unsupported` en fazla 200, `imageFormats` ve `descriptors` en fazla 100 girdi içerir. Dizeler 300 karakterle sınırlıdır. UTF-8 dosyası en fazla 65.536 bayt olabilir. Sınır aşılırsa çalışma zamanı en çok girdisi olan listenin son girdisini kaldırıp o listenin `truncated` sayacını artırır. Bu işlem rapor sığana kadar tekrarlanır. Boş listelerle bile sığmazsa rapor yazılmaz.

## Gizlilik

Yalnızca bilinen, yapılandırılmış değerler kopyalanır. Çalışma zamanının kefil olamayacağı serbest biçimli metin dışarıda bırakılır (null). Dosya kullanıcı adları, ev yolları, ana bilgisayar adları, IP ya da MAC adresleri, seri numaraları, hesap kimlikleri, kayıt verisi ya da ekran görüntüsü içermez. Yollar AnyPS5 kaynak ağacına görelidir.
