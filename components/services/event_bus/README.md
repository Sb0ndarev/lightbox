# Event Bus Component

Централизованная шина событий для межмодульного взаимодействия в системе RFID-считывателя.

## Назначение

Event Bus обеспечивает:
- **Слабую связанность** — модули не знают друг о друге
- **Publish/Subscribe** — источники публикуют события, потребители подписываются
- **Thread-safety** — безопасная работа из любого контекста, включая ISR
- **Асинхронную доставку** — события обрабатываются в отдельной задаче

## Быстрый старт

### Инициализация

```c
#include "event_bus.h"

// В main или rfid_reader_init()
event_bus_init();  // или с конфигурацией:

event_bus_config_t cfg = EVENT_BUS_CONFIG_DEFAULT();
cfg.queue_size = 32;
cfg.enable_logging = true;
event_bus_init_with_config(&cfg);
```

### Подписка на события

```c
void my_tag_handler(const app_event_t *event, void *ctx) {
    const rfid_sensor_t *tag = &event->data.tag.tag;
    ESP_LOGI(TAG, "Tag detected: UID=%016llX family=%d", 
             tag->uid, tag->family);
}

// Подписка на один тип
event_bus_subscribe(EVT_TAG_DETECTED, my_tag_handler, NULL);

// Подписка на несколько типов
event_type_t types[] = {EVT_TAG_DETECTED, EVT_TAG_LOST};
event_bus_subscribe_multiple(types, 2, my_tag_handler, NULL);

// Подписка на ВСЕ события (для логирования/мониторинга)
event_bus_subscribe_all(my_logger, NULL);
```

### Публикация событий

```c
// Способ 1: Ручное создание структуры
app_event_t evt = {
    .type = EVT_TAG_DETECTED,
    .data.tag.tag = my_rfid_sensor,
};
event_bus_post(&evt);

// Способ 2: Использование макросов
event_bus_post(&EVENT_TAG(EVT_TAG_DETECTED, my_rfid_sensor));
event_bus_post(&EVENT_BUZZER(BUZZER_PATTERN_SHORT_BEEP));
event_bus_post(&EVENT_LED(LED_PATTERN_BLINK_3X, 0x00FF00, 0));
event_bus_post(&EVENT_RELAY(0, true, 5000));  // Реле 0 вкл на 5 сек

// Из ISR
BaseType_t woken = pdFALSE;
event_bus_post_from_isr(&evt, &woken);
portYIELD_FROM_ISR(woken);

// Синхронная отправка (блокирующая)
event_bus_post_sync(&evt);
```

## Типы событий

| Категория | События | Описание |
|-----------|---------|----------|
| **Tag** | `EVT_TAG_DETECTED`, `EVT_TAG_LOST`, `EVT_TAG_UPDATED` | Метки RFID |
| **Sensor** | `EVT_SENSOR_VOLTAGE`, `EVT_SENSOR_TEMPERATURE` | Показания датчиков |
| **Input** | `EVT_INPUT_BUTTON_PRESS`, `EVT_INPUT_BUTTON_RELEASE` | Кнопки/входы |
| **Action** | `EVT_ACTION_LED`, `EVT_ACTION_BUZZER`, `EVT_ACTION_RELAY` | Команды исполнителям |
| **System** | `EVT_SYSTEM_ERROR`, `EVT_SYSTEM_INIT_COMPLETE` | Системные события |
| **Comm** | `EVT_COMM_WIFI_*`, `EVT_COMM_RS485_*` | Коммуникации |

## Интеграция с существующими модулями

### Считыватель EM-Marine

```c
// emmarine.c
#include "event_bus.h"

void em_newTag_Handler(uint64_t tag) {
    rfid_sensor_t sensor = {
        .family = SENSOR_FAMILY_EM,
        .subtype = EM_4100,
        .uid = tag,
    };
    
    app_event_t evt = EVENT_TAG(EVT_TAG_DETECTED, sensor);
    event_bus_post(&evt);
}
```

### Buzzer как потребитель

```c
// buzzer.c
#include "event_bus.h"

static void buzzer_event_handler(const app_event_t *event, void *ctx) {
    buzzer_play_pattern(event->data.buzzer.pattern);
}

void buzzer_init(void) {
    // ... hardware init ...
    event_bus_subscribe(EVT_ACTION_BUZZER, buzzer_event_handler, NULL);
}
```

## Отладка

```c
// Включить логирование всех событий
event_bus_set_logging(true);

// Получить статистику
uint32_t posted, dropped;
size_t watermark;
event_bus_get_stats(&posted, &dropped, &watermark);
ESP_LOGI(TAG, "Events: posted=%lu, dropped=%lu, queue_max=%zu",
         posted, dropped, watermark);

// Имена для отладки
const char *name = event_bus_type_to_str(EVT_TAG_DETECTED);
// -> "TAG_DETECTED"
```

## Порядок инициализации

```c
void rfid_reader_init(void) {
    settings_init();
    
    // 1. Шина событий (ПЕРВЫМ!)
    event_bus_init();
    
    // 2. Исполнители (подписываются на ACTION события)
    ledstrip_init();
    buzzer_init();
    
    // 3. Сенсоры (публикуют SENSOR события)
    vin_measure_init();
    onewire_init();
    
    // 4. Считыватели (публикуют TAG события)
    mifare_init();
    emmarine_init();
    ble_rfid_init();
    
    // 5. Остальное
    wifi_init();
    webInterface_start();
}
```

## Конфигурация

```c
event_bus_config_t cfg = {
    .queue_size = 16,        // Размер очереди событий
    .max_subscribers = 8,    // Макс. подписчиков на тип
    .task_stack_size = 4096, // Стек задачи диспетчера
    .task_priority = 5,      // Приоритет диспетчера
    .enable_logging = false, // Логирование
};
```

## Thread Safety

- `event_bus_post()` — безопасен из любой задачи
- `event_bus_post_from_isr()` — безопасен из ISR
- `event_bus_subscribe/unsubscribe()` — безопасны, используют мьютекс
- Обработчики вызываются последовательно в контексте задачи диспетчера
