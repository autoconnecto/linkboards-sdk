idf_component_register(
    SRCS "main.c" "../../rtos/core/autoconnecto_rtos.c"
    INCLUDE_DIRS "." "../../rtos/core"
    REQUIRES esp_wifi nvs_flash mqtt esp-tls esp_http_client app_update mbedtls
)
