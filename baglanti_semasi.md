# ESP32-C6 ve GC9A01 bağlantı şeması

Bu bağlantı tablosu 4 MB flash'lı, PSRAM bulunmayan ESP32-C6 ile BLK pini olmayan 1,28 inç 240×240 GC9A01 yuvarlak IPS TFT modülü içindir.

| GC9A01 pini | ESP32-C6 bağlantısı | Açıklama |
| --- | --- | --- |
| VCC | 3V3 | Ekran modülünü 3,3 V ile besleyin. |
| GND | GND | Ortak toprak. |
| SCL | GPIO 6 | SPI saat hattı (SCLK). |
| SDA | GPIO 7 | SPI veri hattı (MOSI). |
| RES | GPIO 2 | Ekran sıfırlama. |
| DC | GPIO 3 | Veri/komut seçimi. |
| CS | GPIO 4 | SPI yonga seçimi. |
| BLK | Bağlantı yok | Bu ekran kartında BLK pini yoktur. |

```text
ESP32-C6                 GC9A01 (240×240)
3V3       -------------- VCC
GND       -------------- GND
GPIO 6    -------------- SCL
GPIO 7    -------------- SDA
GPIO 2    -------------- RES
GPIO 3    -------------- DC
GPIO 4    -------------- CS
                          BLK pini yok
```

**Besleme notu:** Ekranın VCC pinine 5 V bağlamayın; tabloda belirtilen 3V3 hattını kullanın. ESP32-C6 geliştirme kartı USB üzerinden 5 V ile beslenebilir; kart üzerindeki 5 V girişini yalnızca kartın üretici talimatlarına göre kullanın. Ekran sinyal pinlerine 5 V uygulamayın ve tüm cihazlar arasında GND ortaklığını koruyun.
