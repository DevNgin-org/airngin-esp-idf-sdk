#!/bin/sh
# Host tests for the AirNgin component. No ESP-IDF toolchain needed, only a C compiler and
# the cJSON sources shipped with ESP-IDF (IDF_PATH, default ~/.espressif/v5.5.4/esp-idf).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
C="$HERE/../.."
IDF_PATH=${IDF_PATH:-$HOME/.espressif/v5.5.4/esp-idf}
CJSON="$IDF_PATH/components/json/cJSON"
OUT=${OUT:-$(mktemp -d)}
CC=${CC:-cc}
FLAGS="-std=gnu11 -Wall -Wextra -Werror -g -I$HERE/stubs -I$HERE -I$C/include -I$C/private_include -I$C -I$CJSON"
run() { name=$1; shift; $CC $FLAGS "$@" -o "$OUT/$name"; "$OUT/$name"; }
# --- host mbedTLS (AES-GCM + Base64 only), built from the sources shipped with ESP-IDF ----------------------------------
MBED="$IDF_PATH/components/mbedtls/mbedtls"
mkdir -p "$OUT/mb"
for f in aes gcm cipher cipher_wrap base64 platform_util platform constant_time; do
    $CC -std=gnu11 -w -I"$MBED/include" -I"$MBED/library" -I"$HERE" -DMBEDTLS_CONFIG_FILE='"mbedtls_host_config.h"' -c "$MBED/library/$f.c" -o "$OUT/mb/$f.o"
done
AESFLAGS="-I$MBED/include -DMBEDTLS_CONFIG_FILE=\"mbedtls_host_config.h\""
runx() { name=$1; extra=$2; shift 2; $CC $FLAGS $extra "$@" -o "$OUT/$name"; "$OUT/$name"; }

run identity        "$HERE/test_identity.c" "$C/airngin_identity.c"
run console_parser  "$HERE/test_console_parser.c" "$C/../../main/airngin_test_console_parser.c"
run provision_query "$HERE/test_provision_query.c" "$C/airngin_provision_query.c"
run diag_text       "$HERE/test_diag_text.c"
run session         "$HERE/test_session.c"
run prov_fsm       "$HERE/test_prov_fsm.c"
run lifecycle       "$HERE/test_lifecycle.c" "$HERE/mock_runtime.c" "$C/airngin.c" "$C/airngin_identity.c" "$C/airngin_cloud.c" "$C/airngin_notify.c" "$CJSON/cJSON.c" -lm
run protocol        "$HERE/test_protocol.c" "$HERE/mock_runtime.c" "$C/airngin.c" "$C/airngin_identity.c" "$C/airngin_cloud.c" "$C/airngin_notify.c" \
                    "$C/airngin_protocol.c" "$CJSON/cJSON.c" -lm
run mqtt_queue      "$HERE/test_mqtt_queue.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$CJSON/cJSON.c" -lm
run prov_gate       "$HERE/test_prov_gate.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$CJSON/cJSON.c" -lm
run topic           "$HERE/test_topic.c"
runx crypto         "$AESFLAGS" "$HERE/test_crypto.c" "$C/airngin_crypto.c" "$CJSON/cJSON.c" "$OUT"/mb/*.o -lm
runx profile_plain  "" "$HERE/test_profile_aes.c" "$C/airngin_config.c" "$CJSON/cJSON.c" -lm
runx profile_aes    "$AESFLAGS -DCONFIG_AIRNGIN_USE_AES=1" "$HERE/test_profile_aes.c" "$C/airngin_config.c" "$C/airngin_crypto.c" "$CJSON/cJSON.c" "$OUT"/mb/*.o -lm
runx transport_plain "" "$HERE/test_aes_transport.c" "$C/airngin_protocol.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$CJSON/cJSON.c" -lm
runx transport_aes   "$AESFLAGS -DCONFIG_AIRNGIN_USE_AES=1" "$HERE/test_aes_transport.c" "$C/airngin_protocol.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$C/airngin_crypto.c" "$CJSON/cJSON.c" "$OUT"/mb/*.o -lm
runx notify_plain    "" "$HERE/test_notify_api.c" "$HERE/mock_runtime.c" "$C/airngin.c" "$C/airngin_identity.c" "$C/airngin_cloud.c" "$C/airngin_notify.c" "$CJSON/cJSON.c" -lm
runx notify_aes      "$AESFLAGS -DCONFIG_AIRNGIN_USE_AES=1" "$HERE/test_notify_api.c" "$HERE/mock_runtime.c" "$C/airngin.c" "$C/airngin_identity.c" "$C/airngin_cloud.c" "$C/airngin_notify.c" "$C/airngin_crypto.c" "$CJSON/cJSON.c" "$OUT"/mb/*.o -lm
runx notify_aes_ok   "$AESFLAGS -DCONFIG_AIRNGIN_USE_AES=1 -DCONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED=1" "$HERE/test_notify_api.c" "$HERE/mock_runtime.c" "$C/airngin.c" "$C/airngin_identity.c" "$C/airngin_cloud.c" "$C/airngin_notify.c" "$C/airngin_crypto.c" "$CJSON/cJSON.c" "$OUT"/mb/*.o -lm
run time_parse      "$HERE/test_time_parse.c" "$C/airngin_time.c" "$CJSON/cJSON.c" -lm
runx timenotify_plain "" "$HERE/test_time_notify.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$CJSON/cJSON.c" "$C/airngin_protocol.c" -lm
runx timenotify_aes   "$AESFLAGS -DCONFIG_AIRNGIN_USE_AES=1" "$HERE/test_time_notify.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$C/airngin_crypto.c" "$CJSON/cJSON.c" "$C/airngin_protocol.c" "$OUT"/mb/*.o -lm
runx timenotify_str   "-DCONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING=1" "$HERE/test_time_notify.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$CJSON/cJSON.c" "$C/airngin_protocol.c" -lm
DBSRC="$HERE/test_database.c $HERE/mock_runtime.c $C/airngin.c $C/airngin_identity.c $C/airngin_cloud.c $C/airngin_notify.c $C/airngin_database.c $CJSON/cJSON.c"
runx database_on     "-DCONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=1" $DBSRC -lm
runx database_off    "" $DBSRC -lm
runx database_aes_no "$AESFLAGS -DCONFIG_AIRNGIN_USE_AES=1 -DCONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=1" $DBSRC "$C/airngin_crypto.c" "$OUT"/mb/*.o -lm
runx database_aes_ok "$AESFLAGS -DCONFIG_AIRNGIN_USE_AES=1 -DCONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=1 -DCONFIG_AIRNGIN_DATABASE_ALLOW_IN_AES_BUILD=1" $DBSRC "$C/airngin_crypto.c" "$OUT"/mb/*.o -lm
runx database_transport "-DCONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=1" "$HERE/test_database_transport.c" "$C/airngin_database.c" "$C/airngin_config.c" "$C/airngin_time.c" "$C/airngin_notify.c" "$C/airngin_protocol.c" "$CJSON/cJSON.c" -lm
runx external        "-DCONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=1" "$HERE/test_external.c" "$C/airngin.c" "$C/airngin_runtime.c" "$C/airngin_identity.c" "$C/airngin_notify.c" \
                    "$C/airngin_cloud.c" "$C/airngin_protocol.c" "$C/airngin_time.c" "$C/airngin_database.c" "$CJSON/cJSON.c" -lm

# Release-blocking static proof: the object files that EXTERNAL mode runs (and the shared MQTT/protocol code)
# contain no reference to Wi-Fi, default Wi-Fi netifs, SNTP, HTTP server, NVS or event-loop creation.
FORBIDDEN='esp_wifi_|esp_netif_create_default_wifi|esp_netif_destroy_default_wifi|esp_netif_sntp|httpd_|nvs_flash|esp_netif_init|esp_event_loop_create_default'
for src in airngin_external airngin_cloud airngin_mqtt airngin_protocol airngin_database; do
    $CC -std=gnu11 -Wall -Wextra -Werror -I"$HERE/stubs" -I"$HERE" -I"$C/include" -I"$C/private_include" -I"$C" -I"$CJSON" \
        -c "$C/$src.c" -o "$OUT/$src.o"
    if nm -u "$OUT/$src.o" | grep -E "$FORBIDDEN"; then echo "FORBIDDEN reference in $src.c"; exit 1; fi
    echo "no forbidden network references in $src.c"
done

# Diagnostic logging must disappear completely when disabled, while all four
# supported diagnostic modes remain compile-clean (plain/AES, with/without secrets).
for mode in off plain aes aes_secrets; do
    defs=""
    case "$mode" in
        plain) defs="-DCONFIG_AIRNGIN_DIAGNOSTIC_LOGS=1" ;;
        aes) defs="-DCONFIG_AIRNGIN_DIAGNOSTIC_LOGS=1 -DCONFIG_AIRNGIN_USE_AES=1" ;;
        aes_secrets) defs="-DCONFIG_AIRNGIN_DIAGNOSTIC_LOGS=1 -DCONFIG_AIRNGIN_USE_AES=1 -DCONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS=1" ;;
    esac
    $CC -std=gnu11 -Wall -Wextra -Werror -I"$HERE/stubs" -I"$HERE" -I"$C/include" -I"$C/private_include" -I"$C" -I"$CJSON" $AESFLAGS $defs \
        -c "$C/airngin_mqtt.c" -o "$OUT/airngin_mqtt_diag_$mode.o"
    $CC -std=gnu11 -Wall -Wextra -Werror -I"$HERE/stubs" -I"$HERE" -I"$C/include" -I"$C/private_include" -I"$C" -I"$CJSON" $AESFLAGS $defs \
        -c "$C/airngin_protocol.c" -o "$OUT/airngin_protocol_diag_$mode.o"
done
if nm -u "$OUT/airngin_mqtt_diag_off.o" "$OUT/airngin_protocol_diag_off.o" | grep -E 'airngin_diag_|esp_log'; then
    echo "diagnostic references remain when CONFIG_AIRNGIN_DIAGNOSTIC_LOGS is off"; exit 1
fi
echo "diagnostic modes compile cleanly and disabled logs compile out"

# The same proof for the AES variant (the external path must stay free of Wi-Fi/NVS/HTTP/SNTP with AES enabled), plus the
# converse: a PLAIN build references no AES/GCM code at all ("no AES dependency in the hot path").
for src in airngin_external airngin_cloud airngin_mqtt airngin_protocol airngin_crypto airngin_database; do
    $CC -std=gnu11 -Wall -Wextra -Werror -I"$HERE/stubs" -I"$HERE" -I"$C/include" -I"$C/private_include" -I"$C" -I"$CJSON" $AESFLAGS \
        -DCONFIG_AIRNGIN_USE_AES=1 -c "$C/$src.c" -o "$OUT/${src}_aes.o"
    if nm -u "$OUT/${src}_aes.o" | grep -E "$FORBIDDEN"; then echo "FORBIDDEN reference in $src.c (AES build)"; exit 1; fi
    echo "no forbidden network references in $src.c (AES build)"
done
for src in airngin_external airngin_cloud airngin_mqtt airngin_protocol airngin_config; do
    if nm -u "$OUT/$src.o" 2>/dev/null | grep -E 'mbedtls_gcm|airngin_aes_'; then echo "AES reference in PLAIN $src.c"; exit 1; fi
done
$CC -std=gnu11 -Wall -Wextra -Werror -I"$HERE/stubs" -I"$HERE" -I"$C/include" -I"$C/private_include" -I"$C" -I"$CJSON" -c "$C/airngin_config.c" -o "$OUT/airngin_config.o"
if nm -u "$OUT/airngin_config.o" | grep -E 'mbedtls_gcm|airngin_aes_|mbedtls_base64'; then echo "AES reference in PLAIN airngin_config.c"; exit 1; fi
echo "PLAIN objects reference no AES/GCM code"

# Structural guard (provision.c is not host-compiled): the managed owner loop must reach the transport only
# through the provisioning-gated helper, never by calling airngin_transport_tick() directly.
if grep -n "airngin_transport_tick(" "$C/airngin_provision.c"; then echo "pv_task must use airngin_prov_transport_tick()"; exit 1; fi
grep -q "airngin_prov_transport_tick(" "$C/airngin_provision.c" || { echo "pv_task does not use the gated tick helper"; exit 1; }
echo "managed owner loop uses only the provisioning-gated transport tick"
# Cost safety (SMS / notifications can be charged): paid API calls are allowed only in the explicitly gated
# unified development console. Comments (// or * lines) are allowed to show usage elsewhere.
REPO_ROOT="$C/../.."
SERIAL_CONSOLE="$REPO_ROOT/main/airngin_test_console.c"
test -f "$SERIAL_CONSOLE" &&
grep -q '^config AIRNGIN_SERIAL_TEST_CONSOLE$' "$REPO_ROOT/main/Kconfig.projbuild" &&
grep -q '^#if CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE$' "$REPO_ROOT/main/main.c" || {
    echo "COST SAFETY: unified serial test console is not compile-time gated"; exit 1;
}
if grep -rnE 'airngin_send_(notification|sms|push)|airngin_database_(set|get|delete)' "$REPO_ROOT/main" "$REPO_ROOT/examples" --include='*.c' --include='*.h' --include='*.cpp' 2>/dev/null \
     | grep -vF "$SERIAL_CONSOLE:" \
     | grep -vE ':[0-9]+:[[:space:]]*(//|/\*|\*)'; then
    echo "COST SAFETY: an example/app calls a notification API"; exit 1
fi
echo "cost safety: paid API calls exist only in the explicitly gated unified serial console"
echo "ALL HOST TESTS PASSED"
