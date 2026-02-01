/**
 * @file console.c
 * @brief Интерактивная консоль для отладки и управления
 */
#include "console.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_console.h"
#include "esp_vfs_usb_serial_jtag.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "linenoise/linenoise.h"

#include "settings.h"
#include "version.h"
#include "factory.h"
#include "event_bus.h"

static const char *TAG = "CONSOLE";
#define EVENT_SOURCE MODULE_CONSOLE
#define CONSOLE_RESTART_DELAY_MS 500

/* ========== Команды ========== */

/**
 * @brief Команда version - показать версию прошивки
 */
static int cmd_version(int argc, char **argv)
{
    printf("Firmware: v%d.%d.%d_%d\n", V_MAJOR, V_MINOR, V_PATCH, V_BUILD);
    printf("IDF: %s\n", esp_get_idf_version());
    return 0;
}

/**
 * @brief Команда restart - перезагрузка устройства
 */
static int cmd_restart(int argc, char **argv)
{
    // Request restart via event bus
    app_event_t evt = {
        .type = EVT_SYSTEM_RESTART_REQ,
        .source = EVENT_SOURCE,
        .data.restart = {
            .delay_ms = CONSOLE_RESTART_DELAY_MS,
        }
    };
    event_bus_post(&evt);
    return 0;  
}

/**
 * @brief Команда heap - информация о памяти
 */
static int cmd_heap(int argc, char **argv)
{
    printf("Free heap: %lu bytes\n", (unsigned long)esp_get_free_heap_size());
    printf("Min free heap: %lu bytes\n", (unsigned long)esp_get_minimum_free_heap_size());
    return 0;
}

/**
 * @brief Команда tasks - список задач FreeRTOS
 */
static int cmd_tasks(int argc, char **argv)
{
    const size_t max_tasks = 20;
    TaskStatus_t *task_array = malloc(max_tasks * sizeof(TaskStatus_t));
    if (task_array == NULL) {
        printf("Failed to allocate memory\n");
        return 1;
    }
    
    UBaseType_t task_count = uxTaskGetSystemState(task_array, max_tasks, NULL);
    
    printf("%-16s  State  Prio  Stack\n", "Task");
    printf("--------------------------------------\n");
    
    for (UBaseType_t i = 0; i < task_count; i++) {
        char state;
        switch (task_array[i].eCurrentState) {
            case eRunning:   state = 'X'; break;
            case eReady:     state = 'R'; break;
            case eBlocked:   state = 'B'; break;
            case eSuspended: state = 'S'; break;
            case eDeleted:   state = 'D'; break;
            default:         state = '?'; break;
        }
        printf("%-16s  %c      %2lu    %5lu\n",
               task_array[i].pcTaskName,
               state,
               (unsigned long)task_array[i].uxCurrentPriority,
               (unsigned long)task_array[i].usStackHighWaterMark);
    }
    
    free(task_array);
    return 0;
}

/**
 * @brief Команда log - установить уровень логирования
 */
static int cmd_log(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: log <level>\n");
        printf("Levels: 0=NONE, 1=ERROR, 2=WARN, 3=INFO, 4=DEBUG, 5=VERBOSE\n");
        return 1;
    }
    
    int level = atoi(argv[1]);
    if (level < 0 || level > 5) {
        printf("Invalid level: %d\n", level);
        return 1;
    }
    
    esp_log_level_set("*", (esp_log_level_t)level);
    printf("Log level set to %d\n", level);
    return 0;
}

static int cmd_printTable(int argc, char **argv)
{
    //printTable();
    return 0;
}

static int cmd_rfid_authenticate(int argc, char **argv)
{
    if (argc == 2) {
        settings_pswd_authenticate(argv[1]);
    }
    else if(argc == 1) {
        auth_status_t status = settings_get_auth_status();
        switch (status) {
            case AUTH_STATUS_IDLE:
                printf("Auth status: IDLE\n");
                break;
            case AUTH_STATUS_USER:
                printf("Auth status: USER\n");
                break;
            case AUTH_STATUS_DEV:
                printf("Auth status: DEV\n");
                break;
            default:
                printf("Auth status: UNKNOWN\n");
                break;
        }
    }
    else {
        printf("Usage: pass <password>\n");
        return 1;
    }
    return 1;
}

static int cmd_sn_number(int argc, char **argv)
{
    if (argc == 1) {
        uint32_t serial = 0;
        esp_err_t err = factory_get_serial_number(&serial);
        if (err == ESP_OK) {
            printf("Serial number: %lu\n", (unsigned long)serial);
            return 0;
        } else {
            printf("Failed to read serial number\n");
            return 1;
        }
    } else if (argc == 2) {
        if(settings_get_auth_status() != AUTH_STATUS_DEV) {
            printf("Authentication as DEV required to set serial number\n");
            return 1;
        }
        uint32_t serial = (uint32_t)strtoul(argv[1], NULL, 10);
        esp_err_t err = factory_set_serial_number(serial);
        if (err == ESP_OK) {
            settings_set_backup_pswd(serial);
            //printf("Serial number set to: %lu\n", (unsigned long)serial);
            return 0;
        } else {
            //printf("Failed to set serial number\n");
            return 1;
        }
    } 
#ifndef APP_RELEASE    
    else if(argc == 3) {
        if(settings_get_auth_status() != AUTH_STATUS_DEV) {
            printf("Authentication as DEV required to set serial number\n");
            return 1;
        }
        uint32_t serial = (uint32_t)strtoul(argv[2], NULL, 10);
        esp_err_t err = factory_set_serial_number_DEBUG(serial);
        if (err == ESP_OK) {
            settings_set_backup_pswd(serial);
            //printf("Serial number set to: %lu\n", (unsigned long)serial);
            return 0;
        } else {
            //printf("Failed to set serial number\n");
            return 1;
        }        
    }
#endif
    else {
        printf("Usage: sn [<serial_number>]\n");
        return 1;
    }
}

static int cmd_ap_password(int argc, char **argv)
{
    if (argc != 3) {
        printf("Usage: ap <reserve_password> <new_AP_password>\n");
        return 1;
    }
    
    if (settings_pswd_authenticate(argv[1]) != ESP_OK) {
        printf("Authentication failed\n");
        return 1;
    }
    
    wifi_settings_t wifi = settings_get_wifi();
    //если argv[2] длиннее чем размер sizeof(wifi.ap_password.pswd) - 1, выдать ошибку
    if (strlen(argv[2]) >= sizeof(wifi.ap_password.pswd)) {
        printf("New AP password too long (max %d characters)\n", sizeof(wifi.ap_password.pswd) - 1);
        return 1;
    }
    strncpy((char *)wifi.ap_password.pswd, argv[2], sizeof(wifi.ap_password.pswd) - 1);
    wifi.ap_password.pswd[sizeof(wifi.ap_password.pswd) - 1] = '\0';
    
    esp_err_t err = settings_save_all(NULL, &wifi, NULL, NULL, 1);
    if (err != ESP_OK) {
        printf("Failed to update AP password: %s\n", esp_err_to_name(err));
        return 1;
    }
    
    printf("AP password updated successfully\n");
    return 0;
}

/**
 * @brief После ввода серийного номера возвращает соответствующий сгенерированный пароль
 * 
 * @param argc 
 * @param argv 
 * @return int 
 */
static int cmd_bkp(int argc, char **argv)
{
    if(argc == 2) {
        uint32_t serial = (uint32_t)strtoul(argv[1], NULL, 10);
        char bkp_password[PASS_LEN_MAX] = {0};
        generate_backup_password(serial, bkp_password, sizeof(bkp_password));
        printf("Backup password for serial %lu: %s\n", (unsigned long)serial, bkp_password);
        return 0;
    } else {
        printf("Usage: bkp <serial>\n");
        return 1;
    }
}

/* ========== Отмена регистрации команд ========== */

/**
 * @brief Отменить регистрацию dev-команд при сбросе авторизации
 */
void console_unregister_dev_commands(void)
{
    const char *dev_cmds[] = {
        "logout",
        "heap",
        "tasks",
        "log",
        "table",
        "bkp_pass"
    };
    
    for (size_t i = 0; i < sizeof(dev_cmds) / sizeof(dev_cmds[0]); i++) {
        esp_err_t err = esp_console_cmd_deregister(dev_cmds[i]);
        if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
            ESP_LOGW(TAG, "Failed to deregister '%s': %s", dev_cmds[i], esp_err_to_name(err));
        }
    }
    
    ESP_LOGI(TAG, "Dev commands unregistered");
}

/**
 * @brief Команда logout - сброс авторизации и отключение dev-команд
 */
static int cmd_logout(int argc, char **argv)
{
    console_unregister_dev_commands();
    settings_reset_auth_to_user();
    //printf("Logged out, dev commands disabled\n");
    return 0;
}

static int cmd_settings_ops(int argc, char **argv) {
    if (argc < 2) {
        printf("Usage: settings get\n");
        return 1;
    }
    
    if (strcmp(argv[1], "get") == 0) {
        char *json = NULL;
        esp_err_t err = settings_export_json(&json);
        if (err == ESP_OK && json != NULL) {
            printf("%s\n", json);
            free(json);
            //return 0;
        } else {
            printf("Failed to export settings: %s\n", esp_err_to_name(err));
            return 1;
        }
        // err = settings_export_meta_json(&json);
        // if (err == ESP_OK && json != NULL) {
        //     printf("%s\n", json);
        //     free(json);
        //     //return 0;   
        // }
        // else {
        //     printf("Failed to export settings meta: %s\n", esp_err_to_name(err));
        //     return 1;
        // }
    }
    else if (strcmp(argv[1], "set") == 0) {
        if (argc < 3) {
            printf("Usage: settings set <json>\n");
            return 1;
        }
        
        // Объединяем все аргументы начиная с argv[2] в одну строку JSON
        // (командная строка может разбить JSON по пробелам)
        size_t total_len = 0;
        for (int i = 2; i < argc; i++) {
            total_len += strlen(argv[i]) + 1; // +1 для пробела или терминатора
        }
        
        char *json_buf = malloc(total_len + 1);
        if (!json_buf) {
            printf("Memory allocation failed\n");
            return 1;
        }
        
        json_buf[0] = '\0';
        for (int i = 2; i < argc; i++) {
            strcat(json_buf, argv[i]);
            if (i < argc - 1) {
                strcat(json_buf, " ");
            }
        }
        
        esp_err_t err = settings_import_json(json_buf, SAVE_TO_FLASH);
        free(json_buf);
        
        if (err != ESP_OK) {
            printf("Failed to import settings: %s\n", esp_err_to_name(err));
            return 1;
        }
        printf("Settings imported successfully\n");
    } 
    else {
        printf("Unknown settings operation: %s\n", argv[1]);
        return 1;
    }
    return 0;
}

/* ========== Регистрация команд ========== */

void console_register_dev_commands(void)
{
    /* logout */
    const esp_console_cmd_t cmd_lgt = {
        .command = "logout",
        .help = "Logout and disable dev commands",
        .hint = NULL,
        .func = &cmd_logout,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_lgt));
    
    /* heap */
    const esp_console_cmd_t cmd_hp = {
        .command = "heap",
        .help = "Show heap memory info",
        .hint = NULL,
        .func = &cmd_heap,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_hp));
    
    /* tasks */
    const esp_console_cmd_t cmd_tsk = {
        .command = "tasks",
        .help = "List FreeRTOS tasks",
        .hint = NULL,
        .func = &cmd_tasks,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_tsk));
    
    /* log */
    const esp_console_cmd_t cmd_lg = {
        .command = "log",
        .help = "Set log level (0-5)",
        .hint = "<level>",
        .func = &cmd_log,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_lg));

    /* rfid table */
    const esp_console_cmd_t cmd_rfid = {
        .command = "table",
        .help = "Show RFID table",
        .hint = NULL,
        .func = &cmd_printTable,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_rfid));

    /* check backup password*/
    const esp_console_cmd_t cmd_backup = {
        .command = "bkp_pass",
        .help = "Check bkp pass",
        .hint = "<serial>",
        .func = &cmd_bkp,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_backup));
}

void console_register_basic_commands(void)
{
    /* version */
    const esp_console_cmd_t cmd_ver = {
        .command = "ver",
        .help = "Show firmware version",
        .hint = NULL,
        .func = &cmd_version,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_ver));

    /* restart */
    const esp_console_cmd_t cmd_rst = {
        .command = "rst",
        .help = "Restart the device",
        .hint = NULL,
        .func = &cmd_restart,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_rst));

    /* authentification */
    const esp_console_cmd_t cmd_auth = {
        .command = "pass",
        .help = "Authenticate user",
        .hint = "<password>",
        .func = &cmd_rfid_authenticate,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_auth));

    /* serial number set/get*/
    const esp_console_cmd_t cmd_sn = {
        .command = "sn",
        .help = "read device serial number",
        .hint = "",
        .func = &cmd_sn_number,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_sn));

    /* update AP pass*/
    const esp_console_cmd_t cmd_ap = {
        .command = "ap",
        .help = "set new AP password",
        .hint = "<reserve_password>, <new_AP_password>",
        .func = &cmd_ap_password,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_ap));

    /* print json settings and meta*/
    const esp_console_cmd_t cmd_settings = {
        .command = "settings",
        .help = "settings operations",
        .hint = "get | set <json>",
        .func = &cmd_settings_ops,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd_settings));

        /* help - встроенная */
    esp_console_register_help_command();
}


/* ========== Публичный API ========== */

esp_err_t console_init(void)
{
    /* Настройка USB Serial JTAG для консоли */
    usb_serial_jtag_driver_config_t usb_serial_cfg = {
        .rx_buffer_size = 1024,
        .tx_buffer_size = 1024,
    };
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb_serial_cfg));
    
    /* Подключение VFS к USB Serial JTAG */
    usb_serial_jtag_vfs_use_driver();
    
    /* Инициализация консоли */
    esp_console_config_t console_config = {
        .max_cmdline_length = 1024,
        .max_cmdline_args = 64,  // Увеличено для JSON с настройками
#if CONFIG_LOG_COLORS
        .hint_color = atoi(LOG_COLOR_CYAN),
#endif
    };
    ESP_ERROR_CHECK(esp_console_init(&console_config));
    
    /* Настройка linenoise */
    linenoiseSetMultiLine(1);
    linenoiseSetCompletionCallback(&esp_console_get_completion);
    linenoiseSetHintsCallback((linenoiseHintsCallback *)&esp_console_get_hint);
    linenoiseHistorySetMaxLen(1);
    
    /* Регистрация команд */
    console_register_basic_commands();
    
    ESP_LOGI(TAG, "Console initialized");
    return ESP_OK;
}

void console_start(void)
{
    const char *prompt = "";
    
    // printf("\n"
    //        "=================================\n"
    //        " RFID Reader Console\n"
    //        " Type 'help' for available commands\n"
    //        "=================================\n\n");
    
    while (1) {
        char *line = linenoise(prompt);
        if (line == NULL) {
            /* EOF или ошибка */
            continue;
        }
        
        if (strlen(line) > 0) {
            //linenoiseHistoryAdd(line);
            
            int ret;
            esp_err_t err = esp_console_run(line, &ret);
            if (err == ESP_ERR_NOT_FOUND) {
                printf("Unknown command: %s\n", line);
            } else if (err == ESP_ERR_INVALID_ARG) {
                /* пустая строка */
            } else if (err != ESP_OK) {
                printf("Error: %s\n", esp_err_to_name(err));
            }
        }
        
        linenoiseFree(line);
    }
}
