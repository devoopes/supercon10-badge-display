# Every road and train source in sources/ is built in; CONTRIBUTING.md explains how to add one.
file(GLOB sources ${CMAKE_CURRENT_LIST_DIR}/../sources/*.c)
# And every layout in layouts/. The linker leaves out the ones this badge does not use.
file(GLOB layouts ${CMAKE_CURRENT_LIST_DIR}/../layouts/*.c)
# And every extra in extras/.
file(GLOB extras ${CMAKE_CURRENT_LIST_DIR}/../extras/*.c)
idf_component_register(SRCS "main.c" "panel.c" "render.c" "alerts.c" "battery_log.c" "schedule.c" "store.c" "update.c" "weather.c"
                            "moon.c" "meteors.c" "fonts.c" ${sources} ${layouts} ${extras} ${BADGE_FILES}/places.c
                       INCLUDE_DIRS "." "../sources" "../layouts" "../extras" ${BADGE_FILES}
                       REQUIRES esp_wifi esp_event esp_netif esp_http_client nvs_flash json
                                mbedtls esp_timer driver esp_adc app_update esp_app_format spi_flash lwip)
# Who this badge is and its update key; ./push-update writes the header and passes this.
if(BADGE_IDENTITY_DIR)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BADGE_IDENTITY=1)
    target_include_directories(${COMPONENT_LIB} PRIVATE ${BADGE_IDENTITY_DIR})
    message(STATUS "Updates over Wi-Fi: on")
else()
    message(STATUS "Updates over Wi-Fi: off (build with ./push-update to turn on)")
endif()
# -DFAIL_TRIAL=1 makes an update that always fails its trial, to test going back.
if(FAIL_TRIAL)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FAIL_TRIAL=1)
endif()
if(FAST_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FAST_TEST=1)
    message(STATUS "Fast refresh bench test build")
endif()
if(PANEL_DIAGNOSTIC)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PANEL_DIAGNOSTIC=1)
    message(STATUS "Panel diagnostic build")
endif()
