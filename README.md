# Считыватель D1 mini + RC522

[Дорожная карта и журнал решений ESP-RC](ROADMAP.md)

[Firmware 0.9.0 и RC522 Lab](firmware/RC522-Lab.md) добавляют управление RF, таймером, IRQ и трассировку SPI.

[Firmware 0.8.1](firmware/NPART.md#led-d4) добавляет настройку встроенного светодиода D1 mini через ESP-RC Flasher 0.5.1.

[Firmware 0.8.0 и RC522 Lab](firmware/RC522-Lab.md) добавляют инженерную диагностику MFRC522 через SDK.

[Версия 0.7.0](firmware/NPART.md) добавляет паспорт устройства и сохраняемую конфигурацию NPART. Базовый протокол поддерживает Ping, GetDeviceInfo и четыре запроса BSP. Реализованы сброс MFRC522 и одиночное сканирование ISO 14443-A. События карт доступны с 0.11.0. Wi-Fi и OTA пока отсутствуют.

## Подключение

Отключить питание до пайки. Использовать короткие провода. Контакт SDA модуля в режиме SPI служит выбором устройства. RST модуля подключается к D0. Оставить RST самой D1 mini свободным.

| RC522 | D1 mini | GPIO |
|---|---|---|
| SDA / SS | D2 | 4 |
| SCK | D5 | 14 |
| MOSI | D7 | 13 |
| MISO | D6 | 12 |
| IRQ | D1 | 5 |
| RST | D0 | 16 |
| GND | G | — |
| 3.3V | 3V3 | — |

[Маркировка D1 mini](https://github.com/esp8266/Arduino/blob/master/variants/d1_mini/pins_arduino.h). На стенде обнаружены CH340, ESP8266EX, кварц 26 МГц и Flash 4 МБ. D3, D4 и D8 оставляем без внешней нагрузки для загрузки. После старта D4 управляет встроенным LED.

## BSP ESP8266

BSP определяет допустимые GPIO и заводское подключение. Начиная с 0.7.0 через SDK можно переопределять CS, RST и IRQ с сохранением в NPART. Реализована D1 mini с Flash 4 МБ. Таблица подключения выше соответствует default.

| Конфигурация | CS | RST | IRQ | Условие |
|---|---|---|---|---|
| default | D2 | D0 | D1 | полное подключение |
| polling | D2 | D0 | отключён | драйвер опрашивает регистры |
| minimal | D2 | отключён | отключён | требуется аппаратная подтяжка RST к 3V3 |

HAL reader_bus абстрагирует транзакцию HSPI, сброс и сигнал IRQ. ESP8266 использует HSPI 1 МГц, ручной CS и ограничение 100 мкс на транзакцию. Для GPIO16 используется RTC. Без RST выполняется SoftReset.

```mermaid
classDiagram
    class BoardProfile["boards/d1_mini/board.h"]
    class Wiring["configurations/default.h"]
    class Selection["boards/board_select.h"]
    class Esp8266["esp8266/main.c"]
    class Dispatch["src/dispatcher.c"]
    Selection ..> BoardProfile : GPIO и память
    Selection ..> Wiring : назначение линий
    Esp8266 ..> Selection : через user_config.h
    Dispatch ..> Selection : описание устройства
```

Для новой разводки скопировать firmware/configurations/default.h в файл с собственным именем. Для другой платы добавить firmware/boards/имя/board.h с уникальным ID, именем до 15 ASCII-байт, маркировкой выводов и маской доступности BOARD_AVAILABLE. Имена каталогов и профилей составляются из строчных латинских букв, цифр и подчёркивания. Сверить разводку с платой, в том числе встроенный LED. Иные карты Flash требуют отдельного скрипта линковки, таблицы разделов и параметров упаковки.

В CLion доступны CMake presets d1_mini-default, d1_mini-polling и d1_mini-minimal. Цель firmware при наличии pwsh вызывает сборку ELF отдельно. Значения RFID_BOARD и RFID_CONFIG управляют также симулятором. Для реального устройства SDK читает параметры из ответов прошивки.

## Архитектура

```mermaid
classDiagram
    class CApi
    class CppReader
    class PythonReader
    class DotnetReader
    class NativeSession
    class ProtocolCore
    class Dispatcher
    class NonOsUart
    class RfidFSM
    class MFRC522
    CppReader --> CApi
    PythonReader --> CApi
    DotnetReader --> CApi
    CApi --> NativeSession
    NativeSession --> ProtocolCore
    NativeSession --> Dispatcher : sim
    NativeSession --> NonOsUart : USB UART
    NonOsUart --> ProtocolCore
    NonOsUart --> Dispatcher
    Dispatcher --> RfidFSM : reader_start
    RfidFSM --> MFRC522 : HSPI and IRQ
```

Общий C99-код отвечает за кадры и CRC. C++20 владеет ресурсами порта. C ABI обслуживает один синхронный вызов на дескриптор, тайм-аут ответа 1 с, без повторов. Вызовы и закрытие одного дескриптора сериализует клиент. Для симуляции явно использовать `sim://`. Автоматической подмены оборудования нет.

В NONOS SDK таймер ставит событие раз в 2 мс. Задача читает до 64 байт UART за проход. Это начальный вариант для коротких запросов. До длительных передач предусмотреть RX ISR с кольцевым буфером и счётчиком переполнений. HSPI принадлежит конечному автомату MFRC522. IRQ только уведомляет задачу, тайм-аут завершает зависшую операцию. С 0.11.0 [очередь событий](firmware/Events.md) хранится в RAM устройства. Приложение может ожидать события через SDK в своём рабочем потоке.

## Протокол v1

UART0 115200 8N1. Порядок байтов LE. Кадр состоит из 55 AA, версии u8, флагов u8, номера u16, команды u16, длины u16, данных до 512 байт и CRC16 CCITT-FALSE от версии до конца данных. Межбайтовый тайм-аут 100 мс. Номер 1…65535, ноль зарезервирован для событий. Запрос 0, ответ 1, ошибка 3 с кодом u16 (1 неизвестная команда, 2 неверная длина). Повреждённые кадры пропускаются.

| Команда | Запрос | Ответ |
|---|---|---|
| 0x0001 Ping | пустой | пустой |
| 0x0002 GetDeviceInfo | пустой | пять u8 в порядке protocol, simulated, major, minor, patch |
| 0x0006 GetBoardInfo | пустой | ID u16, имя ASCII с NUL, поле 16 байт |
| 0x0007 GetHardwareConfig | пустой | девять u8 GPIO в порядке CS, RST, IRQ, SCK, MISO, MOSI, LED, buzzer, button. 255 означает отключение |
| 0x0008 GetChipInfo | пустой | ID ESP8266 u32 |
| 0x0009 GetFlashInfo | пустой | ID Flash u32, размер в МБ и карта u8 из профиля |
| 0x0101 ReaderReset | пустой | VersionReg u8 после сброса и включения антенны |
| 0x0105 ReaderVersion | пустой | как ReaderReset, включая сброс |
| 0x0201 CardScan | пустой | ATQA в порядке приёма (2 байта), SAK, длина UID, UID до 10 байт с нулевым дополнением до 10 |

## Сканирование через SDK

```powershell
./build/rfid-cli.exe sim://uid7 scan
./build/rfid-cli.exe sim://empty scan
```

Второй пример должен вернуть ошибку 513. Для стенда заменить URI именем порта после установки совместимой прошивки. Операции C — rfid_reset и rfid_scan_v1, C++ и Python — reset и scan, C# — Reset и Scan. Каждый Scan заново инициализирует считыватель, прерывая прежний сеанс карты. После Scan доступно чтение MIFARE Classic. Запись доступна только для блоков данных. Значение VersionReg передаётся как есть, 00 и FF означают отсутствие ответа. Scan рассчитан на одну карту. Для нескольких карт используйте [инвентаризацию и выбор по UID](firmware/Inventory.md).

```mermaid
stateDiagram-v2
    [*] --> RESET_LOW
    RESET_LOW --> RESET_WAIT : отпускание RST или SoftReset
    RESET_WAIT --> FIELD_WAIT : включение поля
    RESET_WAIT --> IDLE : только сброс
    FIELD_WAIT --> ATQA : WUPA
    ATQA --> SERIAL : антиколлизия
    SERIAL --> SELECTED : проверка BCC и SELECT
    SELECTED --> SERIAL : следующий каскад
    SELECTED --> IDLE : CRC_A и UID
    IDLE --> [*]
```

На схеме показан успешный путь. Ошибки завершают запрос. Коды 0x0101 и 0x0102 обозначают отсутствие считывателя и ошибку обмена, 0x0201 отсутствие карты, 0x0203 коллизию, 0x0204 тайм-аут, 0x0205 некорректный кадр. Прерывание ускоряет опрос. Через 4 мс проверяются регистры даже при потере IRQ. Тайм-аут этапа приёма 40 мс.

Симулятор подменяет регистры и FIFO под тем же драйвером. Тесты tests/reader.c используют только публичный C ABI. Они не подтверждают электрические параметры, работу IRQ на стенде или соответствие реальной карте. Основа реализации — [MFRC522, NXP](https://www.nxp.com/docs/en/data-sheet/MFRC522.pdf).

### MIFARE Classic

| Команда | Запрос | Ответ |
|---|---|---|
| 0x0301 ClassicAuth | блок u8, тип 0x60 (A) или 0x61 (B), ключ 6 байт | пустой |
| 0x0302 ClassicRead | блок u8 | 16 байт после проверки CRC_A |
| 0x0303 ClassicWrite | блок u8 и ровно 16 байт | пустой после двух ACK |

Для одного блока вызвать Scan, ClassicAuth и ClassicRead. Сеанс ограничен сектором и истекает через 5 секунд бездействия на устройстве. После ошибки повторить Scan. Ключ передаётся по UART открытым текстом. Использовать доверенное подключение.

```mermaid
sequenceDiagram
    participant App
    participant SDK
    participant ESP
    participant MFRC522
    App->>SDK: ClassicDump
    loop Каждый сектор
        SDK->>ESP: CardScan
        ESP-->>SDK: UID и SAK
        SDK->>SDK: Сверка UID и SAK
        SDK->>ESP: ClassicAuth
        ESP->>MFRC522: MFAuthent
        MFRC522-->>ESP: Status2
        ESP-->>SDK: Результат
        opt Успешная аутентификация
            loop Блоки сектора
                SDK->>ESP: ClassicRead
                ESP->>MFRC522: READ
                ESP-->>SDK: Данные или ошибка
            end
        end
    end
    SDK-->>App: Карта, статусы и данные
```

Дамп собирается в rfid_classic_dump_v1 (C++ classicDump, C# ClassicDump, Python classic_dump). Используется один предоставленный ключ для всех секторов. Геометрия определяется по SAK (Mini 20, 1K 64, 4K 256 блоков). На стенде проверена только 1K.

Статусы блоков 0 означают успех, 0x301 ошибку аутентификации, 0x302 отказ, 0xFFFF пропуск. При частичном результате C API возвращает 0x306. Проверять статусы перед использованием данных. Python to_bytes() запрещает экспорт неполного образа. Дамп отражает видимые байты карты, скрытые поля ключей не восстанавливаются. Содержимое трейлеров может быть конфиденциальным.

В симуляторе аппаратные ID равны нулю. Формат GetDeviceInfo прежний. Старые прошивки могут вернуть ошибку неизвестной команды.

## Сборка и тестирование

Открыть корневой CMakeLists.txt в CLion. Проверенный набор под Windows включает GCC 13.2, CMake 3.29, Ninja, .NET 8 и Python 3.13. Тесты Python и .NET подключаются при наличии интерпретатора и SDK.

```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
./build/rfid-cli.exe sim://
```

Для прошивки используется [NONOS SDK v3.0.6](https://github.com/espressif/ESP8266_NONOS_SDK/tree/8e1386548cdca53f24e4758b5fc8494791ee060b) (в version.h указано 3.0.4) и [LX106 GCC 10.3.0](https://github.com/earlephilhower/esp-quick-toolchain/releases/tag/3.1.0-gcc10.3). Параметры Sdk и Prefix в firmware/build.ps1 задают пути. Архив компилятора e5f9fec для Windows проверен по SHA-256 c57bb03e910c78c6307c8c211c00db6a39226bce50a94bd4de6736f44a7a1d53.

```powershell
./firmware/build.ps1 -Board d1_mini -Configuration default -Python python
python -m esptool --chip esp8266 image_info --version 2 build-fw/d1_mini/default/reader.bin
```

Без параметра -Python создаются ELF и MAP. Каждый профиль собирается в build-fw/<board>/<configuration>/.

Команды упаковки требуют окружения с esptool 4.x. Профиль сборки предполагает DIO 40 МГц, карту 4 и загрузчик Espressif v2. Образ приложения должен помещаться в 0x6A000 байт. Это отдельный app1, не полный образ Flash. До записи проверить загрузчик, разметку и сохранить резервную копию. Сборка не записывает Flash.

На стенде после согласованной установки проверить Ping и GetDeviceInfo через CLI с именем порта, холодный старт, повторное подключение, потерю связи, восстановление после оборванного кадра и статистику перегрузки. Для RC522 проверить VersionReg, IRQ и повторное сканирование после удаления карты. Пиковая память и запас стека требуют замеров на устройстве.

### Запись блока Classic

Вызовы rfid_classic_write, classicWrite (C++), ClassicWrite (C#) и classic_write (Python) выполняют одну попытку записи в аутентифицированном секторе. Прошивка и SDK запрещают блок 0 и последний блок каждого сектора. С блока 128 размер сектора составляет 16 блоков. Права на запись определяются самой картой.

```mermaid
sequenceDiagram
    participant SDK
    participant ESP
    participant Card as Карта через MFRC522
    SDK->>ESP: ClassicWrite после ClassicAuth
    ESP->>Card: A0, адрес, CRC_A
    Card-->>ESP: ACK 4 бита
    ESP->>Card: 16 байт, CRC_A
    Card-->>ESP: ACK 4 бита
    ESP-->>SDK: Успех
```

При тайм-ауте результат неизвестен. Повторно выбрать карту, сверить UID, аутентифицироваться и прочитать блок до принятия решения о дальнейших действиях. SDK не повторяет запись автоматически. В симуляторе sim://nak1 и sim://nak2 воспроизводят отказ на разных этапах, sim://lost-ack сохраняет данные с потерей подтверждения.

На D1 mini с профилем default через Python SDK проверены запись 16 байт в блок 4 Classic 1K, чтение после нового выбора карты и восстановление. Все 1024 видимых байта совпали с исходным дампом.

### MIFARE Classic Value Block

| Команда | Запрос | Действие |
|---|---|---|
| 0x0304 ClassicIncrement | блок u8, операнд i32 LE | сложение в буфере карты |
| 0x0305 ClassicDecrement | блок u8, операнд i32 LE | вычитание в буфере карты |
| 0x0306 ClassicRestore | блок u8 | загрузка исходного блока в буфер |
| 0x0307 ClassicTransfer | блок назначения u8 | запись буфера в память карты |

Успешные ответы пустые. В C используются rfid_classic_increment, rfid_classic_decrement, rfid_classic_restore, rfid_classic_transfer. В Python имена без префикса rfid_, в C++ classicIncrement и аналогичные, в C# ClassicIncrement и аналогичные.

Исходный блок должен иметь формат V, ~V, V (три поля по четыре байта), A, ~A, A, ~A (четыре байта адреса). Автоматического форматирования нет. Операции выполняются в одном аутентифицированном секторе. После подготовки сразу вызвать Transfer. Повторный выбор карты, чтение, новая аутентификация или запись отменяют возможность переноса. Блок 0 и трейлеры защищены. Срок действия сессии ограничен пятью секундами бездействия.

```mermaid
sequenceDiagram
    participant SDK
    participant ESP
    participant Card as Карта
    SDK->>ESP: Increment, Decrement или Restore
    ESP->>Card: C1, C0 или C2 и адрес
    Card-->>ESP: ACK
    ESP->>Card: Операнд либо ноль для Restore
    Note over ESP,Card: На этапе операнда допустимо отсутствие ответа до TimerIRQ
    ESP-->>SDK: Подготовлено
    SDK->>ESP: Transfer
    ESP->>Card: B0 и адрес назначения
    Card-->>ESP: ACK
    ESP-->>SDK: Успех
```

При потере ответа Transfer не повторять операцию вслепую. Проверить UID, повторно аутентифицироваться и прочитать результат. Restore загружает текущее содержимое блока и не отменяет завершённую запись. Для возврата исходных байтов нужна резервная копия.

На Classic 1K проверена последовательность 1000 → 1321 → 1234. Подготовленный результат 1244 заменён через Restore и после Transfer осталось 1234. Блок 4 восстановлен из копии. Полный видимый дамп совпал побайтно.

## MIFARE Ultralight и NTAG21x

Версия 0.5.0 установлена на D1 mini с профилем default. На реальной NTAG216 через SDK проверены GET_VERSION, чтение UID из памяти и чтение страниц 4–225. Два прохода READ и два FAST_READ вернули одинаковые 888 байт. READ_SIG вернул 32 байта без криптографической проверки. READ_CNT(2) вернул 0x0302, причина отказа не установлена. В первом прогоне выполнялось только чтение. В отдельном тесте через Python SDK записан и проверен четырёхбайтовый шаблон на свободной странице 14. Промежуточный дамп отличался только этой страницей. После восстановления READ и FAST_READ подтвердили побайтное совпадение страниц 0–225 (904 байта, включая 888 пользовательских). Служебные страницы 226–230 не сравнивались. Аутентификация на стенде не проверялась. Остальные профили меток Type 2 проверены на симуляторе.

| Профиль | Симулятор | Пользовательские страницы включительно | Байт |
|---|---|---|---:|
| Ultralight, исходная модель | sim://ultralight | 4–15 | 48 |
| Ultralight EV1 MF0UL11 | sim://ul11 | 4–15 | 48 |
| Ultralight EV1 MF0UL21 | sim://ul21 | 4–35 | 128 |
| NTAG213 | sim://ntag213 | 4–39 | 144 |
| NTAG215 | sim://ntag215 | 4–129 | 504 |
| NTAG216 | sim://ntag216 | 4–225 | 888 |

После Scan вызвать Type2Info. По умолчанию микроконтроллер сверяет GET_VERSION с поддерживаемыми моделями. Для исходного Ultralight передать legacy=true. Этот режим явно выбирает совместимый профиль и проверяет UID через READ 0. Он не подтверждает модель чипа. При тайм-ауте автоматического перехода в legacy нет. Ultralight C и криптографическая проверка подписи в эту версию не входят.

```powershell
./build/rfid-cli.exe sim://ntag215 type2
./build/rfid-cli.exe sim://ultralight ultralight
```

```python
from pathlib import Path
from reader import Reader  # sdk/python on PYTHONPATH

with Reader("sim://ntag216", str(Path("build/rfid.dll").resolve())) as tag:
    card = tag.scan()
    profile = tag.type2_info()
    image = tag.type2_read(4, profile.last_page - 3, fast=True)
    assert len(image) == 888
    before = tag.type2_read(4)
    try:
        tag.type2_write(4, b"test")
        assert tag.type2_read(4) == b"test"
    finally:
        tag.type2_write(4, before)
```

| Команда | Запрос | Ответ |
|---|---|---|
| 0x0401 Type2Info | legacy u8, 0 или 1 | 8 байт GET_VERSION (нули для legacy), последняя пользовательская страница u8 |
| 0x0402 Type2Read | первая страница u8 | четыре страницы, 16 байт |
| 0x0403 Type2Write | страница u8 и 4 байта | пустой после ACK |
| 0x0404 Type2Fast | первая и последняя страницы u8 | от 1 до 15 страниц |
| 0x0405 Type2Auth | 4 байта пароля | 2 байта PACK |
| 0x0406 Type2Counter | индекс u8 | 24 бита LE |
| 0x0407 Type2Signature | пустой | 32 байта подписи |

В C используются rfid_type2_info, rfid_type2_read, rfid_type2_write, rfid_type2_auth, rfid_type2_counter, rfid_type2_signature. В Python имена без rfid_, в C++ type2Info и аналогичные, в C# Type2Info и аналогичные. В SDK чтение принимает начальную страницу и количество страниц. Параметр fast выбирает FAST_READ. Для legacy доступны только Info, Read и Write. Страницы 0–3 разрешены для чтения. Запись разрешена только в диапазонах таблицы. Физические блокировки и условия доступа контролирует карта.

```mermaid
sequenceDiagram
    participant App
    participant SDK
    participant ESP as ESP8266
    participant Tag as Type 2
    App->>SDK: Scan и Type2Info
    SDK->>ESP: Выбор карты и запрос профиля
    alt Явный Ultralight
        ESP->>Tag: READ 0
    else EV1 или NTAG21x
        ESP->>Tag: GET_VERSION
    end
    ESP-->>SDK: Версия и граница памяти
    App->>SDK: Type2Read
    loop До конца диапазона
        SDK->>ESP: READ или FAST_READ
        ESP->>Tag: Команда с CRC_A
        Tag-->>ESP: Страницы и CRC_A
        ESP-->>SDK: Проверенные данные
    end
    SDK-->>App: Полный диапазон
```

На каждый FAST_READ отводится до 60 байт данных и 2 байта CRC_A. Обычный READ в конце памяти смещается назад во избежание выхода за границу. После отказа карты повторить Scan и Type2Info. Пароль передаётся по открытому UART. PACK сверяет вызывающий код. Автоматического повтора пароля нет. Для NTAG21x поддерживается индекс счётчика 2, для EV1 — 0–2. Доступность счётчика зависит от настроек метки.

Симуляторы sim://ntag213-protected и sim://ntag213-crc проверяют защиту доступа и повреждённый CRC. Счётчик, подпись и PACK синтетические. Физические блокировки, лимит попыток пароля и изменение счётчиков не моделируются. См. [NTAG213/215/216](https://www.nxp.com/docs/en/data-sheet/NTAG213_215_216.pdf) и [MF0ULx1](https://www.nxp.com/docs/en/data-sheet/MF0ULX1.pdf).

## NDEF на Type 2 — чтение

Декодер работает в нативном SDK с прошивкой 0.5.0. Для записи SDK использует существующие команды Type2Read и Type2Write. Для CLI используйте `rfid-cli sim://ntag216 ndef`. В программе вызовите Scan, Type2Info и затем ReadNdef (C++ readNdef, Python read_ndef). Для исходного Ultralight укажите legacy при вызове Type2Info. Метка должна иметь корректный Capability Container.

```python
with Reader("sim://ntag216", library) as tag:
    tag.scan()
    tag.type2_info()
    message = tag.read_ndef()
    for record in message.records:
        print(record.kind, record.language, repr(record.text))
```

```mermaid
sequenceDiagram
    participant App
    participant SDK as Native SDK
    participant Reader as ESP8266
    App->>SDK: ReadNdef
    SDK->>Reader: Type2Read страницы 3
    Reader-->>SDK: Capability Container
    loop До конца первого NDEF TLV
        SDK->>Reader: Type2Read
        Reader-->>SDK: Окно памяти
    end
    SDK->>SDK: Проверка границ и декодирование записей
    SDK-->>App: Исходное сообщение и записи
```

В C функция rfid_ndef_read_v1 возвращает байты первого NDEF-сообщения без заголовка TLV и терминатора. Функция rfid_ndef_decode_v1 принимает также сообщение из файла и индекс записи с нуля. Смещения Type, ID и Payload относятся к началу сообщения. Поле text содержит text_len байт UTF-8 без гарантии завершающего нуля. Text RTD поддерживает UTF-8 и UTF-16, URI RTD раскрывает префикс без перехода по ссылке. В декодере v1 остальные записи доступны как исходные байты. Расширенный декодер v2 и обёртки описаны в [руководстве NDEF](firmware/NDEF.md). Не интерпретировать содержимое метки как команды.

Лимит сообщения 888 байт. Учитывается меньшая область, объявленная в CC. Поддержаны короткие и расширенные длины TLV, несколько записей и ID. Отсутствие сообщения — 0x601, нарушение формата — 0x602, неподдерживаемый вариант — 0x603. Фрагментированные записи и произвольная разметка с Lock Control или Memory Control TLV не поддерживаются, кроме заводского префикса NTAG213. Для этих случаев возвращается ошибка без попытки угадать физические смещения.

На NTAG216 через C++, Python и C# прочитана одна запись Text RTD, длина сообщения 18 байт. Содержимое метки не включено в исходники. Дамп страниц 0–225 после теста совпал с исходным.

## Запись NDEF на Type 2

После Scan и Type2Info можно заменить существующее сообщение в TLV типа 03, который начинается на странице 4. Поддерживаются короткие и расширенные длины TLV. SDK проверяет CC, размер, формат сообщения и отсутствие посторонних данных в области расширения. Поддерживается также заводской префикс Lock Control NTAG213. Произвольные управляющие TLV и ручное изменение CC не поддерживаются. При уменьшении сообщения остаток прежнего TLV очищается.

| Операция | C | C++ | C# | Python |
|---|---|---|---|---|
| Готовое сообщение без TLV | rfid_ndef_write_v1 | writeNdef | WriteNdef | write_ndef |
| Текст UTF-8 | rfid_ndef_write_text_v1 | writeNdefText | WriteNdefText | write_ndef_text |
| URI без сокращения | rfid_ndef_write_uri_v1 | writeNdefUri | WriteNdefUri | write_ndef_uri |

```python
with Reader("sim://ntag216", library) as tag:
    tag.scan()
    tag.type2_info()
    original = tag.read_ndef().raw
    try:
        tag.write_ndef_text("Проверка", "ru")
        assert tag.read_ndef().records[0].text == "Проверка"
    finally:
        tag.write_ndef(original)
    assert tag.read_ndef().raw == original
```

```mermaid
sequenceDiagram
    participant App
    participant SDK
    participant Tag as Type 2
    App->>SDK: WriteNdef
    SDK->>Tag: Прочитать CC и область данных
    SDK->>SDK: Проверить разметку и границы
    SDK->>Tag: Установить длину TLV в ноль
    loop Изменённые страницы после заголовка
        SDK->>Tag: Записать и перечитать страницу
    end
    SDK->>Tag: Записать заголовок с итоговой длиной
    SDK->>Tag: Перечитать область данных
    SDK-->>App: Результат сравнения
```

Код 0x604 означает нехватку свободного места, 0x605 — несовпадение при контрольном чтении. Многостраничная запись не атомарна. После потери связи возможны пустой TLV или частичная запись. До записи на физическую метку сохранить UID и исходный дамп. Перед восстановлением повторно выбрать метку и проверить UID. Не повторять запись вслепую. Возврат прежнего сообщения сам по себе не гарантирует совпадения всех байтов за терминатором.

На реальной NTAG216 через Python SDK проверена замена текстового сообщения из 18 байт и возврат исходных байтов NDEF. После повторного выбора метки READ и FAST_READ подтвердили совпадение всех доступных страниц 0–225 с исходной копией. Служебные страницы 226–230 не сравнивались.

## Форматирование NDEF 0.6.0

Выполнены только испытания на симуляторе. Через публичный SDK вызвать Scan, Type2Info (legacy=true только для заведомо оригинального Ultralight), затем formatNdef (C++), FormatNdef (C#), format_ndef (Python) или rfid_ndef_format_v1 (C). CLI ОТК эту функцию не вызывает.

```python
with Reader("sim://blank-ntag213", library) as tag:
    tag.scan()
    tag.type2_info()
    tag.format_ndef(allow_init_cc=True)
    tag.write_ndef_text("Проверка", "ru")
    assert tag.read_ndef().records[0].text == "Проверка"
```

| Суффикс профиля sim://blank- | Страница 3 (CC) | Область CC |
|---|---|---|
| ultralight, ul11 | E1 10 06 00 | 48 байт |
| ul21 | E1 10 10 00 | 128 байт |
| ntag213 | E1 10 12 00 | 144 байта |
| ntag215 | E1 10 3E 00 | 496 байт |
| ntag216 | E1 10 6D 00 | 872 байта |

Перед изменением SDK читает все пользовательские страницы, включая хвост за границей CC. При неизвестных ненулевых данных возвращает 0x606 без стирания. Для полностью нулевой страницы 3 требуется явное разрешение allow_init_cc (иначе 0x607). Программирование OTP необратимо. Для реальной метки сначала установить модель и проверить, что страница действительно предназначена под CC. Смешанная или несовместимая страница 3 не исправляется автоматически.

Для NTAG213 используется 01 03 A0 0C 34 03 00 FE, для остальных — 03 00 FE 00. После подготовки пустого TLV и проверки чтением новая команда 0x0408 принимает только код размера CC, сверяет его с профилем, проверяет начальные страницы и устанавливает фиксированный CC. Обычная Type2Write по-прежнему не принимает страницу 3. Операция не атомарна. После обрыва проверить содержимое перед новым вызовом. Для уже размеченных пустых NTAG доступен sim://factory-ntag213, sim://factory-ntag215 или sim://factory-ntag216. Повторный вызов не изменяет готовую разметку. Пока первое сообщение не записано, ReadNdef возвращает 0x601.

## ESP-RC Flasher 0.16.0

[SDK 0.16.0 · составные сообщения NDEF](firmware/NDEF.md)

[Firmware 0.15.0 · защита NTAG и Ultralight](firmware/Type2Security.md)

[Firmware 0.14.0 · права Classic и смена ключей](firmware/ClassicAccess.md)

[Firmware 0.13.0 · идентификация и возможности меток](firmware/Identify.md)

[Firmware 0.12.1 · несколько карт и разрешение коллизий](firmware/Inventory.md)

[Firmware 0.11.0 · события и автоматический опрос](firmware/Events.md)

[Firmware 0.10.0 и диагностика ISO 14443-A](firmware/ISO14443-A.md)

[Реестр Self-Test 0x82 и утверждение эталонов](tools/otk/Registry.md)

[ОТК 0.16.0](tools/otk/README.md) — таблица испытаний, профили, история и протоколы PDF/JSON.

[Архитектура и запуск](tools/esp-rc-flasher/README.md). Доступны ОТК, сводка устройства, журнал, диагностика через ROM, полные копии Flash, установка, обновление, проверка и восстановление. Раздел «Конфигурация» поддерживает просмотр паспорта, редактирование NPART и перенос настроек через локальный JSON.

[Инструкция для рабочего места и архитектура](tools/otk/README.md). Сборка Qt по умолчанию выключена. Запуск сборки с комплектом Qt 6.8.3 MinGW — `pwsh -File tools/esp-rc-flasher/build.ps1`. Прошивка и физические устройства в процессе сборки не используются.
