idf_component_register(
    SRCS "http_interface/captive_portal.c" 
         "http_interface/webserver.c" 
         "http_interface/ota_handler.c"
         "wifi/wifi_manager.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "http_interface"
    REQUIRES  esp_timer
              esp_http_server
              esp_netif
              app_update
              esp_wifi
              nvs_flash
              json
              espressif__mdns
              "settings"
              "common"
              "event_bus"
              "factory"
    EMBED_FILES "../../frontend/build/index.html"
                "../../frontend/build/logo.png"
                "../../frontend/build/style.css"
                "../../frontend/build/favicon.ico"
                "../../frontend/build/version.json"
)