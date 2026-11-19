set(app_sources "main.c" "output.c" "provisioning_button.c")

if(CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE)
    list(APPEND app_sources "airngin_test_console.c" "airngin_test_console_parser.c")
endif()

idf_component_register(
    SRCS ${app_sources}
    INCLUDE_DIRS "."
    REQUIRES esp_driver_gpio airngin
    PRIV_REQUIRES esp_timer heap
)
