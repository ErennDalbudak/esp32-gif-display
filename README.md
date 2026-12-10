# Akıllı Ekran

ESP32-C6 ve 240×240 GC9A01 yuvarlak IPS ekran için Wi-Fi erişim noktası ve Captive Portal üzerinden kullanılabilen GIF oynatıcı firmware'i.

## Proje özeti

- Cihaz parola gerektirmeyen açık bir Wi-Fi erişim noktası oluşturur. Telefon veya bilgisayarla cihazın yayımladığı ağa bağlanıp `http://192.168.4.1` adresindeki Captive Portal arayüzünü kullanın.
- Ekran, 240×240 GC9A01 modülünde GIF oynatır veya LittleFS üzerinde saklanan **bekleme ekranı/yüz modunu** gösterir.
- Arayüz tek seferde bir GIF, fotoğraf veya video seçip yükler. Fotoğraf ve video tarayıcıda 240×240 GIF'e dönüştürülür; videodan en fazla 5 saniyelik bölüm seçilebilir. Yeni yükleme önceki medya dosyalarını temizler ve son GIF'i etkinleştirir.
- Fotoğraf/video dönüştürme ve animasyonlu GIF'i yeniden kodlama tarayıcıda yapılır. Animasyonlu GIF dönüştürmek için WebCodecs `ImageDecoder` API'sini destekleyen güncel Chrome veya Edge gerekir.
- Bekleme modu, ifade ayarı ve etkin GIF seçimi LittleFS'te saklanır. Otomatik yüz seçeneği tatlı ifadeleri beş dakikada bir değiştirir; kızgın ifade yalnızca elle seçilebilir.
- 4 MB flash ve PSRAM'siz ESP32-C6 için GIF kareleri satır satır işlenir.

## Donanım bağlantıları

Ekran arka ışık (BLK) pini içermez. Ayrı ve ayrıntılı bağlantı tablosu için [baglanti_semasi.md](./baglanti_semasi.md) dosyasına bakın.

| GC9A01 | ESP32-C6 |
| --- | --- |
| VCC | 3V3 |
| GND | GND |
| SCL | GPIO 6 |
| SDA | GPIO 7 |
| RES | GPIO 2 |
| DC | GPIO 3 |
| CS | GPIO 4 |

## Yazılımı yükleme

### PlatformIO

1. PlatformIO Core/IDE ve Python kurulumunun kullanılabilir olduğundan emin olun. Projedeki `platformio.ini`, ESP32-C6 platformunu, `LovyanGFX` ve `AnimatedGIF` bağımlılıklarını, 4 MB flash ayarını ve özel bölüm tablosunu tanımlar.
2. PowerShell'de proje klasörüne geçin ve PlatformIO paketlerinin mevcut olduğu konumu ayarlayın:

   ```powershell
   cd C:\Users\user\Desktop\esp
   $env:PLATFORMIO_CORE_DIR='C:\Users\user\p'
   ```

3. Derleyin:

   ```powershell
   python -m platformio run -e esp32-c6-gif-display
   ```

4. ESP32-C6'yı USB ile bağlayıp doğru seri portu seçin. Örneğin COM5'e firmware yüklemek için:

   ```powershell
   python -m platformio run -e esp32-c6-gif-display -t upload --upload-port COM5
   ```

5. Seri çıktıyı 115200 baud ile izlemek için:

   ```powershell
   python -m platformio device monitor -e esp32-c6-gif-display --port COM5 --baud 115200
   ```

6. İsteğe bağlı olarak `data/` klasörüne önceden yüklenecek dosyalar koyup LittleFS imajını yükleyebilirsiniz:

   ```powershell
   python -m platformio run -e esp32-c6-gif-display -t uploadfs --upload-port COM5
   ```

   `data/` içeriği yerel medya dosyaları içerebileceğinden Git dışında tutulur. `uploadfs`, cihazdaki LittleFS içeriğini yeni imajla değiştirir.

### Arduino IDE

1. Arduino IDE'ye Espressif'in ESP32 kart desteğini kurun ve kart olarak **ESP32C6 Dev Module** (veya kurulu kart paketindeki eşdeğer ESP32-C6 kartını) seçin.
2. Bu projedeki `arduino_ide/esp32_gif_display/` klasörünü açın. Sketch dosyası `esp32_gif_display.ino` olmalıdır. Bu klasördeki `partitions.csv` dosyasını sketch ile birlikte tutun.
3. Library Manager üzerinden **LovyanGFX** ve **AnimatedGIF** kütüphanelerini yükleyin.
4. Tools menüsünden flash boyutunu **4 MB**, PSRAM'i **Disabled** ve bölüm düzenini **Custom** seçin. Özel bölüm düzeni olarak sketch klasöründeki `partitions.csv` kullanılmalıdır. Kart paketinin menü adları sürüme göre farklıysa aynı ayarları karşılayan ESP32-C6 seçeneklerini seçin.
5. Gerekirse USB CDC On Boot seçeneğini etkinleştirin. Kartı USB ile bağlayın, doğru portu seçin ve **Upload** ile firmware'i yükleyin.
6. LittleFS'e başlangıç dosyası yazmak isterseniz ilgili kart paketinin LittleFS uploader aracını kullanın. Bu firmware LittleFS'i `LittleFS.begin(true, ...)` ile bağlar; bağlama başarısız olursa biçimlendirmeyi dener. Biçimlendirme mevcut dosyaları siler. Boş bir LittleFS başlangıcı için ayrıca dosya sistemi imajı yüklemek gerekmez.

### Bölüm tablosu

Kök dizindeki `partitions.csv` ile Arduino IDE kopyası aynı bölüm düzenini kullanır:

| Bölüm | Başlangıç | Boyut |
| --- | ---: | ---: |
| NVS | `0x9000` | `0x5000` (20 KiB) |
| OTA verisi | `0xE000` | `0x2000` (8 KiB) |
| Uygulama (`app0`) | `0x10000` | `0x180000` (1.5 MiB) |
| LittleFS (`storage`) | `0x190000` | `0x260000` (2,490,368 bayt) |
| Coredump | `0x3F0000` | `0x10000` (64 KiB) |

## Çalıştırma ve kullanım

1. Firmware yüklendikten sonra ESP32-C6'yı yeniden başlatın.
2. Telefon veya bilgisayardan cihazın yayımladığı Wi-Fi ağına bağlanın. Ağ açıktır; parola istemez.
3. Captive Portal açılmazsa tarayıcıda `http://192.168.4.1` adresine gidin.
4. GIF yüklemek için GIF, JPG/JPEG, PNG, WebP, MP4, WebM veya MOV dosyası seçin. Önizlemede kırpma konumunu ve yakınlaştırmayı ayarlayın; videoda 5 saniyelik bölümün başlangıcını seçin. **Seçilenleri yükle** düğmesi dönüştürme ve yüklemeyi başlatır. Tek dosya kuralı nedeniyle önceki medya silinir.
5. Yüklü GIF bölümünden etkin dosyayı oynatabilir veya silebilirsiniz. GIF oynatma modunu seçip **Modu kaydet** ile bekleme yüzü ve GIF modu arasında geçiş yapın.
6. Bekleme ekranında **Otomatik (Tatlı İfadeler)** ifadesi pozitif ifadeleri beş dakikada bir değiştirir. Tatlı Gülüş, Meraklı/Şaşkın, Sevimli Kırpma/Neşeli veya elle seçilebilen Kızgın Yüz ayarını da kaydedebilirsiniz. Otomatik ifade kontrolüyle sıradaki ifadeyi hemen gösterebilirsiniz.
7. Ekran modu ve ifade tercihi yeniden başlatma sonrasında LittleFS'ten geri yüklenir.

## 3D baskı ve kasa modelleri

İleride eklenecek baskı, kasa ve montaj dosyalarını [`3d_models/`](./3d_models/) klasörüne ekleyin. `.stl`, `.3mf`, `.step`/`.stp` gibi model dosyaları `.gitignore` tarafından engellenmez. Dosya açıklamaları, ölçü birimleri ve baskı notlarını modelle birlikte ekleyin.
