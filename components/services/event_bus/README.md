# Event Bus

Статическая шина событий для ESP-IDF. Publish/Subscribe, thread-safe, ISR-safe.

## Быстрый старт

```c
#include "event_bus.h"

// Инициализация (первым в main)
event_bus_init();

// Подписка
void my_handler(const app_event_t *event, void *ctx) {
    ESP_LOGI(TAG, "Event: %s", event_bus_type_to_str(event->type));
}
event_bus_subscribe(EVT_TAG_DETECTED, my_handler, NULL);

// Wildcard (получает все события)
event_bus_set_wildcard(all_events_handler, NULL);

// Публикация
app_event_t evt = { .type = EVT_TAG_DETECTED, .source = MODULE_MIFARE };
event_bus_post(&evt);          // асинхронно
event_bus_post_sync(&evt);     // синхронно (блокирует)

// Из ISR
BaseType_t woken = pdFALSE;
event_bus_post_from_isr(&evt, &woken);
portYIELD_FROM_ISR(woken);
```

## Адаптация под новый проект

### 1. Определить типы событий

Редактировать `include/event_types.h`:

```c
typedef enum {
    // События в проекте
    EVT_SENSOR_DATA     = 0x00,
    EVT_BUTTON_PRESS    = 0x01,
    EVT_NETWORK_READY   = 0x02,
    // ...
    EVT_TYPE_MAX              // обязательно последним
} event_type_t;
```

### 2. Определить данные событий

```c
typedef struct {
    float temperature;
    float humidity;
} event_sensor_data_t;

typedef struct {
    event_type_t type;
    module_id_t source;
    union {
        event_sensor_data_t sensor;
        // другие типы данных
        uint8_t raw[32];
    } data;
} app_event_t;
```

### 3. Обновить строковые таблицы

Редактировать `event_defs.c`:

```c
static const char* const s_event_type_names[] = {
    [EVT_SENSOR_DATA]   = "SENSOR_DATA",
    [EVT_BUTTON_PRESS]  = "BUTTON_PRESS",
    // ...
};
```

### 4. Настроить размеры (опционально)

В `event_bus.c`:

```c
#define EVENT_BUS_MAX_SUBSCRIPTIONS  16  // макс. подписок
#define EVENT_BUS_QUEUE_SIZE          8  // размер очереди
#define EVENT_BUS_TASK_STACK_SIZE  4096  // стек диспетчера
```

## API

| Функция | Описание |
|---------|----------|
| `event_bus_init()` | Инициализация |
| `event_bus_subscribe(type, handler, ctx)` | Подписка на тип |
| `event_bus_unsubscribe(type, handler)` | Отписка |
| `event_bus_set_wildcard(handler, ctx)` | Wildcard (все события) |
| `event_bus_post(event)` | Асинхронная публикация |
| `event_bus_post_sync(event)` | Синхронная публикация |
| `event_bus_post_from_isr(event, woken)` | Публикация из ISR |
| `event_bus_get_stats(posted, dropped, watermark)` | Статистика |

## Требования к обработчикам

- **Быстрые** — не блокировать надолго (иначе очередь переполнится)
- **Не модифицировать** event — передаётся `const`
- **Thread-safe** — вызываются в контексте задачи диспетчера

## Потребление ресурсов

| Ресурс | Размер |
|--------|--------|
| Стек диспетчера | 4 KB |
| Буфер очереди | ~600 байт (8 × 72 = 576 байт) |
| Пул подписок | ~200 байт (16 × 12 = 192 байт)|
| **Итого RAM** | **~5 KB** |
