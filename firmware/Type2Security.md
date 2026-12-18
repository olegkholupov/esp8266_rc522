# Firmware 0.15.0 · защита NTAG и Ultralight

Поддерживаются NTAG213/215/216 и Ultralight EV1 MF0UL11/21. Для исходной Ultralight вызовите scan() и type2_info(legacy=True) только при известной модели. Доступна диагностика статических блокировок. PWD, PACK, конфигурация и счётчики требуют подтверждённого GET_VERSION.

```mermaid
sequenceDiagram
    participant App as Приложение
    participant SDK as C SDK
    participant FW as Firmware
    participant PICC as Метка
    App->>SDK: identify()
    SDK->>FW: CARD_IDENTIFY
    FW->>PICC: SELECT, GET_VERSION
    FW-->>SDK: UID и профиль
    SDK-->>App: Идентификация
    opt Требуется защищённый доступ
        App->>SDK: type2_auth(password)
        SDK->>FW: T2_AUTH
        FW->>PICC: PWD_AUTH
        FW-->>SDK: PACK либо ошибка
        SDK-->>App: Проверить PACK
    end
    App->>SDK: type2_security()
    SDK->>FW: T2_FAST, страница 2
    SDK->>FW: T2_SECURITY
    FW->>PICC: FAST_READ до CFG1 включительно
    FW-->>SDK: Блокировки и конфигурация
    SDK-->>App: Права и карта блокировок
```

| Команда | Аргументы | Результат |
|---|---|---|
| 0409 SECURITY | нет | 8 байт CFG0/1, перед ними 4 байта динамических блокировок при наличии |
| 040A TEARING | индекс 0…2 | статус EV1, BDh означает корректное завершение |
| 040B INCREMENT | индекс, приращение uint24 LE | ACK EV1 |
| 040C PASSWORD | 4 байта | ACK |
| 040D PACK | 2 байта | ACK |
| 040E POLICY | поле, ожидаемый байт, новый байт | ACK |
| 040F LOCK | первая и последняя страницы включительно | ACK |

C API — rfid_type2_security_get_v1, rfid_type2_policy_v1, rfid_type2_password_v1, rfid_type2_pack_v1, rfid_type2_increment_v1, rfid_type2_tearing_v1, rfid_type2_lock_permanent_v1. В C++ используйте type2Security(), в C# Type2Security(). Все обёртки используют C SDK.

```python
tag = reader.identify()
if tag.model_name == "NTAG216" and tag.card.uid == expected_uid:
    state = reader.type2_security()
    locked = [p for p in range(4, state.last_page + 1) if state.is_locked(p)]
    print(state.auth0, state.auth_limit, locked)
```

Бит p%8 байта locked[p/8] относится к странице p. Карта фиксирует аппаратные блокировки, не учитывает пароль. Чтение конфигурации может требовать аутентификации. При отказе SDK возвращает ошибку, не подставляет открытые права. Снимок объединяет два чтения. Не разделяйте один handle между потоками.

## Ограничения записи

* Проверяйте UID перед изменениями. Для POLICY, PASSWORD, PACK и LOCK требуется успешный PWD_AUTH в текущей сессии. Сверяйте PACK в приложении. После смены пароля или PACK заново выберите карту и проверьте новую пару. Это отдельные записи без атомарного отката. USB Serial и радиоканал не обеспечивают конфиденциальность этих данных.
* POLICY изменяет один байт с проверкой ожидаемого значения и контрольным чтением через SDK. Поле 0 — AUTH0 (4…последняя пользовательская страница или FF для отключения). Поле 1 — ACCESS. Бит 7 задаёт защиту чтения, младшие три бита — AUTHLIM. Значение 0 отключает лимит. Исчерпание лимита может навсегда закрыть защищённую область. CFGLCK только читается. На NTAG биты 4 и 3 управляют NFC-счётчиком и защитой его чтения.
* LOCK необратимо устанавливает один бит с последующей проверкой. Страницы 4…15 блокируются по одной. Начиная с 16 шаг равен 2 для MF0UL21 и NTAG213, 16 для NTAG215/216. Последняя группа заканчивается на последней пользовательской странице. Неполные группы отклоняются. Запись битов замораживания и CC через LOCK запрещена.
* EV1 поддерживает три независимых 24-битных счётчика. На NTAG только индекс 2, автоматическое увеличение при первом READ или FAST_READ за сеанс, если функция включена. Диагностика тоже может увеличить его. После тайм-аута не повторяйте изменение вслепую. Перечитайте состояние. При неизвестном пароле избегайте повторных попыток.
* tests/security_stand.py читает 20 снимков за один выбор NTAG216. Пароли не передаются. Необратимые операции проверяются в tests/security.cpp только на симуляторе.

Источники — [NXP NTAG21x](https://www.nxp.com/docs/en/data-sheet/NTAG213_215_216.pdf) и [NXP MF0ULx1](https://www.nxp.com/docs/en/data-sheet/MF0ULX1.pdf).
