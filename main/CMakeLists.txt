idf_component_register(SRCS "lightbox_app.c" "main.c"
                           
                            "console.c"
                    INCLUDE_DIRS "."          
                    REQUIRES "settings"
                             esp_timer
                             "network"
                             "vin_measure"
                             "event_bus"
                             "factory"
                             "dfw-creator-sw"
                             console
                             vfs
                             driver)

