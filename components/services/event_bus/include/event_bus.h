/**
 * @file event_bus.h
 * @brief Централизованная шина событий для межмодульного взаимодействия
 * 
 * Шина событий позволяет модулям публиковать события и подписываться на них,
 * обеспечивая слабую связанность компонентов системы.
 * 
 * Пример использования:
 * @code
 * // Подписка на события
 * void my_handler(const app_event_t *event, void *ctx) {
 *     if (event->type == EVT_TAG_DETECTED) {
 *         // обработка
 *     }
 * }
 * event_bus_subscribe(EVT_TAG_DETECTED, my_handler, NULL);
 * 
 * // Публикация события
 * app_event_t evt = {
 *     .type = EVT_TAG_DETECTED,
 *     .data.tag.tag = {...}
 * };
 * event_bus_post(&evt);
 * @endcode
 */
#pragma once

#include "event_types.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Тип функции-обработчика события
 * @param event Указатель на событие (не изменять!)
 * @param ctx Пользовательский контекст, переданный при подписке
 */
typedef void (*event_handler_fn)(const app_event_t *event, void *ctx);

/**
 * @brief Конфигурация шины событий
 * @note Все поля зарезервированы для будущего использования
 */
typedef struct {
    size_t reserved1;           ///< Зарезервировано
    size_t reserved2;           ///< Зарезервировано
    size_t reserved3;           ///< Зарезервировано
    UBaseType_t reserved4;      ///< Зарезервировано
} event_bus_config_t;

/**
 * @brief Конфигурация по умолчанию
 */
#define EVENT_BUS_CONFIG_DEFAULT() { \
    .reserved1 = 0,                  \
    .reserved2 = 0,                  \
    .reserved3 = 0,                  \
    .reserved4 = 0,                  \
}

/**
 * @brief Инициализация шины событий с конфигурацией по умолчанию
 * @return ESP_OK при успехе
 */
esp_err_t event_bus_init(void);

/**
 * @brief Инициализация шины событий с пользовательской конфигурацией
 * @param config Указатель на конфигурацию
 * @return ESP_OK при успехе
 */
esp_err_t event_bus_init_with_config(const event_bus_config_t *config);

/**
 * @brief Подписка на определённый тип события
 * @param type Тип события для подписки
 * @param handler Функция-обработчик
 * @param ctx Пользовательский контекст (может быть NULL)
 * @return ESP_OK при успехе
 * @return ESP_ERR_NO_MEM если превышен лимит подписчиков
 * @return ESP_ERR_INVALID_ARG если handler == NULL
 */
esp_err_t event_bus_subscribe(event_type_t type, event_handler_fn handler, void *ctx);

/**
 * @brief Подписка на несколько типов событий
 * @param types Массив типов событий
 * @param count Количество типов в массиве
 * @param handler Функция-обработчик
 * @param ctx Пользовательский контекст (может быть NULL)
 * @return ESP_OK при успехе
 */
esp_err_t event_bus_subscribe_multiple(const event_type_t *types, size_t count, 
                                       event_handler_fn handler, void *ctx);

/**
 * @brief Установить wildcard подписчика (получает все события)
 * @param handler Функция-обработчик (NULL для отключения)
 * @param ctx Пользовательский контекст
 * @return ESP_OK при успехе
 * @note Только один wildcard подписчик поддерживается
 */
esp_err_t event_bus_set_wildcard(event_handler_fn handler, void *ctx);

/**
 * @brief Отписка от события
 * @param type Тип события
 * @param handler Функция-обработчик для удаления
 * @return ESP_OK при успехе
 * @return ESP_ERR_NOT_FOUND если подписка не найдена
 */
esp_err_t event_bus_unsubscribe(event_type_t type, event_handler_fn handler);

/**
 * @brief Публикация события (асинхронная, через очередь)
 * @param event Указатель на событие для публикации
 * @return ESP_OK при успехе
 * @return ESP_ERR_TIMEOUT если очередь переполнена
 * @note Timestamp заполняется автоматически, если равен 0
 */
esp_err_t event_bus_post(const app_event_t *event);

/**
 * @brief Публикация события из ISR
 * @param event Указатель на событие для публикации
 * @param pxHigherPriorityTaskWoken Флаг для переключения контекста
 * @return pdTRUE при успехе
 */
BaseType_t event_bus_post_from_isr(const app_event_t *event, 
                                   BaseType_t *pxHigherPriorityTaskWoken);

/**
 * @brief Синхронная публикация события (вызов обработчиков в текущем контексте)
 * @param event Указатель на событие для публикации
 * @return ESP_OK при успехе
 * @warning Блокирует вызывающий поток на время обработки всеми подписчиками
 */
esp_err_t event_bus_post_sync(const app_event_t *event);

/**
 * @brief Получить количество подписчиков на тип события
 * @param type Тип события
 * @return Количество подписчиков
 */
size_t event_bus_get_subscriber_count(event_type_t type);

/**
 * @brief Получить статистику шины событий
 * @param events_posted Указатель для записи кол-ва опубликованных событий (может быть NULL)
 * @param events_dropped Указатель для записи кол-ва потерянных событий (может быть NULL)
 * @param queue_high_watermark Указатель для записи макс. заполнения очереди (может быть NULL)
 */
void event_bus_get_stats(uint32_t *events_posted, uint32_t *events_dropped, 
                         size_t *queue_high_watermark);

/**
 * @brief Сбросить статистику
 */
void event_bus_reset_stats(void);

/**
 * @brief Включить/выключить логирование событий
 * @param enable true для включения
 */
// void event_bus_set_logging(bool enable);

/**
 * @brief Получить строковое имя типа события (для отладки)
 * @param type Тип события
 * @return Строковое представление
 */
const char* event_bus_type_to_str(event_type_t type);

/**
 * @brief Получить строковое имя модуля (для отладки)
 * @param module ID модуля
 * @return Строковое представление
 */
const char* event_bus_module_to_str(module_id_t module);

// ============ Вспомогательные макросы ============

/**
 * @brief Создать событие метки
 */
#define EVENT_TAG(evt_type, tag_data) (app_event_t){ \
    .type = (evt_type),                              \
    .data.tag.tag = (tag_data),                      \
}

/**
 * @brief Создать событие напряжения
 */
#define EVENT_VOLTAGE(mv) (app_event_t){             \
    .type = EVT_SENSOR_VOLTAGE,                      \
    .data.voltage.voltage_mv = (mv),                 \
}

/**
 * @brief Создать событие температуры
 */
#define EVENT_TEMPERATURE(idx, temp) (app_event_t){  \
    .type = EVT_SENSOR_TEMPERATURE,                  \
    .data.temperature = {                            \
        .sensor_index = (idx),                       \
        .celsius = (temp),                           \
    },                                               \
}


/**
 * @brief Создать событие запроса действия
 * 
 */
#define EVENT_ACTION(evt_type, action_data) (app_event_t){ \
    .type = (evt_type),                                    \
    .data = (action_data),                                 \
}

/**
 * @brief Создать событие ошибки
 */
#define EVENT_ERROR(mod, code, msg) (app_event_t){   \
    .type = EVT_SYSTEM_ERROR,                        \
    .data.error = {                                  \
        .module = (mod),                             \
        .error_code = (code),                        \
        .message = msg,                              \
    },                                               \
}

#ifdef __cplusplus
}
#endif
