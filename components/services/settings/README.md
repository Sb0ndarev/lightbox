# Settings component
## Цели модуля
- Хранить конфигурацию устройства в структурированном виде.
- Загружать настройки из NVS при старте; при отсутствии — использовать дефолты и автоматически сохранить их в NVS.
- Предоставлять простой API для чтения/обновления настроек и сохранения в NVS.

## Файлы
- `components/settings/settings.h` — публичные типы и API модуля.
- `components/settings/settings.c` — реализация публичного API; содержит приватные данные (`_settings`, `_wifi_settings`, `_pswd`).
- `components/settings/settings_defaults.h` — значения по умолчанию для структур.
- `components/settings/settings_nvs.h`, `components/settings/settings_nvs.c` — низкоуровневые helper'ы для работы с NVS.

## Основные структуры (точное определение)
### `wifi_settings_t`
```c
typedef struct __attribute__((packed)) {
    char ap_ssid[16];           // SSID точки доступа
    char ap_password[16];       // Пароль AP
    char sta_ssid[16];          // SSID станции (STA mode)
    char sta_password[16];      // Пароль STA
    uint8_t attempts_to_connect; // Число попыток подключения
    uint16_t ap_timeout_sec;    // Время работы AP (сек)
    uint8_t auto_connect;       // Флаг авто-подключения при старте
    uint8_t reserved[12];       // Зарезервировано для выравнивания
} wifi_settings_t;
```

### `pswd_settings_t`
```c
typedef struct __attribute__((packed)) {
    uint8_t pswd[16];    // Резервный пароль user (максимум 15 chars + NUL)
} pswd_settings_t;
```

### `settings_t`
```c
typedef struct __attribute__((packed)) {
    uint8_t version;                // Версия структуры (для миграции)
    uint8_t debug_log_level;        // Уровень логирования (ESP_LOG_*)
    uint8_t mifare_enabled;         // Флаг включения MIFARE
    uint8_t emmarine_enabled;       // Флаг включения EM-MARINE
    uint8_t ble_scan_enabled;       // Флаг включения BLE сканирования
    uint8_t ble_tx_enabled;         // Флаг включения BLE трансляции
    uint8_t rs485_enabled;          // Флаг включения RS485
    uint8_t reserved[25];           // Зарезервировано
} settings_t;
```

## Поведение при инициализации

`settings_init()` выполняет (в этом порядке):

1. **WiFi загрузка**: Пытается загрузить `"wifi"` из NVS. При ошибке/отсутствии загружает `WIFI_DEFAULTS` и **сразу сохраняет их в NVS**.
2. **Main settings загрузка**: Пытается загрузить `"settings"` из NVS. Если ключа нет или поле `version` не совпадает с `SETTINGS_VERSION`, загружает `SETTINGS_DEFAULTS` и **сразу сохраняет в NVS**.
3. **Password загрузка**: Пытается загрузить `"mst"` из NVS. При ошибке загружает `PSWD_DEFAULTS` и **сразу сохраняет в NVS**.

## Валидация структуры

Перед сохранением в `settings_set()` вызывается `settings_check_struct()`:
- Проверяет `version == SETTINGS_VERSION`
- Проверяет `debug_log_level <= ESP_LOG_VERBOSE`

## Примеры использования
### Инициализация при старте
```c
// Предполагается, что NVS уже инициализировано в main:
if (settings_init() != ESP_OK) {
    ESP_LOGW("main", "Settings init returned error");
}
```

### Чтение и изменение WiFi-настроек
```c
// Получить копию текущих WiFi-настроек
wifi_settings_t w = settings_get_wifi();

// Изменить SSID
strncpy(w.sta_ssid, "MySSID", sizeof(w.sta_ssid)-1);

// Сохранить обновлённые настройки в NVS
settings_set_wifi(&w, SAVE_TO_FLASH);
```

### Изменение основных настроек
```c
// Получить копию текущих основных настроек
settings_t s = settings_get();

// Изменить уровень логирования
s.debug_log_level = ESP_LOG_WARN;

// Отключить EM-MARINE
s.emmarine_enabled = 0;

// Сохранить в NVS
settings_set(&s, SAVE_TO_FLASH);
```

### Аутентификация
Аутентификация является опциональной.
Примечание: в коде есть фиксированный `DEV_PASSWORD` — альтернативный пароль для разработчика в случае утери основного.
```c
//Запросить статус аутентификации (Статус хранится внутри компонента на протяжении всей работы)
 if(settings_get_auth_st() == ESP_OK) {
    ESP_LOGI(TAG, "Auth completed");
 }

// Аутентифицировать по паролю
if (settings_pswd_authentificate("user_password") == ESP_OK) {
    ESP_LOGI(TAG, "Password matched!");
    
    // Обновить пароль (требуется предварительная успешная аутентификация)
    settings_pswd_update("user_password", "new_password");
} else {
    ESP_LOGW(TAG, "Password rejected");
}
```

## Потоко-безопасность

Непотокобезопасен, мьютекс отключен. Предполагается что конфликт маловероятен за счет того что обновление настроек это редкое событие


## Интеграция в CMake

Чтобы использовать API, добавить `settings` в `REQUIRES`:
```cmake
REQUIRES "settings"
```