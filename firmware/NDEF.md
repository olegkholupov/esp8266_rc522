# NDEF · SDK и Firmware 0.16.0

Кодек находится в нативном SDK. ESP8266 выполняет существующие команды Type 2. Формат радиокоманд, NPART и границы пользовательских страниц сохранены. Версия 0.16.0 нужна для согласованного комплекта и проверки ОТК. Добавлять копию кодека на ESP8266 не требуется.

```mermaid
sequenceDiagram
    participant App as Приложение
    participant SDK as C SDK
    participant FW as Firmware
    participant Tag as Type 2
    App->>SDK: build(items)
    SDK-->>App: NDEF без TLV
    App->>SDK: write(raw)
    SDK->>FW: Проверка CC, TLV и свободной области
    FW->>Tag: READ
    SDK->>FW: Запись страниц, длина последней
    FW->>Tag: WRITE и READ для проверки
    App->>SDK: read()
    SDK->>FW: Чтение первого NDEF TLV
    SDK-->>App: Исходный NDEF и записи
```

| API | Сборка | Разбор из памяти | Чтение с метки |
|---|---|---|---|
| C | rfid_ndef_build_v1 | rfid_ndef_decode_v2 | rfid_ndef_read_v1 |
| C++ | Reader::buildNdef | Reader::decodeNdef | readNdef |
| C# | Reader.BuildNdef | Reader.DecodeNdef | ReadNdef |
| Python | build_ndef | decode_ndef | read_ndef |

C принимает массив rfid_ndef_input_v1. Укажите kind и длины size, extra_size, id_size в байтах. Не добавляйте нулевой терминатор. ID произвольный, до 255 байт. MB, ME, SR, IL и длины выставляет сборщик. Короткий заголовок используется до 255 байт полезной нагрузки включительно. Общий предел SDK 888 байт, доступное место на карте определяется CC и размером TLV.

| kind | data | extra | text при разборе v2 |
|---|---|---|---|
| 1 text | UTF-8 | язык ASCII, 1–63 байта | UTF-8, включая входные UTF-16 |
| 2 uri | полный URI UTF-8 | пусто | URI с раскрытым префиксом |
| 3 mime | произвольные байты | тип без параметров | пусто для неизвестного типа |
| 4 vcard | полный документ UTF-8 с CRLF | пусто | текст карточки |
| 5 wifi | SSID, 1–32 байта | пусто для открытой сети или 8–63 печатных ASCII для WPA2-PSK/AES | первый SSID в UTF-8 |
| 6 bluetooth | 6 байт адреса в обычном порядке | имя UTF-8 до 248 байт | имя устройства |
| 7 poster | вложенное сообщение с одним URI | пусто | URI |

Wi-Fi использует application/vnd.wfa.wsc. Bluetooth Classic BR/EDR использует application/vnd.bluetooth.ep.oob. BLE и согласование соединения не реализованы. Для vCard передайте готовый документ, SDK проверяет границы и кодировку без разбора всех полей. Для Smart Poster передайте payload повторно в декодер для получения заголовков и других вложенных записей. Рекурсивные постеры и фрагменты CF не поддерживаются. Для неизвестных типов доступны исходные байты. Старый rfid_ndef_decode_v1 сохраняет прежнюю классификацию.

```python
from reader import NdefInput

uri = NdefInput("uri", b"https://example.org/")
title = NdefInput("text", "Описание".encode(), b"ru")
poster = NdefInput("poster", reader.build_ndef([uri, title]))
raw = reader.build_ndef([poster, NdefInput("mime", bytes([0, 255]), b"application/octet-stream")])
message = reader.decode_ndef(raw)
assert reader.decode_ndef(message.records[0].payload).records[1].text == "Описание"
```

После выбора метки и проверки UID используйте reader.write_ndef(raw) и reader.read_ndef(). Не запускайте действия из непроверенного содержимого. В Wi-Fi WSC пароль хранится открыто в payload и raw. Не публикуйте дампы, ключи или представления объектов с такими сообщениями.

tests/ndef_stand.py требует явного --write-and-restore и отдельного пути --backup. Стендовый профиль NTAG216 использует CC E1 10 6D 00, страницы 4–221 для области TLV. Сравнение охватывает страницы 0–225, исключая конфигурационные 226–230. При обрыве связи сохраните копию для восстановления на той же метке. Стендовый тест не гарантирует откат при потере питания.

Справочные примеры форматов — [WSC](https://ndeflib.readthedocs.io/en/stable/records/wifi.html), [Bluetooth](https://github.com/nfcpy/ndeflib/blob/master/docs/records/bluetooth.rst), [Smart Poster](https://ndeftool.readthedocs.io/en/latest/commands/smartposter.html).

Если после терминатора лежат ненулевые байты, штатный SDK возвращает RFID_NDEF_SPACE при попытке занять эту область. Режим --sim-tail проверяет защиту на симуляторе. Только для согласованной стендовой NTAG216 режим --release-page10 принимает путь к предыдущей копии, требует полного совпадения и проверяет расположение единственного дополнительного байта. Страница 10 временно очищается, затем восстанавливается вместе с исходным сообщением. Режим --short оставляет хвост за пределами тестового сообщения.

На COM7 проверено составное сообщение 372 байта с семью записями. После восстановления исходного NDEF из 18 байт FAST_READ и READ подтвердили совпадение всех 904 байт с первой резервной копией.
