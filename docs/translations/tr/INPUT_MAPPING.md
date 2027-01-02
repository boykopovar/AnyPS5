# Kumanda, klavye ve fare girdisi

AnyPS5, yerleşik klavye ve fare bağlamalarının yanı sıra SDL ile eşlenmiş oyun kumandalarını kabul eder. Aynı anda en fazla 4 kumanda desteklenir. Varsayılan olarak kumandalar algılanma sırasıyla 1 ile 4 arasındaki oyuncu yuvalarına atanır (`libSceUserService` kullanıcıları). Yalnızca Oyuncu 1'in girdisi klavye ve fareyle birleştirilir. Seri numarasına göre yuva ayırmak için [kararlı oyuncu atamasına](#kararlı-oyuncu-ataması) bakın. SDL'nin tanıdığı Xbox tarzı kumandalar ve PlayStation kumandaları standart PS düğme yerleşimini kullanır; çubuklar ve analog tetikler olduğu gibi aktarılır ve kumandalar oyun çalışırken dinamik olarak takılıp çıkarılabilir. AnyPS5, hiçbir yapılandırma dosyası yokken yerleşik girdi bağlamalarını kullanır. Girdi bağlamalarını değiştirmek için, oluşturulan oyun çalıştırılabilir dosyasının yanında `anyps5-input.ini` oluşturun. Başka bir yoldaki dosyayı kullanmak için `ANYPS5_INPUT_CONFIG` ayarlayın. Hem oyun dizini hem de bu yol `ü` veya `日本` gibi her türlü karakteri içerebilir. `ANYPS5_PAD_PORT0_STATE=controller` ile klavye ve fare girdisi oyuna yalnızca Oyuncu 1'e bir kumanda bağlıyken ulaşır; bkz. [Kumanda bağlantısı ve kullanıcı 0](USAGE.md#kumanda-bağlantısı-ve-kullanıcı-0).

Xbox yerleşimli bir kumanda için A/B/X/Y düğmeleri Cross/Circle/Square/Triangle'a, LB/RB düğmeleri L1/R1'e ve LT/RT düğmeleri analog L2/R2'ye eşlenir. Start, Options'a eşlenir. Yön tuşu (D-pad) ve çubuğa basma düğmeleri desteklenir. Bir PlayStation kumandasında dokunmatik yüzey tıklamaları ve dokunmatik yüzeydeki en fazla iki parmağın konumları iletilir. Diğer kumandalarda View (Back), dokunmatik yüzeye tam ortasından basar; Create veya Share, SDL'nin dokunmatik yüzey düğmesini bildirmediği bir PlayStation kumandasında, örneğin Linux'un `/dev/hidraw` aygıtına erişmeden sürdüğü bir kumandada, aynısını yapar.

Klavye, fare, tekerlek ve kısayol tuşu bağlamaları `Action = Type:Value` biçimini kullanır. Eylem adlarında büyük/küçük harf önemsizdir. `#` veya `;` bir yorum başlatır. Bir eylem için ilk satır yerleşik bağlamalarının yerini alır; aynı eylem için sonraki satırlar alternatif girdiler ekler. Aynı eylem için yinelenen girdiler yok sayılır. Dosyada atlanan eylemler yerleşik bağlamalarını korur. BOM'lu ya da BOM'suz UTF-8 dosyaları desteklenir.

Desteklenen girdi kaynakları şunlardır:

- `KEY:Return`, `KEY:Space` veya SDL'nin kabul ettiği başka bir tuş adı.
- `MOUSE:Left`, `MOUSE:Middle`, `MOUSE:Right`, `MOUSE:X1` veya `MOUSE:X2`.
- Kumanda düğmeleri için `WHEEL:Up`, `WHEEL:Down`, `WHEEL:Left` veya `WHEEL:Right`. `Left` ve `Right` yatay kaydırma adımlarıdır, örneğin yana eğilen bir tekerleğin yan tıklamaları; hiçbir eylem bunları varsayılan olarak kullanmaz.
- Yalnızca emülatör eylemleri için `PAD:Button` veya `PAD:Button+Button+...`: hepsi aynı anda basılı tutulan kumanda düğmelerinden oluşan bir akor. Düğme adları `Cross`, `Circle`, `Triangle`, `Square`, `L1`, `R1`, `L2`, `R2`, `L3`, `R3`, `Options`, `Up`, `Right`, `Down`, `Left` ve `TouchPad`'dir. Akor, son düğmesi aşağı indiğinde bir kez tetiklenir ve düğmeler yine oyuna ulaşır. `PAD:`, `ToggleFullscreen`, `ToggleBorderless`, `TogglePerformanceOverlay`, `Screenshot`, `ShowPadStatus`, `VolumeUp`, `VolumeDown`, `ToggleMute` ve `ReloadInputMapping` için kabul edilir; diğer eylemler onu reddeder. Örnek: `ToggleFullscreen = PAD:Options+R1`.

Bir oyun fareyi açmışken (`sceMouseOpen`) ve pencere odaktayken AnyPS5, ana bilgisayar imlecini gizler ve yakalar; böylece oyunun kendi imleci tek imleç olur; yakalama, pencere odağı kaybettiğinde ya da fare-çubuk geçişi (`ToggleMouse`) açık olduğunda biter. Oyun fareye sahipken fare tıklamaları ve tekerlek, kumanda bağlamaları yerine oyuna gider. `ToggleMouse`'u tuşuyla (varsayılan olarak F7) açmak, kapatılana kadar fareyi tamamen kumandaya devreder: hareket çubuğu oynatır, tıklamalar ve tekerlek kumanda bağlamalarına basar; oyunun faresi ise hiçbir hareket, tıklama ya da tekerlek dönüşü bildirmez. Fareyi açan ama oyun sırasında yok sayan bir oyun bu şekilde oynanabilir. Fare hareketi, pencerenin sunulan imajından oyunun ekran çözünürlüğüne ölçeklenerek oyuna ulaşır; böylece oyunun imleci ana bilgisayar imlecinin gideceği kadar hareket eder.

Pencere kısayol tuşları (`ToggleFullscreen`, `ToggleBorderless`, `TogglePerformanceOverlay`, `Screenshot`, `ShowPadStatus`, `VolumeDown`, `VolumeUp` ve `ToggleMute`) klavye tuşlarını ve `PAD:` akorlarını kabul eder. Kısayol tetiklendiğinde akordaki düğmeler yine oyuna ulaşır. Bir kısayola ve başka bir eyleme bağlanmış bir tuş, diğer her eylemde olduğu gibi ikisini de tetikler; yukarıdaki eylemlerin yerleşik tuşları hiçbirini paylaşmaz.

Linux'ta bir PlayStation kumandasının dokunmatik yüzeyi, ışık çubuğu ve tetik efektleri, `/dev/hidraw` aygıtına okuma ve yazma erişimi ister. Steam'in kurduğu udev kuralları bu erişimi verir.

Oyun kumandası bağlamaları otomatik olarak etkinleştirilir. Klavye ve fare geçersiz kılmaları, [kumanda düğmesi yeniden eşlemeden](#kumanda-düğmesi-yeniden-eşleme) bağımsız olarak uygulanır.

Desteklenen eylemler `Cross`, `Circle`, `Triangle`, `Square`, `L1`, `R1`, `L2`, `R2`, `L3`, `R3`, `Options`, `Up`, `Right`, `Down`, `Left`, `LeftStickLeft`, `LeftStickRight`, `LeftStickUp`, `LeftStickDown`, `RightStickLeft`, `RightStickRight`, `RightStickUp`, `RightStickDown`, `TouchLeft`, `TouchRight`, `StickModifier`, `Shake`, `ToggleMouse`, `ToggleFullscreen` (F11), `ToggleBorderless` (F2, [USAGE](USAGE.md) belgesinde açıklandığı gibi normal ve kenarlıksız pencere arasında geçiş yapar), `TogglePerformanceOverlay` (F10, [performans katmanı](USAGE.md#performans-katmanı-overlay)), `Screenshot` (F12, bir sonraki görüntülenen kareyi [ekran görüntüleri](USAGE.md#ekran-görüntüleri) bölümünde açıklandığı gibi kaydeder) ve `ShowPadStatus`'tür (F9, [kumanda durum panelini](USAGE.md#kumanda-durum-paneli) birkaç saniye gösterir). `ToggleFullscreen`, `ToggleBorderless`, `TogglePerformanceOverlay`, `Screenshot` ve `ShowPadStatus` ayrıca `PAD:` akorlarını kabul eder.

### SDL kumanda algılama ve düzeni

SDL bir joystick görüyor ama oyun `NO CONTROLLER` gösteriyorsa ya da yön tuşu veya düğmeler yanlış girdi bildiriyorsa, kumandanın GUID'si ve işletim sistemi için bir SDL2 eşlemesi sağlayın. USB ve Bluetooth farklı eşlemeler kullanabilir. [SDL GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) sayfasından `gamecontrollerdb.txt` dosyasını indirin ya da SDL2'nin `controllermap` aracındaki eşleme satırını, `platform:` alanı dahil, düz bir metin dosyasına kaydedin.

`gamecontrollerdb.txt` dönüştürülmüş oyunun yanındayken oyunu o dizinden başlatın. Windows'ta ayar, aynı PowerShell oturumundan başlatılan programlara, oturum kapanana kadar uygulanır.

```powershell
$env:SDL_GAMECONTROLLERCONFIG_FILE = (Resolve-Path -LiteralPath '.\gamecontrollerdb.txt').Path
.\app.exe
```

Linux'ta değişkeni oyun işlemi için ayarlayın.

```sh
SDL_GAMECONTROLLERCONFIG_FILE="$PWD/gamecontrollerdb.txt" ./app.elf
```

[Kumanda durum panelini](USAGE.md#kumanda-durum-paneli) denetlemek için F9'a basın. SDL dosyayı açılışta yükler. Eşleşen bir dosya girdisi SDL'nin yerleşik eşlemesinin yerini alır ve doğrudan `SDL_GAMECONTROLLERCONFIG` içinde ayarlanan bir eşleme dosyadan önceliklidir. `anyps5-input.ini` içindeki `SDLButton:` girdileri sonra ortaya çıkan SDL düğmelerini PlayStation düğmelerine atar.

### Kumanda düğmesi yeniden eşleme

Bir SDL kumanda düğmesini bir PlayStation düğmesine atamak için `SDLButton:button = Button` kullanın. Örneğin bu, Cross ile Circle'ı değiştirir, ardından Back düğmesini devre dışı bırakır.

```ini
SDLButton:a = Circle
SDLButton:b = Cross
SDLButton:back = None
```

Her SDL düğmesi dosyada bir kez görünebilir. Atlanan bir düğme varsayılanını ya da paylaşılan dosyadaki atamasını korur. Bu geçersiz kılmalar tüm kumanda yuvalarına uygulanır. SDL düğme adlarında büyük/küçük harf önemsizdir ve aygıta bağlı olarak `a`, `b`, `x`, `y`, `back`, `start`, `leftshoulder`, `rightshoulder`, `leftstick`, `rightstick`, `dpup`, `dpdown`, `dpleft`, `dpright`, `guide`, `misc1`, `paddle1` ile `paddle4` arası ve `touchpad` adlarını içerir. Hedef, `PAD:` akorlarıyla aynı düğme adlarını, ayrıca `TouchLeft`, `TouchRight` ve `None` kabul eder. Bir düğmeyi `L2` veya `R2`'ye eşlemek, tam bir tetik basışı üretir. `PAD:` kısayolları, ortaya çıkan PlayStation düğme atamalarını izler.

`TouchLeft` ve `TouchRight` ile kumanda düğmelerini dokunmatik yüzeyin sol ve sağ yarısına eşleyebilirsiniz. Oyun sol yarıyı Select, sağ yarıyı Start için kullanıyorsa şu satırları [oyun profiline](#oyun-başına-profiller) ekleyin. Bu satırlar Xbox kumandasındaki View ve Menu düğmelerinin varsayılan atamalarını değiştirir.

```ini
SDLButton:back = TouchLeft
SDLButton:start = TouchRight
```

Düğmeye bastığınızda ilgili yarının ortasına tıklanır. İki düğmeyi de basılı tutarsanız sağ yarıya öncelik verilir. Parmağınız fiziksel dokunmatik yüzeye değiyorsa oyun gerçek temas konumunu alır.

### Kumanda çubuğu ve tetik yeniden eşleme

Bir SDL kumanda eksenini atamak için `SDLAxis:axis = Destination` kullanın. Örneğin bu, sağ çubuğun dikey eksenini ters çevirir, ardından L2 ile R2'yi değiştirir.

```ini
SDLAxis:righty = -RightStickY
SDLAxis:lefttrigger = R2
SDLAxis:righttrigger = L2
```

| SDL ekseni | Hedef |
| --- | --- |
| `leftx`, `lefty`, `rightx`, `righty` | `LeftStickX`, `LeftStickY`, `RightStickX`, `RightStickY` ya da `None`. Baştaki `-` çubuk eksenini ters çevirir. |
| `lefttrigger`, `righttrigger` | `SDLButton:` ile aynı düğme adları ya da `None`. `L2` ve `R2` analog değeri korur. Diğer düğmeler yarı yoldan itibaren basılır. |

Çubukları değiştirmek için dört çubuk ekseninin tümünü atayın. Birden çok SDL ekseni aynı hedefi paylaşırsa sapması en büyük olan geçerli olur. `LeftStickDeadzone` ve `RightStickDeadzone`, ortaya çıkan PlayStation çubuklarına uygulanır. Her SDL ekseni dosyada bir kez görünebilir. Atlanan bir eksen varsayılanını ya da paylaşılan dosyadaki atamasını korur. Bu geçersiz kılmalar tüm kumanda yuvalarına uygulanır ve adlarda büyük/küçük harf önemsizdir.

Tek bir kumanda yuvasını özelleştirmek için ilk iki noktadan sonra `P1` ile `P4` kullanın. Bu ayarlar, [seri numarası ayırmaları](#kararlı-oyuncu-ataması) dahil, atanan oyuncu yuvasını izler. Yuvaya özel bir atama, tüm yuvalar için yapılan atamadan önceliklidir. Bir oyun profili, aynı kapsamdaki paylaşılan dosya atamasının yerini alabilir.

Eski derlemeler bu oyuncu kapsamlı girdileri reddeder. Geri dönmeden önce paylaşılan INI dosyasının ve etkin oyun profillerinin uyumlu kopyalarını geri yükleyin ya da bu dosyalardan oyuncu kapsamlı düğme ve eksen girdilerini kaldırın.

```ini
SDLButton:a = Cross
SDLButton:P2:a = Circle
SDLAxis:P2:righty = -RightStickY
```

### Eşlemeyi yeniden yükleme

`ReloadInputMapping` (varsayılan olarak F1), oyun çalışmaya devam ederken `anyps5-input.ini` dosyasını ve oyunun profilini yeniden okur; böylece bir değişikliği oyunu yeniden başlatmadan deneyebilirsiniz. Yeni dosya, hiçbir şey değişmeden önce tamamen okunur: bir hatası varsa önceki eşleme etkin kalır ve günlük dosyayı, satırı ve nedeni adlandırır. Başarılı bir yeniden yükleme, tüm eşlemenin yerini bir kerede alır.

Dosya ya da oyunun profili değiştiğinde otomatik olarak yeniden yüklemek için `ANYPS5_INPUT_WATCH=1` ayarlayın. AnyPS5, değiştirilme zamanını ve boyutunu bir arka plan iş parçacığında yaklaşık saniyede bir denetler ve yalnızca bir değişiklik bir denetim boyunca aynı kaldıktan sonra yeniden yükler; böylece hâlâ kaydedilmekte olan bir dosya yarım okunmaz. Seçenek varsayılan olarak kapalıdır.

`ShowPadStatus`'e ve başka bir eyleme bağlanmış bir tuş, diğer her eylemde olduğu gibi ikisini de tetikler. F9, `ShowPadStatus`'ün yerleşik tuşudur: `Screenshot`'ı, `TogglePerformanceOverlay`'i ya da başka bir eylemi F9'a taşıdıysanız, `ShowPadStatus`'ü de kullanmadığınız bir tuşa bağlayın; aksi halde her basış kumanda durum panelini de gösterir. [Web yapılandırıcı](#web-yapılandırıcı), iki eylemin paylaştığı bir tuş için uyarır.

Üç eylem daha ana bilgisayarın çıkış ses düzeyini kontrol eder: `VolumeDown` (F5), `VolumeUp` (F6) ve `ToggleMute` (F8); [ana bilgisayar ses düzeyi ve sessize alma](USAGE.md#ana-bilgisayar-ses-düzeyi-ve-sessize-alma) bölümünde açıklanmıştır. Bunlar da `PAD:` akorlarını kabul eder.

### Varsayılan bağlamalar

Paylaşılan dosya veya geçerli uygulamanın [profili](#oyun-başına-profiller) bir eylemi değiştirmedikçe yerleşik bağlamalar geçerlidir.

| Eylem | Klavye ve fare |
|--------|--------------------|
| `Cross` | Return, Space |
| `Circle` | C |
| `Triangle` | I |
| `Square` | Sol fare düğmesi |
| `L1` | Q |
| `R1` | E, Sol Alt, Sağ Alt |
| `L2` | R, Fare düğmesi 4 (X1) |
| `R2` | Sağ fare düğmesi |
| `L3` | Sol Shift, Sağ Shift |
| `R3` | Sol Ctrl, Sağ Ctrl |
| `Options` | Escape |
| `Up`, `Right`, `Down`, `Left` | Ok tuşları; fare tekerleği de `Up` (tekerlek yukarı) ve `Down` (tekerlek aşağı) düğmelerine basar |
| `LeftStickLeft`, `LeftStickRight`, `LeftStickUp`, `LeftStickDown` | A, D, W, S |
| `RightStickLeft`, `RightStickRight`, `RightStickUp`, `RightStickDown` | F, H, T, G |
| `TouchLeft`, `TouchRight` | Backspace, Tab |
| `Shake` | X (basılı tutulduğu sürece sallanan bir ivme ve açısal hız bildirir) |
| `ToggleMouse` | Orta fare düğmesi, F7 |
| `ToggleFullscreen` | F11 |
| `ToggleBorderless` | F2 |
| `TogglePerformanceOverlay` | F10 |
| `Screenshot` | F12 |
| `ShowPadStatus` | F9 |
| `VolumeDown` | F5 |
| `VolumeUp` | F6 |
| `ToggleMute` | F8 |
| `ReloadInputMapping` | F1 |

Bu örnekte Cross için V veya Space, sol çubuk için U (yukarı), J (sol), K (aşağı) ve L (sağ), Square ve R2 için fare düğmeleri kullanılır. `ToggleMouse` yalnızca orta fare düğmesiyle çalışır (bu satır F7'nin yerini alır). Diğer tüm yerleşik bağlamalar korunur.

```ini
Cross = KEY:V
Cross = KEY:Space
LeftStickLeft = KEY:J
LeftStickRight = KEY:L
LeftStickUp = KEY:U
LeftStickDown = KEY:K
Square = MOUSE:Left
R2 = MOUSE:Right
ToggleMouse = MOUSE:Middle
```

Aynı dosya, her biri en fazla bir kez ve `Setting = Value` biçiminde şu ayarları da kabul eder:

| Ayar | Değer | Varsayılan |
|---------|-------|---------|
| `LeftStickDeadzone`, `RightStickDeadzone` | Kumanda çubuğunun hareketinin, merkezde okunan, 0 ile 90 arasında tam sayı yüzdesi. Bunun dışında hareket yeniden ölçeklenir, böylece çubuk yine tam aralığına ulaşır. Klavye ve fare çubuk bağlamaları etkilenmez. | `0` |
| `LeftStickSaturation`, `RightStickSaturation` | Tam sapma için gereken, ölü bölgesinin ötesindeki kumanda çubuğu aralığının 50 ile 100 arasındaki yüzdesi. Örneğin 80, çubuğun o aralığın %80'inden sonra tam sapmaya ulaşmasını sağlar. Kumanda ekseni yeniden eşlemesinden sonra uygulanır. | `100` |
| `MouseSensitivity` | 0'dan büyük ve en fazla 10 olan sayı. 1'de, fareyi saniyede 3000 sayım hareket ettirmek çubuğu tamamen yatırır; 1600 DPI'da saniyede yaklaşık 5 cm; daha büyük bir sayı daha az hareket gerektirir. | `1` |
| `MouseStickTarget` | `Left` veya `Right`. `ToggleMouse` etkinken hangi analog çubuğun fare hareketiyle kontrol edileceğini seçer. | `Right` |
| `MouseVerticalScale` | Dikey fare hızını çarpan, 0,1 ile 10 arasında bir sayı; dönmekten daha yavaş ya da daha hızlı eğilen (pitch) oyunlar için. | `1` |
| `MouseCurve` | 0,2 ile 5 arasında bir sayı, yanıt üssü. 1'in üstü düşük hızda daha ince kontrol verir; 1'in altı büyük eğimlere daha erken ulaşır. | `1` |
| `MouseDeadzoneOffset` | 0 ile 0,9 arasında bir sayı; herhangi bir hareketin ürettiği, tam eğimin kesri olarak en küçük eğim. Oyunun kendi ölü bölgesinin hemen üstüne ayarlayın: yavaş hareket kamerayı oynatmıyorsa artırın, küçük hareketler sıçrıyorsa azaltın. | `0.2` |
| `MouseMaxSpeed` | 0,1 ile 10 arasında bir sayı; izlenen en yüksek hız, tam eğim hızının katı olarak. 1'in üstünde, hızlı bir savuruş, fare durduktan sonra çubuğu biraz daha uzun süre tam eğimde tutar. | `1` |
| `MouseSmoothingMs` | Milisaniye cinsinden yumuşatma zaman sabiti, 0 ile 500 arası. Raporlama hızı ölçülebiliyorsa pozitif bir değer en az üç rapor aralığına çıkarılır. Bu otomatik alt sınır en çok 30 ms olur. 0 yumuşatmayı kapatır. | `10` |
| `MouseDecayMs` | 1 ile 1000 arasında bir sayı; hareketsiz geçen, ardından çubuğun ortalandığı milisaniye. | `30` |
| `StickModifierScale` | 0,05 ile 1 arasında bir sayı; bir `StickModifier` bağlaması basılıyken klavye çubuk bağlamalarının eğimi. | `0.5` |
| `KeyboardRampMs` | 0 ile 2000 arasında bir sayı; bir klavye çubuk bağlamasının çubuğu merkezden tam eğime taşıması için gereken milisaniye. 0 hemen yatırır. | `0` |
| `TriggerRampMs` | 0 ile 2000 arasında bir sayı; `L2` veya `R2`'ye bağlı bir tuşun ya da fare düğmesinin tetiği 0'dan tama basması için gereken milisaniye. 0 onu hemen tamamen basar. | `0` |
| `TurboRateHz` | `TURBO` bağlamasının saniyedeki darbe sayısı, 1 ile 30 arasında tam sayı. Bkz. [Turbo düğmeleri](#turbo-düğmeleri). | `10` |
| `ToggleActions` | Virgülle ayrılmış kumanda düğmeleri (`Cross`, `Circle`, `Triangle`, `Square`, `L1`, `R1`, `L2`, `R2`, `L3`, `R3`, `Options`, `Up`, `Right`, `Down`, `Left`); her biri ona bağlı tuşlar ve fare düğmeleriyle açılıp kapatılır. Çubuk yönleri ve emülatör eylemleri reddedilir. Bkz. [Geçişli düğmeler](#geçişli-düğmeler). | yok |

```ini
LeftStickDeadzone = 12
RightStickDeadzone = 8
MouseSensitivity = 2.5
```

## Kumanda zaman çizelgeleri

[Test çalıştırmaları için kumanda girdisi](USAGE.md#test-çalıştırmaları-için-kumanda-girdisi) bölümünde açıklandığı gibi `APS5_PAD_INPUT_FILE` ayarlayın, ardından uygulama kumandasını okumaya başladıktan sonra tam bir düğme dizisini kuyruğa alın. `menu.json` gibi bir JSON dosyası kaydedin:

```json
{"version":1,"events":[{"at_ms":200,"hold_ms":300,"buttons":["cross","r1"]},{"at_ms":1000,"hold_ms":300,"buttons":["down"]}]}
```

```sh
python3 tools/pad_timeline.py menu.json /tmp/anyps5-pad --repeat 3 --gap-ms 500
```

Olaylar, uygulama yeni komutu ilk gördüğü anda başlayan süreye göre zamanlanır. `pad_input.py` düğme adlarını kullanın. Aynı olaydaki farklı düğmelere birlikte basılır. Boş liste veya `["release"]` hiçbir düğmeye basmaz. Her ad yalnızca bir kez kullanılabilir ve `release` tek başına olmalıdır. `left_stick` ve `right_stick` konumlarını 0 ile 255 arasında `[x, y]` olarak belirtin (merkez 128). Tek çubuk belirtilirse diğeri ortalanır. İkisi de belirtilmezse iki fiziksel konum da korunur. Örneğin `{"at_ms":0,"hold_ms":400,"buttons":[],"left_stick":[255,128]}` sol çubuğu sağa iter ve sağ çubuğu ortalar. Olaylar sıralı olmalı, çakışmamalı, 1–5000 ms sürmeli ve bir saat içinde bitmelidir. Her tekrar son olayın bitiş süresi artı `--gap-ms` (varsayılan 200 ms) kadar ilerler. İlk olay 100 ms’de başlayıp sonuncu 900 ms’de biterse 200 ms arayla sonraki ilk olay 1200 ms’de başlar. Tekrarlar dahil dizi bir saat içinde bitmeli, en fazla 4096 olay içermeli ve 64 KiB içine sığmalıdır. Araç tüm diziyi doğruladıktan sonra komut dosyasını atomik olarak değiştirir.

Çalışma zamanı her kumanda okumasında otomatik bırakmalar dahil zamanlanmış olayları işler. Yeni darbe veya zaman çizelgesi kalan dizinin yerini alır. Fiziksel düğmeler eklenen girdiye katılır. İlk okumadan önce dosyada bulunan komutlar yok sayılır. Bu zamanlama gerçek zamana dayanır, kare sürelerini veya oyun durumunu yeniden oluşturmaz. `scePadRead`, önceki çağrıdan beri komut dosyasından gelen her basma ve bırakmayı eskiden yeniye ayrı örnekler olarak döndürür. Yeni komutla değiştirilen darbelerin ve dizilerin önceki değişiklikleri de dahildir. İstenenden fazla örnek varsa en eskileri atılır. Bekleyen fiziksel girdiler de varsa iki kaynak zaman sırasına göre birleştirilir. Her örnek o andaki iki durumu içerir. Sığmayan değişiklikler bir sonraki çağrıya kadar tamponda kalır ve aynı kuralla en eskileri atılır. Sistem iletişim kutusu veya IME girdiyi yakalamaya başladığında bekleyen fiziksel örnekler atılır. Bekleyen ek girdiler yakalanmış ve düğmesiz olarak döner. `scePadReadState` ve çağrı başına tek örnek okuyan uygulamalar yalnızca o anki durumu görür. Aradaki olayları kaçırmamak için basma ve bekleme sürelerini okuma döngüsüne göre ayarlayın.

### Otomatik çalıştırmalar

`tools/title_run.py`, zaman çizelgesini ancak `after_s` süresi geçip 0 numaralı kumanda portundan yeni bir kayıt örneği geldikten sonra kuyruğa alır. Böylece ilk okumada komut eski sayılıp atılmaz. Betikli girdide `APS5_PAD_RECORD` boşsa veya yoksa iz dizininde `pad-record.txt` kullanılır. Diğer değerler korunur. Göreli yollar uygulamanın çalışma dizinine göredir. Isınma ve kayıt ayrı ayrı yeni örnek bekler. İşlem hazır olmadan sonlanırsa `pad_queued_s` null kalır.

## Kumanda girdisini kaydetme ve yeniden oynatma

Siz oynarken bir oyunun kumanda port 0'dan okuduğunu kaydetmek için `APS5_PAD_RECORD` değerini bir dosya yoluna ayarlayın: hangi aygıt üretmiş olursa olsun, düğmelerinin, çubuklarının ve analog tetiklerinin her değişikliği, oyunun ilk kumanda okumasından itibaren milisaniye olarak zamanlanmış. Aynı durumları, o çalıştırmanın ilk okumasından itibaren aynı zamanlarda, hiçbir aygıt olmadan geri beslemek için sonraki bir çalıştırmada `APS5_PAD_REPLAY` değerini o dosyaya ayarlayın. Yeniden oynatma, port 0'ın düğmelerinin, çubuklarının ve analog tetiklerinin yerini normal okumalarda alır; son kaydedilen değişiklikten sonra son durumu korur. Sistem iletişim kutusu veya IME girdiyi yakaladığında uygulama yakalanan durumu alır. Oynatma süresi ilerlemeye devam eder. Yazılamayan bir kayıt yolu ya da okunamayan veya aşağıdaki biçimde olmayan bir yeniden oynatma dosyası, oyunu ilk kumanda okumasında değişkeni adlandıran bir hatayla durdurur.

```sh
APS5_PAD_RECORD=/tmp/fight.txt ./app.elf
APS5_PAD_REPLAY=/tmp/fight.txt APS5_NO_PAD_INPUT=1 ./app.elf
```

Dosya `APS5_PAD_RECORDING 1` satırıyla başlar, ardından değişiklik başına bir satır gelir: milisaniye cinsinden zaman, onaltılık düğmeler (`pad_input.py` değerleri), sol ve sağ çubuk x ile y ve L2 ile R2, her biri 0 ile 255 arası. Yeniden oynatma, oyunun karelerini değil, kaydedilen zamanları izler: daha yavaş yüklenen ya da başka bir kare hızında çalışan bir çalıştırma ya da farklı rastgele sayılar çeken bir oyun, kaydedilen oturumdan sapar; bu yüzden çalıştırmaları saniyeye göre değil, sahneye göre karşılaştırın.

## Kumanda titreşim gücü

Titreşim, girdi eşleme dosyasının parçası değildir. Bir kumandanın titreşiminin ana bilgisayar tarafındaki gücü, [Kumanda titreşim gücü](USAGE.md#kumanda-titreşim-gücü) bölümünde açıklanan `ANYPS5_RUMBLE` ile ayarlanır; `0` onu bağlı her kumanda için kapatır. Titreşim ayrıca, `ANYPS5_RUMBLE_ON_FOCUS_LOSS=0` ayarlanmadıkça pencere odakta değilken duraklar; bkz. [Pencere odakta değilken titreşim](USAGE.md#pencere-odakta-değilken-titreşim).

Oyuncuların kumandalarını birbirinden ayıran tanımlama darbesi, [Kumanda tanımlama darbesi](USAGE.md#kumanda-tanımlama-darbesi) bölümünde açıklanan `ANYPS5_PAD_IDENTIFY` ile ayarlanır.

## Kararlı oyuncu ataması

Varsayılan olarak bağlı kumandalar, SDL'nin keşif sırasına göre ilk boş oyuncu yuvasını doldurur. Bir kumandayı yeniden bağlandıktan ya da yeniden başlattıktan sonra aynı oyuncuda tutmak için, `ANYPS5_PAD_PLAYER_1_SERIAL` ile `ANYPS5_PAD_PLAYER_4_SERIAL` arasındaki değişkenleri her oyuncu için tam SDL seri numarasına ayarlayın. Bunu yapılandırırken seri numaralarını bağlantı günlüğüne eklemek için `ANYPS5_PAD_LOG_CONTROLLER_SERIAL=1` ayarlayın; seri numarası günlüğü varsayılan olarak kapalıdır. SDL her kumanda ya da arka uç için bir seri numarası sunmayabilir. Bu kumandalar ve seri numarası yapılandırılmamış kumandalar, ayrılmamış ilk boş oyuncu yuvasını kullanır. Yapılandırılmış bir yuva, kumandasının bağlantısı kesilmişken de ayrılmış kalır; böylece diğer kumandalar o oyuncunun yerini almaz. Aynı seri numarasını birden fazla oyuncuya atamak, açılışı bir hatayla durdurur.

Örneğin iki kumandayı bağlamak ve diğer oyuncu yuvalarını otomatik bırakmak için:

```sh
ANYPS5_PAD_PLAYER_1_SERIAL=ABC123 ANYPS5_PAD_PLAYER_2_SERIAL=XYZ789 ./app.elf
```

Bir kumanda başka bir aktarım yoluyla bağlandığında ya da farklı bir SDL arka ucu tarafından sunulduğunda seri numaraları farklı olabilir. Geçerli ana bilgisayarın bildirdiği tam değer için bağlantı günlüğüne bakın.

## Analog klavye girdisi

`StickModifier`'ın yerleşik bir bağlaması yoktur. Ona bağlı bir tuş ya da fare düğmesi basılıyken, klavye çubuk bağlamaları çubuğu tamamen değil, yürüme ya da ince nişan için aralığının `StickModifierScale` kadarı eğer. Kumanda çubukları ve fare çubuğu etkilenmez ve zıt tuşlar yine birbirini iptal eder.

```ini
StickModifier = KEY:Z
StickModifierScale = 0.4
```

`KeyboardRampMs` 0'ın üzerindeyken, klavye çubuk bağlamaları çubuğu eğimlerine sıçramak yerine sabit bir hızla doğru hareket ettirir ve tuşlar bırakıldığında aynı şekilde merkeze geri getirir. Birlikte basılan zıt tuşlar çubuğu aynı hızla merkeze taşır.

`TriggerRampMs` 0'ın üzerindeyken, `L2` veya `R2`'ye bağlı bir tuş ya da fare düğmesi analog tetiğe kademeli olarak basar ve aynı şekilde bırakır; yarış oyunlarında gaz ve fren için. Basılı bir kumanda tetiği yavaşlatılmaz ve iki değerin büyüğü iletilir.

## Geçişli düğmeler

`ToggleActions` içinde listelenen bir kumanda düğmesi, basılı tutulmak yerine mandallanır: ona bağlı bir tuşun ya da fare düğmesinin ilk basışı düğmeye basar ve tuş ya da fare düğmesi bırakıldıktan sonra düğme basılı kalır. Sonraki basış onu bırakır. Aynı eyleme bağlı her tuş ve fare düğmesi bu tek durumu paylaşır, bu yüzden herhangi birine basmak onu değiştirir. Listelenmeyen düğmeler normal davranışı korur: tuş basılıyken basılı. Odağı kaybetmek her geçişli düğmeyi bırakır.

Fare tekerleği bağlamaları geçişli değildir; eskisi gibi düğmeye kısa bir an basmaya devam ederler.

```ini
ToggleActions = R2, L1
R2 = KEY:Z
```

Burada Z ilk basışta R2'ye basar, ikincide bırakır ve Q (varsayılan olarak L1'e bağlı) L1 için aynısını yapar. Bağlaması olmayan listelenmiş bir eylem yok sayılır. `ToggleActions` ayarlayan oyun başına bir profil, paylaşılan dosyadaki listenin yerini alır; boş bir değer ya da bilinmeyen bir eylem hatadır.

## Turbo düğmeleri

`TURBO KEY:V` veya `TURBO MOUSE:Right` tuş basılıyken her dönemin ilk yarısında kumanda düğmesine basar ve ikinci yarısında bırakır. Her basış açık evreden başlar. `TurboRateHz` saniyede 1 ile 30 arasında tam sayı olmalıdır. Varsayılan değer 10’dur.

```ini
TurboRateHz = 8
Cross = TURBO KEY:V
```

`TURBO` yalnızca `Cross` veya `R2` gibi kumanda düğmelerinde çalışır. Diğer eylemler, fare tekerleği ve `PAD:` kaynakları geçersizdir. Darbeler yalnızca tuş basılıyken üretilir ve `ToggleActions` listesindeki düğmelerin durumunu değiştirmez. Odak kaybolunca tüm darbeler durur.

## Sallama (Shake)

`Shake` girdisi basılı tutulduğu sürece (varsayılan olarak X), kumanda ivmesini ve açısal hızını her 50 ms'de ileri geri sallanıyormuş gibi bildirir; oyuncudan kumandayı sallamasını isteyen oyunlar için. Aksi halde kumandanın kendi hareket sensörleri kullanılır.

## Oyun başına profiller

`anyps5-input.ini` yanında (ya da `ANYPS5_INPUT_CONFIG`'in adlandırdığı dosyanın yanında) `anyps5-input.<TITLEID>.ini` adlı bir dosya, çalışan oyunun o kimliği olduğunda, ondan sonra okunur; örneğin `anyps5-input.PPSA00001.ini`. `ANYPS5_INPUT_CONFIG` ayarlı değilse `anyps5-input.ini` oluşturmadan profili uygulamanın yanına koyabilirsiniz. Profil aynı biçime sahiptir ve yalnızca listelediği eylemleri, ayarları ve SDL kumanda düğmelerini geçersiz kılar. Diğer oyunlar onu okumaz. Bir oyun kimliği harf, rakam, `_` ve `-` içerebilir ve en fazla 32 karakter olabilir (`MaxTitleIdLength`). Daha uzun veya başka karakterler içeren kimlikler için profil seçilmez ve ileti kaydedilmez. Bir profildeki geçersiz satır, profilin dosyasını ve satır numarasını bildirir.

Bu profil, tek bir oyun için fare hassasiyetini düşürür ve Cross eylemini V tuşuna atar.

```ini
MouseSensitivity = 0.6
Cross = KEY:V
```

## Fare analog çubuk olarak

`ToggleMouse` (varsayılan olarak orta fare düğmesi ya da F7; orta düğmesi olmayan bir fare F7'yi kullanabilir), fareyi yakalar ve `MouseStickTarget`'in seçtiği analog çubuğu (varsayılan olarak `Right`) farenin ne kadar hızlı hareket ettiğine göre sürer. Yakalama ham göreli girdi kullanır, bu yüzden işletim sisteminde ayarlanan imleç hızı ve hızlanma uygulanmaz. Fareyi bırakmak için yeniden basın. Pencere odağı kaybettiğinde de yakalama biter ve basılı her tuş bırakılır.

Fareyi çubuk olarak kullanma durumu ve kullanılabilir bir `ToggleMouse` bağlaması geçişten sonra dört saniye gösterilir. Odak kaybı fareyi serbest bırakırsa uygulama yeniden odaklandığında bildirim tekrar görünür. Fareyi yeniden yakalamak için gösterilen tuşa basın.

Çubuk, farenin hareket ettiği yöne ve ne kadar hızlı hareket ederse o kadar öteye eğilir. Hız, güncellemeler arasındaki süre boyunca saniyedeki sayım cinsinden ölçülür, bu yüzden aynı el hızı her kare hızında aynı eğimi verir. Herhangi bir hareket çubuğu en az `MouseDeadzoneOffset` kadar eğer, böylece yavaş hareket oyunun kendi ölü bölgesinde kaybolmaz. Fare durduğunda çubuk geri yumuşar ve son hareketten `MouseDecayMs` sonra ortalanır.

Sol analog çubuğu fare hareketiyle kontrol etmek için:

```ini
MouseStickTarget = Left
```

Örneğin küçük bir ölü bölgesi olan ve hızlı dönüşlere ihtiyaç duyan bir oyun için:

```ini
MouseSensitivity = 1.6
MouseDeadzoneOffset = 0.12
MouseCurve = 1.3
```

Önceki sürümler fareyi her 33 ms'de örnekliyor ve herhangi bir hareket için çubuğu en az yarıya kadar eğiyordu. `MouseDeadzoneOffset = 0.5`, `MouseSmoothingMs = 0` ve `MouseDecayMs = 33` bu davranışa yaklaşır.

Geçersiz bir satır, video çıkışı başladığında oyunu, dosyayı ve satır numarasını adlandıran bir hatayla durdurur. `ANYPS5_INPUT_CONFIG`'in adlandırdığı dosya yoksa ya da yapılandırma dosyası okunamıyorsa, oyun bir hatayla durur. `anyps5-input.ini` ve `ANYPS5_INPUT_CONFIG` olmadan yerleşik eşleme kullanılır.

## Web yapılandırıcı

[Girdi eşleyici](https://boykopovar.github.io/AnyPS5/input-mapper/), klavye, fare, tekerlek ve kumanda akoru bağlamalarını tarayıcıda düzenler. Alternatif bağlamaları, fiziksel tuş yakalamayı, aramayı, INI içe aktarmayı, önizlemeyi, kopyalamayı ve indirmeyi destekler. Eylem ya da grup adına, `F7` gibi tuş adına ya da `MOUSE:Left` gibi tam girdiye göre arayın. Girdi aramaları, yapılandırılmış bağlamaları ve geçersiz kılması olmayan eylemler için yerleşik bağlamaları içerir. Geçersiz içe aktarmalar geçerli yapılandırmayı korur. Geçersiz bağlamalar dışa aktarmayı engeller; yinelenen ve paylaşılan girdiler, korunan yerleşik bağlamalar dahil, uyarı üretir. Bir eylemin tüm bağlamalarını kaldırmak eylemi dışa aktarılan INI dosyasından çıkarır ve düzenleyicide yerleşik girdileri gösterir. Uygulama profilinde eksik olan eylemler önce paylaşılan dosyadaki, yoksa yerleşik bağlamaları kullanır. Web sürümü `main` dalını izler. Son sürümden sonra eklenen ayarlar daha yeni bir derleme gerektirir.

`ToggleFullscreen` gibi bir emülatör eylemi için bir bağlama ekleyin, girdi türü olarak `PAD`'i seçin ve bağlama değerinde bir ya da daha fazla kumanda düğmesi seçin. İçe aktarılmış bir `PAD:` bağlamasını düğmelerini düzenlemek için aynı şekilde açın.

Yapılandırma sayfasında, [oyun başına profili](#oyun-başına-profiller), örneğin `anyps5-input.PPSA00001.ini`, indirmek için oyunun tam kimliğini girin. Paylaşılan `anyps5-input.ini` dosyasını indirmek için alanı boş bırakın. `anyps5-input.<TITLEID>.ini` içe aktarıldığında alan dosya adından doldurulur. `anyps5-input.ini` içe aktarıldığında temizlenir.

Yapılandırma sayfasındaki **Controller buttons** bölümünde bir SDL düğmesini PlayStation düğmesine atayın. Devre dışı bırakmak için `None`, `SDLButton:` satırını atlayıp devralınan eşlemeyi korumak için **No override** seçin. `SDLAxis:` satırları için aynısını **Kontrolcü çubukları ve tetikleri** bölümünde yapın. Atamalar tüm bağlı kumandalara uygulanır.

Kaydedilmemiş düzenlemeler varken aynı sekmeyi yeniden yüklerseniz girdi eşleyici oturum taslağını geri yüklemeyi veya atmayı önerir. Taslak tarayıcı sekmesinde kalır ve oturum deposunun kullanılabilir olmasına bağlıdır. Yapılandırmayı o sekmenin dışında tutmak için INI dosyasını kopyalayın veya indirin.

Yapılandırma sayfasındaki **Giriş ayarları** bölümünde `MouseSensitivity` ve `ToggleActions` gibi ayarları düzenleyin. Değeri devralmak için alanı boş bırakın. Yapılandırıcı ayarları ve düğme atamalarını doğrulayıp önizlemeye, panoya ve indirilen dosyaya ekler. Geçersiz veya yinelenen girdiler satır numarasıyla bildirilir.

Sayısal alanlar seçili arayüz dilinin rakamlarını kabul eder; ondalık alanlar ayrıca o dilin ondalık ayırıcısını da kabul eder. Örneğin Fransızca seçiliyken `MouseSensitivity` için `1,5` girin; eşleyici `MouseSensitivity = 1.5` dışa aktarır. Bir INI dosyasında `0` ile `9` arasındaki rakamları ve ondalık noktayı kullanın; ondalık virgül hatadır.

Depo kökünden, Node.js 22 veya daha yenisiyle:

```sh
npm --prefix tools/input-mapper start
```

`http://127.0.0.1:4173` adresini açın. Sunucuyu Ctrl+C ile durdurun. Paket kurulumu gerekmez. Başka bir port kullanmak için `PORT` ayarlayın. Testleri şununla çalıştırın:

```sh
npm --prefix tools/input-mapper test
```

Kontroller, Yapılandırma ve Yardım ayrı görünümlerdir; görünümleri değiştirmek bağlamaları korur. Arama tüm kontrol gruplarını kapsar. Grup seçici ok tuşlarını, Home ve End'i destekler. Girdi ve dil menüleri aramayı, ok tuşlarını ve Enter'ı destekler; Escape seçimi iptal eder. Menüler büyük ekranlarda alanlarının yanında, telefonlarda alt sayfa olarak açılır. Arayüz sistem yazı tiplerini kullanır ve azaltılmış hareket tercihlerine uyar.

Çeviri düğmesi, 24 arayüz ve SSS dilinden birini seçer. İlk ziyaretler İngilizce kullanır; kaydedilmiş bir dil seçimi önceliklidir. Mısır Arapçası dil listesinde ilk sırada görünür. Arapça, Urduca ve Farsça sağdan sola yerleşimleri kullanır. Dil tercihi ziyaretler arasında kaydedilir. Kaydedilmemiş girdi düzenlemeleri için yukarıda anlatılan aynı sekme taslak kurtarmasına bakın.

Klavye yakalama, fiziksel tarayıcı tuş kodlarını SDL scancode adlarına dönüştürür. Escape yakalamayı iptal eder; atamak için Escape'i elle seçin. Birleştirme (composition), belirsiz tuşlar ve bazı tarayıcı ya da sistem kısayolları elle seçim gerektirir. `#` veya `;` içeren adlar dışa aktarılamaz, çünkü bu karakterler INI yorumlarını başlatır. Tuş kataloğu `3rdparty/SDL2` için sabitlenen `74be4c2836da0940f0144d0d97852606f9ab11e9` sürümünü izler. Kaynak-sözleşme testleri eylemleri, kısıtlamaları ve varsayılanları geçerli yerel girdi koduyla karşılaştırır.

Statik barındırma için `index.html`, `styles.css`, `app.js`, `mapping.js`, `keys.js`, `capture.js`, `validation.js`, `i18n.js` ve `dropdown.js` dosyalarını tek bir dizinden sunun.

## Bir kumanda olmadan zaman çizelgesini denetleme

- `tools/preview_pad_timeline.py <timeline> [--repeat N] [--gap-ms MS] [--json]`, bir kumanda zaman çizelgesini doğrular ve bir kumanda komut dosyasına dokunmadan önizler. `--json` genişletilmiş olayları ve son olayın bırakılmasına kadar geçen süreyi JSON olarak yazdırır.
  `--repeat` ile `--gap-ms`, son bırakma ile sonraki tekrarın sıfır noktası arasındaki gecikmeyi belirler.
- `tools/preview_pad_input.py <path> <button> [--hold-ms MS] [--left-stick X Y] [--right-stick X Y] [--touch X Y ID ACTIVE]`, `<path>` konumundaki komut dosyasını değiştirmeden tek bir kumanda darbesini yazdırır.
  Önizleme için önceki komutun sıra numarasını ve monoton saati kullanır. Bu sıra numarasını ayırmaz.
  Geçerli sıra numarasıyla darbe göndermek için `tools/pad_input.py` çalıştırın.
