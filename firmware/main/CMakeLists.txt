set(WEB_INDEX_HTML "${CMAKE_CURRENT_LIST_DIR}/../../web/index.html")

if(EXISTS "${WEB_INDEX_HTML}")
    set(EMBED_HTML_FILE "${WEB_INDEX_HTML}")
    set(WEB_DEFINE "WAVESENSE_HAS_WEB_INDEX=1")
else()
    set(EMBED_HTML_FILE "fallback.html")
    set(WEB_DEFINE "WAVESENSE_USE_FALLBACK_HTML=1")
endif()

idf_component_register(
    SRCS
        "main.c"
        "wifi_manager.c"
        "csi_receiver.c"
        "filters.c"
        "motion_detector.c"
        "telemetry.c"
        "web_server.c"
    INCLUDE_DIRS
        "."
    EMBED_TXTFILES
        "${EMBED_HTML_FILE}"
    REQUIRES
        "esp_wifi"
        "esp_event"
        "esp_netif"
        "nvs_flash"
        "lwip"
        "esp_timer"
        "esp_http_server"
        "freertos"
        "log"
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE ${WEB_DEFINE})
