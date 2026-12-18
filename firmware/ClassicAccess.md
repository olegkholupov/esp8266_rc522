# MIFARE Classic · Firmware 0.14.0

Поддерживаются Mini, 1K и 4K. Выберите карту, проверьте UID и профиль, затем аутентифицируйтесь ключом нужного сектора. Сеанс SDK должен принадлежать одному вызывающему потоку.

| Операция | C | C++ | Python | C# |
|---|---|---|---|---|
| Разбор 4 байт без обмена | rfid_classic_decode_v1 | classicDecode | classic_decode | ClassicDecode |
| Чтение прав | rfid_classic_access_get_v1 | classicAccess | classic_access | ClassicAccess |
| Замена обоих ключей | rfid_classic_rekey_v1 | classicRekey | classic_rekey | ClassicRekey |

```python
tag = reader.identify()
if tag.card.uid == expected_uid and tag.model == 2:
    reader.classic_auth(4, key_a)
    acl = reader.classic_access(4)
    if acl.read & 1:
        data = reader.classic_read(4)
```

Команда CLASSIC_ACCESS (0x0308) принимает номер блока и возвращает только байты 6–9 трейлера. raw содержит три байта Access Bits и GPB. Несовпадение прямых и инверсных битов даёт RFID_BAD_ACCESS (0x0307). codes — четыре значения C1:C2:C3, C1 старший. Группы больших секторов делят блоки по смещениям 0–4, 5–9, 10–14 и 15.

Маски прав — 0 запрещено, 1 ключ A, 2 ключ B, 3 любой. Для данных есть read, write, increment и decrement (включает transfer и restore). Для блока 0 операции изменения исключены. Для трейлера действуют отдельные поля write_key_a, read_access, write_access, read_key_b, write_key_b. Ключ A не читается. Если B доступен для чтения, он исключается из эффективных масок аутентификации. При FF 07 80 ключ B фактически хранит открытые для A данные. Маски описывают условия доступа, корректность структуры Value Block проверяется отдельно.

## Смена пары ключей

```mermaid
sequenceDiagram
    participant App as Приложение
    participant SDK
    participant FW as Firmware
    participant Card as Classic
    App->>SDK: classicRekey(block, expected, a, b)
    SDK->>FW: CLASSIC_REKEY 0x0309
    FW->>Card: READ трейлера
    Card-->>FW: 16 байт и CRC
    alt Права и снимок совпадают
        FW->>Card: WRITE, затем 16 байт с прежними Access Bits и GPB
        Card-->>FW: ACK
        FW-->>SDK: OK, сеанс завершён
    else Ошибка проверки
        FW-->>SDK: Отказ до WRITE
    end
    SDK-->>App: Результат
```

Запрос — номер блока, новые A (6 байт), ожидаемые raw (4), новые B (6). Оба значения обязательны, в том числе когда B используется как данные. Смена Access Bits через эту команду исключена. Обычный CLASSIC_WRITE по-прежнему запрещает запись трейлера. Общение по USB Serial не шифруется. Используйте доверенный стенд. Не сохраняйте ключи в протоколах испытаний.

Перед заменой сохраните оба комплекта ключей в защищённом хранилище приложения. При потере питания или ACK результат записи неопределён, автоматического повтора нет. Повторно выберите ту же карту по UID, проверьте аутентификацию и прочитайте права. ACK сам по себе не подтверждает доступ с новым ключом. Для читаемого B проверьте данные отдельно. Отказ питания во время записи может привести к потере доступа.

Симуляторы sim://classic-keys, sim://classic-b и sim://classic-corrupt моделируют транспортный профиль, управление через B и повреждение инверсии. tests/access_stand.py выполняет только проверку прав и чтение эталонной Classic 1K.

Источник — [NXP MF1S50YYX_V1, раздел 8.7, таблицы 7 и 8](https://www.nxp.com/docs/en/data-sheet/MF1S50YYX_V1.pdf).
