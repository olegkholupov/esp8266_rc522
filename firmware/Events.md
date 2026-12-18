# Firmware 0.11.0 · События считывателя

Подписка запускает автоматический опрос в NONOS SDK. Приложение вызывает waitEvent вместо Scan. На UART используется запрос следующего события, чтобы асинхронные кадры не смешивались с ответами существующих клиентов. Подписку открывают явно. До открытия опрос выключен. Для одного дескриптора SDK нужен один владелец, например рабочий поток приложения.

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Empty: WATCH_BEGIN
    Empty --> Present: N одинаковых UID / CardInserted
    Present --> Present: N подтверждений другого UID / CardChanged
    Present --> Empty: M ответов NO_CARD / CardRemoved
    Empty --> Empty: Ошибка RF / ReaderError
    Present --> Present: Ошибка RF / ReaderError
    Empty --> Idle: Завершение подписки
    Present --> Idle: Завершение подписки
```

WATCH_BEGIN использует одиночный Scan. С версии 0.12.0 [WATCH_MULTI](Inventory.md) отслеживает несколько карт. При коллизии или ошибке транспортного обмена с картой серия подтверждений сбрасывается, последнее устойчивое присутствие сохраняется. Одинаковые ошибки подавляются до успешного ответа, NO_CARD или смены кода. Смена UID до подтверждения удаления даёт одно CardChanged. После подтверждения удаления очередное появление даёт CardInserted.

## Настройки

Вкладка «Конфигурация» в ESP-RC Flasher 0.11.0. Интервал от 100 до 2000 мс с шагом 10 мс. Появление и удаление от 1 до 10 последовательных наблюдений. Заводские значения 250 мс, 2 и 3. Интервал задаёт минимальное время между началами сканирований. Ожидание занятого радиомодуля увеличивает интервал.

В NPART схема 1, TLV 11 типа 2, длина 3 байта. Поля interval_10ms, insert_count, remove_count. Старые слоты без ключа используют заводские значения. Изменения применяются к RAM, сохранение через штатный CFG_SAVE. Откат RAM через CFG_RELOAD. Сохранение не требуется для запуска подписки. Формат файла esp-rc-config/3 включает три поля опроса. При импорте /1 и /2 параметры опроса сохраняются.

## SDK

```cpp
rfid::Reader reader("COM7");
reader.watchBegin();
for (;;) {
    auto event = reader.waitEvent(1000);
    if (event.kind == RFID_READER_DISCONNECTED) break;
    if (event.kind == RFID_EVENT_NONE) continue;
    // Dispatch to the application. Check overflow and sequence continuity.
}
```

C API rfid_watch_begin, rfid_wait_event_v1, rfid_watch_end, rfid_poll_get_v1, rfid_poll_apply_v1. C++ watchBegin, waitEvent, watchEnd, polling, applyPolling. В C и C++ интервал задан в десятках мс, в Python apply_polling и C# ApplyPolling принимают мс. Для Python используются watch_begin, wait_event, watch_end. Для C# WatchBegin, WaitEvent, WatchEnd.

```powershell
./build-qt/portable/esp-rc-cli.exe watch --simulate
./build-qt/portable/esp-rc-cli.exe watch --port COM7
```

## Бинарные команды

| Код | Операция | Данные |
|---|---|---|
| 0x060C | POLL_GET | Ответ 3 байта |
| 0x060D | POLL_APPLY | Запрос 3 байта |
| 0x060E | CFG_APPLY_ALL | Конфигурация v1, LED, опрос |
| 0x0700 | WATCH_BEGIN | Очистка очереди и старт |
| 0x0701 | WATCH_NEXT | Ответ 32 байта |
| 0x0702 | WATCH_END | Завершение |

В ответе kind и overflow по байту, sequence uint16, uptime_ms uint32, error uint16, предыдущая длина и 10 байт UID, новая длина и 10 байт UID. Целые поля little-endian. События 1, 2, 3 и 6 соответствуют CardInserted, CardRemoved, CardChanged и ReaderError. Нулевой тип означает отсутствие события. ReaderConnected (4) формируется SDK после подтверждения подписки, ReaderDisconnected (5) после ошибки ввода-вывода или тайм-аута транспорта. Для восстановления соединения заново откройте выбранный порт и подпишитесь.

Очередь RAM на восемь записей вытесняет старейшую запись. Следующая выдача помечается overflow. При пропуске номера или переполнении заново начните подписку для синхронизации. Доставка без подтверждения, повторное чтение уже выданного события не предусмотрено. После 10 секунд без WATCH_NEXT подписка истекает. Следующий вызов возвращает 0x0801. Тайм-аут ожидания события ограничивает повторы запросов, один запрос может дополнительно ждать до секунды. Ручная команда карты, сброс MFRC522, вход в Lab или перезагрузка завершают подписку. Опрос не сохраняется при перезагрузке. В симуляторе время опроса продвигают обращения SDK.
