/**
 * @file event_bus.c
 * @brief Реализация централизованной шины событий (без динамической памяти)
 */

#include "event_bus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static const char *TAG = "EVENT_BUS";

// ============ Конфигурация статических размеров ============

/** Максимальное количество подписчиков на один тип события */
#define EVENT_BUS_MAX_SUBSCRIBERS_PER_TYPE  4

/** Максимальное количество wildcard подписчиков */
#define EVENT_BUS_MAX_WILDCARD_SUBSCRIBERS  1

/** Размер очереди событий */
#define EVENT_BUS_QUEUE_SIZE                8

/** Размер стека задачи диспетчера */
#define EVENT_BUS_TASK_STACK_SIZE           4096

/** Приоритет задачи диспетчера */
#define EVENT_BUS_TASK_PRIORITY             5

// ============ Внутренние структуры ============

/**
 * @brief Запись подписчика
 */
typedef struct {
    event_handler_fn handler;
    void *ctx;
    bool active;
} subscriber_t;

/**
 * @brief Список подписчиков на один тип события (статический)
 */
typedef struct {
    subscriber_t subscribers[EVENT_BUS_MAX_SUBSCRIBERS_PER_TYPE];
    size_t count;
} subscriber_list_t;

/**
 * @brief Список wildcard подписчиков (статический)
 */
typedef struct {
    subscriber_t subscribers[EVENT_BUS_MAX_WILDCARD_SUBSCRIBERS];
    size_t count;
} wildcard_list_t;

/**
 * @brief Состояние шины событий
 */
typedef struct {
    bool initialized;
    
    // Очередь событий (статический буфер)
    StaticQueue_t queue_storage;
    uint8_t queue_buffer[EVENT_BUS_QUEUE_SIZE * sizeof(app_event_t)];
    QueueHandle_t event_queue;
    
    // Подписчики по типам событий
    subscriber_list_t type_subscribers[EVT_TYPE_MAX];
    
    // Wildcard подписчики (получают все события)
    wildcard_list_t wildcard_subscribers;
    
    // Мьютекс для защиты списков подписчиков (статический)
    StaticSemaphore_t mutex_storage;
    SemaphoreHandle_t subscribers_mutex;
    
    // Задача диспетчера (статический стек)
    StaticTask_t task_storage;
    StackType_t task_stack[EVENT_BUS_TASK_STACK_SIZE / sizeof(StackType_t)];
    TaskHandle_t dispatcher_task;
    
    // Статистика
    uint32_t events_posted;
    uint32_t events_dropped;
    size_t queue_high_watermark;
    
    // Логирование
    //bool logging_enabled;
} event_bus_state_t;

static event_bus_state_t s_bus = {0};

// ============ Строковые представления ============

static const char* const s_event_type_names[] = {
    [EVT_TAG_DETECTED]        = "TAG_DETECTED",
    [EVT_TAG_LOST]            = "TAG_LOST",
    [EVT_SENSOR_VOLTAGE]      = "SENSOR_VOLTAGE",
    [EVT_SENSOR_TEMPERATURE]  = "SENSOR_TEMPERATURE",
    [EVT_SENSOR_GENERIC]      = "SENSOR_GENERIC",
    [EVT_INPUT_BUTTON_PRESS]  = "BUTTON_PRESS",
    [EVT_INPUT_BUTTON_RELEASE]= "BUTTON_RELEASE",
    [EVT_INPUT_BUTTON_LONG]   = "BUTTON_LONG",
    [EVT_SYSTEM_ERROR]        = "SYSTEM_ERROR",
    [EVT_SYSTEM_WARNING]      = "SYSTEM_WARNING",
    [EVT_SYSTEM_RESTART_REQ]  = "RESTART_REQ",
    [EVT_OTA_UPDATE_REQ]      = "OTA_UPDATE_REQ",
    [EVT_COMM_RS485_RX]       = "RS485_RX",
    [EVT_COMM_RS485_TX]       = "RS485_TX",
};

static const char* const s_module_names[] = {
    [MODULE_CORE]         = "CORE",
    [MODULE_MIFARE]       = "MIFARE",
    [MODULE_BLE]          = "BLE",
    [MODULE_EMMARINE]     = "EMMARINE",
    [MODULE_WIFI]         = "WIFI",
    [MODULE_WEBSERVER]    = "WEBSERVER",
    [MODULE_RS485]        = "RS485",
    [MODULE_LEDSTRIP]     = "LEDSTRIP",
    [MODULE_BUZZER]       = "BUZZER",
    [MODULE_IO]           = "IO",
    [MODULE_VIN]          = "VIN",
    [MODULE_ONEWIRE]      = "ONEWIRE",
    [MODULE_SETTINGS]     = "SETTINGS",
    [MODULE_EVENT_BUS]    = "EVENT_BUS",
    [MODULE_CONSOLE]      = "CONSOLE",
    [MODULE_FACTORY]      = "FACTORY",
};

// ============ Вспомогательные функции ============

// static uint32_t get_timestamp_ms(void)
// {
//     return (uint32_t)(esp_timer_get_time() / 1000ULL);
// }

static void subscriber_list_reset(subscriber_list_t *list)
{
    memset(list->subscribers, 0, sizeof(list->subscribers));
    list->count = 0;
}

static esp_err_t subscriber_list_add(subscriber_list_t *list, event_handler_fn handler, void *ctx)
{
    // Поиск свободного слота или существующей записи
    for (size_t i = 0; i < EVENT_BUS_MAX_SUBSCRIBERS_PER_TYPE; i++) {
        // Проверка на дубликат
        if (list->subscribers[i].active && 
            list->subscribers[i].handler == handler && 
            list->subscribers[i].ctx == ctx) {
            return ESP_OK; // Уже подписан
        }
        
        if (!list->subscribers[i].active) {
            list->subscribers[i].handler = handler;
            list->subscribers[i].ctx = ctx;
            list->subscribers[i].active = true;
            list->count++;
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

static esp_err_t subscriber_list_remove(subscriber_list_t *list, event_handler_fn handler)
{
    for (size_t i = 0; i < EVENT_BUS_MAX_SUBSCRIBERS_PER_TYPE; i++) {
        if (list->subscribers[i].active && list->subscribers[i].handler == handler) {
            list->subscribers[i].active = false;
            list->subscribers[i].handler = NULL;
            list->subscribers[i].ctx = NULL;
            list->count--;
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

static void dispatch_to_subscribers(const subscriber_list_t *list, const app_event_t *event)
{
    for (size_t i = 0; i < EVENT_BUS_MAX_SUBSCRIBERS_PER_TYPE; i++) {
        if (list->subscribers[i].active && list->subscribers[i].handler != NULL) {
            list->subscribers[i].handler(event, list->subscribers[i].ctx);
        }
    }
}

static void wildcard_list_reset(wildcard_list_t *list)
{
    memset(list->subscribers, 0, sizeof(list->subscribers));
    list->count = 0;
}

static esp_err_t wildcard_list_add(wildcard_list_t *list, event_handler_fn handler, void *ctx)
{
    for (size_t i = 0; i < EVENT_BUS_MAX_WILDCARD_SUBSCRIBERS; i++) {
        // Проверка на дубликат
        if (list->subscribers[i].active && 
            list->subscribers[i].handler == handler && 
            list->subscribers[i].ctx == ctx) {
            return ESP_OK;
        }
        
        if (!list->subscribers[i].active) {
            list->subscribers[i].handler = handler;
            list->subscribers[i].ctx = ctx;
            list->subscribers[i].active = true;
            list->count++;
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

static esp_err_t wildcard_list_remove(wildcard_list_t *list, event_handler_fn handler)
{
    for (size_t i = 0; i < EVENT_BUS_MAX_WILDCARD_SUBSCRIBERS; i++) {
        if (list->subscribers[i].active && list->subscribers[i].handler == handler) {
            list->subscribers[i].active = false;
            list->subscribers[i].handler = NULL;
            list->subscribers[i].ctx = NULL;
            list->count--;
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

static void dispatch_to_wildcard(const wildcard_list_t *list, const app_event_t *event)
{
    for (size_t i = 0; i < EVENT_BUS_MAX_WILDCARD_SUBSCRIBERS; i++) {
        if (list->subscribers[i].active && list->subscribers[i].handler != NULL) {
            list->subscribers[i].handler(event, list->subscribers[i].ctx);
        }
    }
}

// ============ Задача диспетчера ============

static void event_dispatcher_task(void *arg)
{
    (void)arg;
    app_event_t event;
    
    ESP_LOGI(TAG, "Dispatcher task started");
    
    for (;;) {
        if (xQueueReceive(s_bus.event_queue, &event, portMAX_DELAY) == pdTRUE) {
            
            // Логирование
            // if (s_bus.logging_enabled) {
            //     ESP_LOGI(TAG, "Event: %s (0x%02X) @ %lu ms",
            //              event_bus_type_to_str(event.type),
            //              event.type,
            //              (unsigned long)event.timestamp);
            // }
            
            // Захват мьютекса для безопасного доступа к спискам
            if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                
                // Отправка wildcard подписчикам
                dispatch_to_wildcard(&s_bus.wildcard_subscribers, &event);
                
                // Отправка подписчикам конкретного типа
                if (event.type < EVT_TYPE_MAX) {
                    dispatch_to_subscribers(&s_bus.type_subscribers[event.type], &event);
                }
                
                xSemaphoreGive(s_bus.subscribers_mutex);
            } else {
                ESP_LOGW(TAG, "Failed to acquire mutex for event dispatch");
            }
            
            // Обновление watermark
            UBaseType_t spaces = uxQueueSpacesAvailable(s_bus.event_queue);
            size_t used = EVENT_BUS_QUEUE_SIZE - spaces;
            if (used > s_bus.queue_high_watermark) {
                s_bus.queue_high_watermark = used;
            }
        }
    }
}

// ============ Публичный API ============

esp_err_t event_bus_init(void)
{
    event_bus_config_t config = EVENT_BUS_CONFIG_DEFAULT();
    return event_bus_init_with_config(&config);
}

esp_err_t event_bus_init_with_config(const event_bus_config_t *config)
{
    if (s_bus.initialized) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }
    
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    // Сброс состояния
    memset(&s_bus, 0, sizeof(s_bus));
    //s_bus.logging_enabled = config->enable_logging;
    
    // Создание статической очереди событий
    s_bus.event_queue = xQueueCreateStatic(
        EVENT_BUS_QUEUE_SIZE,
        sizeof(app_event_t),
        s_bus.queue_buffer,
        &s_bus.queue_storage
    );
    if (s_bus.event_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create event queue");
        return ESP_ERR_NO_MEM;
    }
    
    // Создание статического мьютекса
    s_bus.subscribers_mutex = xSemaphoreCreateMutexStatic(&s_bus.mutex_storage);
    if (s_bus.subscribers_mutex == NULL) {
        ESP_LOGE(TAG, "Failed to create mutex");
        return ESP_ERR_NO_MEM;
    }
    
    // Инициализация списков подписчиков
    for (int i = 0; i < EVT_TYPE_MAX; i++) {
        subscriber_list_reset(&s_bus.type_subscribers[i]);
    }
    wildcard_list_reset(&s_bus.wildcard_subscribers);
    
    // Создание статической задачи диспетчера
    s_bus.dispatcher_task = xTaskCreateStatic(
        event_dispatcher_task,
        "evt_dispatch",
        EVENT_BUS_TASK_STACK_SIZE / sizeof(StackType_t),
        NULL,
        EVENT_BUS_TASK_PRIORITY,
        s_bus.task_stack,
        &s_bus.task_storage
    );
    
    if (s_bus.dispatcher_task == NULL) {
        ESP_LOGE(TAG, "Failed to create dispatcher task");
        return ESP_ERR_NO_MEM;
    }
    
    s_bus.initialized = true;
    // ESP_LOGI(TAG, "Initialized (queue=%d, max_subs=%d, static memory)", 
    //          EVENT_BUS_QUEUE_SIZE, EVENT_BUS_MAX_SUBSCRIBERS_PER_TYPE);
    
    return ESP_OK;
}

esp_err_t event_bus_deinit(void)
{
    if (!s_bus.initialized) {
        return ESP_OK;
    }
    
    // Остановка задачи
    if (s_bus.dispatcher_task != NULL) {
        vTaskDelete(s_bus.dispatcher_task);
        s_bus.dispatcher_task = NULL;
    }
    
    // Статические ресурсы не нужно освобождать,
    // просто сбрасываем состояние
    s_bus.event_queue = NULL;
    s_bus.subscribers_mutex = NULL;
    
    // Сброс списков подписчиков
    for (int i = 0; i < EVT_TYPE_MAX; i++) {
        subscriber_list_reset(&s_bus.type_subscribers[i]);
    }
    wildcard_list_reset(&s_bus.wildcard_subscribers);
    
    s_bus.initialized = false;
    ESP_LOGI(TAG, "Deinitialized");
    
    return ESP_OK;
}

esp_err_t event_bus_subscribe(event_type_t type, event_handler_fn handler, void *ctx)
{
    if (!s_bus.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (handler == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (type >= EVT_TYPE_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    
    esp_err_t result = ESP_FAIL;
    
    if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        result = subscriber_list_add(&s_bus.type_subscribers[type], handler, ctx);
        xSemaphoreGive(s_bus.subscribers_mutex);
    } else {
        return ESP_ERR_TIMEOUT;
    }
    
    if (result == ESP_OK) {
        ESP_LOGD(TAG, "Subscribed to %s (0x%02X)", event_bus_type_to_str(type), type);
    }
    
    return result;
}

esp_err_t event_bus_subscribe_multiple(const event_type_t *types, size_t count,
                                       event_handler_fn handler, void *ctx)
{
    if (types == NULL || count == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    
    for (size_t i = 0; i < count; i++) {
        esp_err_t err = event_bus_subscribe(types[i], handler, ctx);
        if (err != ESP_OK) {
            // Откат предыдущих подписок при ошибке
            for (size_t j = 0; j < i; j++) {
                event_bus_unsubscribe(types[j], handler);
            }
            return err;
        }
    }
    
    return ESP_OK;
}

esp_err_t event_bus_subscribe_all(event_handler_fn handler, void *ctx)
{
    if (!s_bus.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (handler == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    esp_err_t result = ESP_FAIL;
    
    if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        result = wildcard_list_add(&s_bus.wildcard_subscribers, handler, ctx);
        xSemaphoreGive(s_bus.subscribers_mutex);
    } else {
        return ESP_ERR_TIMEOUT;
    }
    
    if (result == ESP_OK) {
        ESP_LOGD(TAG, "Subscribed to ALL events");
    }
    
    return result;
}

esp_err_t event_bus_unsubscribe(event_type_t type, event_handler_fn handler)
{
    if (!s_bus.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (type >= EVT_TYPE_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    
    esp_err_t result = ESP_FAIL;
    
    if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        result = subscriber_list_remove(&s_bus.type_subscribers[type], handler);
        xSemaphoreGive(s_bus.subscribers_mutex);
    } else {
        return ESP_ERR_TIMEOUT;
    }
    
    return result;
}

esp_err_t event_bus_unsubscribe_all(event_handler_fn handler)
{
    if (!s_bus.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        // Удаление из всех типов
        for (int i = 0; i < EVT_TYPE_MAX; i++) {
            subscriber_list_remove(&s_bus.type_subscribers[i], handler);
        }
        // Удаление из wildcard
        wildcard_list_remove(&s_bus.wildcard_subscribers, handler);
        xSemaphoreGive(s_bus.subscribers_mutex);
    } else {
        return ESP_ERR_TIMEOUT;
    }
    
    return ESP_OK;
}

esp_err_t event_bus_post(const app_event_t *event)
{
    if (!s_bus.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (event == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    app_event_t evt_copy = *event;
    
    // Автозаполнение timestamp
    // if (evt_copy.timestamp == 0) {
    //     evt_copy.timestamp = get_timestamp_ms();
    // }
    
    // Попытка отправки в очередь
    if (xQueueSend(s_bus.event_queue, &evt_copy, pdMS_TO_TICKS(10)) != pdTRUE) {
        s_bus.events_dropped++;
        ESP_LOGW(TAG, "Queue full, event %s dropped (total dropped: %lu)",
                 event_bus_type_to_str(event->type),
                 (unsigned long)s_bus.events_dropped);
        return ESP_ERR_TIMEOUT;
    }
    
    s_bus.events_posted++;
    return ESP_OK;
}

BaseType_t event_bus_post_from_isr(const app_event_t *event, 
                                   BaseType_t *pxHigherPriorityTaskWoken)
{
    if (!s_bus.initialized || event == NULL) {
        return pdFALSE;
    }
    
    app_event_t evt_copy = *event;
    // if (evt_copy.timestamp == 0) {
    //     evt_copy.timestamp = get_timestamp_ms();
    // }
    
    BaseType_t result = xQueueSendFromISR(s_bus.event_queue, &evt_copy, pxHigherPriorityTaskWoken);
    
    if (result == pdTRUE) {
        s_bus.events_posted++;
    } else {
        s_bus.events_dropped++;
    }
    
    return result;
}

esp_err_t event_bus_post_sync(const app_event_t *event)
{
    if (!s_bus.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (event == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    app_event_t evt_copy = *event;
    // if (evt_copy.timestamp == 0) {
    //     evt_copy.timestamp = get_timestamp_ms();
    // }
    
    if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        
        // Логирование
        // if (s_bus.logging_enabled) {
        //     ESP_LOGI(TAG, "Event (sync): %s (0x%02X) @ %lu ms",
        //              event_bus_type_to_str(evt_copy.type),
        //              evt_copy.type,
        //              (unsigned long)evt_copy.timestamp);
        // }
        
        // Отправка wildcard подписчикам
        dispatch_to_wildcard(&s_bus.wildcard_subscribers, &evt_copy);
        
        // Отправка подписчикам конкретного типа
        if (evt_copy.type < EVT_TYPE_MAX) {
            dispatch_to_subscribers(&s_bus.type_subscribers[evt_copy.type], &evt_copy);
        }
        
        xSemaphoreGive(s_bus.subscribers_mutex);
        s_bus.events_posted++;
    } else {
        return ESP_ERR_TIMEOUT;
    }
    
    return ESP_OK;
}

size_t event_bus_get_subscriber_count(event_type_t type)
{
    if (!s_bus.initialized || type >= EVT_TYPE_MAX) {
        return 0;
    }
    return s_bus.type_subscribers[type].count;
}

void event_bus_get_stats(uint32_t *events_posted, uint32_t *events_dropped,
                         size_t *queue_high_watermark)
{
    if (events_posted != NULL) {
        *events_posted = s_bus.events_posted;
    }
    if (events_dropped != NULL) {
        *events_dropped = s_bus.events_dropped;
    }
    if (queue_high_watermark != NULL) {
        *queue_high_watermark = s_bus.queue_high_watermark;
    }
}

void event_bus_reset_stats(void)
{
    s_bus.events_posted = 0;
    s_bus.events_dropped = 0;
    s_bus.queue_high_watermark = 0;
}

// void event_bus_set_logging(bool enable)
// {
//     s_bus.logging_enabled = enable;
// }

const char* event_bus_type_to_str(event_type_t type)
{
    if (type < sizeof(s_event_type_names) / sizeof(s_event_type_names[0]) 
        && s_event_type_names[type] != NULL) {
        return s_event_type_names[type];
    }
    return "UNKNOWN";
}

const char* event_bus_module_to_str(module_id_t module)
{
    if (module < MODULE_MAX && s_module_names[module] != NULL) {
        return s_module_names[module];
    }
    return "UNKNOWN";
}
