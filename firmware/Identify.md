# Идентификация ISO 14443-A · Firmware 0.13.0

Одна метка в поле. Команда CARD_IDENTIFY (0x0206) без параметров начинает новый выбор, сбрасывает предыдущую аутентификацию и останавливает фоновый опрос, как CARD_SCAN. Старые команды сохранены.

```mermaid
sequenceDiagram
    participant App as Приложение
    participant SDK as C SDK
    participant FW as Firmware
    participant PICC as Метка
    App->>SDK: identify()
    SDK->>FW: CARD_IDENTIFY
    FW->>PICC: WUPA, ANTICOLLISION, SELECT
    PICC-->>FW: ATQA, UID, SAK
    opt SAK = 00 и UID длиной 7
        FW->>PICC: GET_VERSION
        PICC-->>FW: Версия с CRC, NAK или тайм-аут
    end
    FW-->>SDK: 24 байта либо ошибка
    SDK-->>App: Профиль и возможности модели
```

Ответ содержит 14 байт CARD_SCAN, статус пробы (0 без запроса, 1 валидный ответ, 2 тайм-аут, 3 NAK), последнюю пользовательскую страницу либо 0, восемь байт версии либо нули. Ошибки CRC, коллизии и отсутствие карты возвращаются как ошибки. После тайм-аута или NAK потребуется новый выбор. При неизвестной версии размер памяти остаётся неопределённым.

C API — rfid_identify_v1(handle, &tag), тип rfid_tag_identity_v1. C++ и Python — reader.identify(), C# — reader.Identify(). Обёртки используют ту же библиотеку rfid. Для старой прошивки используйте scan().

| Профиль | Единицы | Пользовательские байты |
|---|---|---|
| Classic Mini / 1K / 4K | 20 / 64 / 256 блоков по 16 | 224 / 752 / 3440 |
| Ultralight EV1 | 12 / 32 страницы по 4 | 48 / 128 |
| NTAG213 / 215 / 216 | 36 / 126 / 222 страницы по 4 | 144 / 504 / 888 |

Для Classic units включает все блоки, user_bytes исключает блок производителя и трейлеры. Для Type 2 units учитывает только пользовательские страницы начиная с 4. Объём NDEF зависит также от CC и TLV.

SAK указывает совместимость с Classic. Производитель Classic неизвестен. vendor_id берётся только из GET_VERSION (04 — NXP), без проверки подлинности. Для исходной Ultralight без GET_VERSION остаётся Type 2 candidate. Явный legacy-режим доступен после нового scan() при известной модели.

Маска capabilities описывает операции SDK для модели. Права доступа, пароли, блокировки и наличие NDEF не проверяются. После распознавания Classic можно вызвать classic_auth, после распознавания NTAG или EV1 — type2_read без повторного выбора.

```python
tag = reader.identify()
print(tag.model_name, tag.card.uid.hex(), tag.user_bytes, tag.operations)
```

Основания для классификации — [NXP AN10833](https://www.nxp.com/docs/en/application-note/AN10833.pdf), [NTAG21x](https://www.nxp.com/docs/en/data-sheet/NTAG213_215_216.pdf), [Ultralight EV1](https://www.nxp.com/docs/en/data-sheet/MF0ULX1.pdf).
