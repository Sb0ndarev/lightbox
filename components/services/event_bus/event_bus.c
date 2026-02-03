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

/** Максимальное количество подписчиков в глобальном пуле */
#define EVENT_BUS_MAX_SUBSCRIPTIONS         16

/** Размер очереди событий */
#define EVENT_BUS_QUEUE_SIZE                8

/** Размер стека задачи диспетчера */
#define EVENT_BUS_TASK_STACK_SIZE           4096

/** Приоритет задачи диспетчера */
#define EVENT_BUS_TASK_PRIORITY             5

// ============ Внутренние структуры ============

/**
 * @brief Запись подписчика в глобальном пуле
 */
typedef struct {
    event_type_t type;          ///< Тип события
    event_handler_fn handler;   ///< Обработчик
    void *ctx;                  ///< Контекст пользователя
} subscription_t;

/**
 * @brief Один wildcard подписчик (получает все события)
 */
typedef struct {
    event_handler_fn handler;
    void *ctx;
} wildcard_subscriber_t;

/**
 * @brief Состояние шины событий
 */
typedef struct {
    bool initialized;
    
    // Очередь событий (статический буфер)
    StaticQueue_t queue_storage;
    uint8_t queue_buffer[EVENT_BUS_QUEUE_SIZE * sizeof(app_event_t)];
    QueueHandle_t event_queue;
    
    // Глобальный пул подписчиков
    subscription_t subscriptions[EVENT_BUS_MAX_SUBSCRIPTIONS];
    size_t subscription_count;
    
    // Wildcard подписчик (один)
    wildcard_subscriber_t wildcard;
    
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
} event_bus_state_t;

static event_bus_state_t s_bus = {0};

// ============ Вспомогательные функции ============

/**
 * @brief Добавить подписку в пул
 */
static esp_err_t pool_add(event_type_t type, event_handler_fn handler, void *ctx)
{
    // Проверка на дубликат
    for (size_t i = 0; i < s_bus.subscription_count; i++) {
        if (s_bus.subscriptions[i].type == type &&
            s_bus.subscriptions[i].handler == handler &&
            s_bus.subscriptions[i].ctx == ctx) {
            return ESP_OK; // Уже подписан
        }
    }
    
    // Добавление новой подписки
    if (s_bus.subscription_count >= EVENT_BUS_MAX_SUBSCRIPTIONS) {
        return ESP_ERR_NO_MEM;
    }
    
    s_bus.subscriptions[s_bus.subscription_count].type = type;
    s_bus.subscriptions[s_bus.subscription_count].handler = handler;
    s_bus.subscriptions[s_bus.subscription_count].ctx = ctx;
    s_bus.subscription_count++;
    
    return ESP_OK;
}

/**
 * @brief Удалить подписку из пула
 */
static esp_err_t pool_remove(event_type_t type, event_handler_fn handler)
{
    for (size_t i = 0; i < s_bus.subscription_count; i++) {
        if (s_bus.subscriptions[i].type == type &&
            s_bus.subscriptions[i].handler == handler) {
            // Сдвигаем последний элемент на место удаляемого
            s_bus.subscription_count--;
            if (i < s_bus.subscription_count) {
                s_bus.subscriptions[i] = s_bus.subscriptions[s_bus.subscription_count];
            }
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

/**
 * @brief Подсчёт подписчиков на тип события
 */
static size_t pool_count_for_type(event_type_t type)
{
    size_t count = 0;
    for (size_t i = 0; i < s_bus.subscription_count; i++) {
        if (s_bus.subscriptions[i].type == type) {
            count++;
        }
    }
    return count;
}

/**
 * @brief Отправка события всем подписчикам указанного типа
 */
static void dispatch_event(const app_event_t *event)
{
    // Wildcard подписчик
    if (s_bus.wildcard.handler != NULL) {
        s_bus.wildcard.handler(event, s_bus.wildcard.ctx);
    }
    
    // Подписчики конкретного типа
    for (size_t i = 0; i < s_bus.subscription_count; i++) {
        if (s_bus.subscriptions[i].type == event->type) {
            s_bus.subscriptions[i].handler(event, s_bus.subscriptions[i].ctx);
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
            
            // Захват мьютекса для безопасного доступа к подписчикам
            if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                
                dispatch_event(&event);
                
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
    
    // Пул подписчиков и wildcard уже обнулены через memset
    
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
        result = pool_add(type, handler, ctx);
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

esp_err_t event_bus_set_wildcard(event_handler_fn handler, void *ctx)
{
    if (!s_bus.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        s_bus.wildcard.handler = handler;
        s_bus.wildcard.ctx = ctx;
        xSemaphoreGive(s_bus.subscribers_mutex);
    } else {
        return ESP_ERR_TIMEOUT;
    }
    
    ESP_LOGD(TAG, "Wildcard subscriber %s", handler ? "set" : "cleared");
    return ESP_OK;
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
        result = pool_remove(type, handler);
        xSemaphoreGive(s_bus.subscribers_mutex);
    } else {
        return ESP_ERR_TIMEOUT;
    }
    
    return result;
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
    
    BaseType_t result = xQueueSendFromISR(s_bus.event_queue, event, pxHigherPriorityTaskWoken);
    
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
    
    if (xSemaphoreTake(s_bus.subscribers_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        
        dispatch_event(event);
        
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
    return pool_count_for_type(type);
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
