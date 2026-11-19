set(airngin_srcs
    "airngin.c"
    "airngin_runtime.c"
    "airngin_cloud.c"
    "airngin_external.c"
    "airngin_identity.c"
    "airngin_clock.c"
    "airngin_protocol.c"
    "airngin_time.c"
    "airngin_notify.c"
    "airngin_database.c"
    "airngin_mqtt.c"
    "airngin_diag.c")

# Managed Wi-Fi runtime (Wi-Fi driver, SoftAP provisioning, NVS profile, SNTP). With
# CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI=n none of this code is compiled or linked, so an
# external-network-only application carries no Wi-Fi/HTTP/NVS-profile/SNTP code from AirNgin.
# (Component *requirements* must stay unconditional: ESP-IDF resolves them before sdkconfig exists.)
if(CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI)
    list(APPEND airngin_srcs "airngin_config.c" "airngin_provision.c" "airngin_provision_query.c")
endif()

# Cloud Database HTTPS binding (esp_http_client + worker task); the core in airngin_database.c is always compiled.
if(CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE)
    list(APPEND airngin_srcs "airngin_database_http.c")
endif()

# Application-layer AES (AES-256-GCM envelope). PLAIN builds do not compile or link any of it.
if(CONFIG_AIRNGIN_USE_AES)
    list(APPEND airngin_srcs "airngin_crypto.c")
endif()

idf_component_register(
    SRCS ${airngin_srcs}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private_include" "."
    PRIV_REQUIRES freertos lwip esp_wifi esp_netif esp_event esp_http_server nvs_flash json esp_timer mqtt esp_system mbedtls esp_http_client esp-tls
    EMBED_TXTFILES "airngin-root-ca.pem"
)
