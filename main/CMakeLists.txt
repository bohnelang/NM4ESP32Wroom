idf_component_register(
    SRCS "app_main.c" "wifi_service.c" "storage.c" "http_service.c"
         "mining_engine.c" "sha256_xtensa.c" "mining_target.c" "stratum_client.c" "stratum_job.c"
    INCLUDE_DIRS "."
    REQUIRES nvs_flash esp_wifi esp_event esp_netif esp_http_server esp_timer lwip json mbedtls esp_hw_support
)

# Optimize all component C sources for the ESP32-LX6 mining workload.
target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
