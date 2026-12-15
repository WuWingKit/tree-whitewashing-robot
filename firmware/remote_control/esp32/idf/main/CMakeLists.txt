idf_component_register(SRCS "RemoteControl.cpp" "ota_boot.cpp" "cameras.c"
 "src/rc_protocol.c" "src/rc_ota_image.c"
 INCLUDE_DIRS "." REQUIRES tcp_transport arduino usb_host_uvc esp_http_server json esp_https_ota esp_http_client
 esp_timer esp_psram app_update nvs_flash esp_event esp_netif esp_wifi lwip esp_driver_spi esp_driver_gpio
 EMBED_FILES "index.html.gz")
target_compile_definitions(${COMPONENT_LIB} PRIVATE TREE_SENSOR_USB=1 ARDUINO_USB_CDC_ON_BOOT=0)
if(NOT DEFINED ROBOT_WIRING_PROFILE)
 message(FATAL_ERROR "Set ROBOT_WIRING_PROFILE explicitly: legacy=0, pcb_v1=1, pcb_v2=2")
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE ROBOT_WIRING_PROFILE=${ROBOT_WIRING_PROFILE})
if(ROBOT_WIRING_PROFILE EQUAL 2)
 target_sources(${COMPONENT_LIB} PRIVATE camera_link_esp.c src/camera_link.c src/brown_detection.c src/rc_visual_center.c
  brown_vision.cpp src/camera_image.c third_party/jpge/jpge.cpp)
 target_include_directories(${COMPONENT_LIB} PRIVATE src)
 target_compile_definitions(${COMPONENT_LIB} PRIVATE TREE_CAMERA_SPI=1)
 if(NOT TREE_CAMERA_TOPOLOGY STREQUAL "spi")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE TREE_CAMERA_STM32_HUB=1)
  target_sources(${COMPONENT_LIB} PRIVATE control_trace.c)
  # Arduino provides the panic callback wrapper. IDF component builds need
  # to route the panic entry to it as well as registering the callback.
  target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
 endif()
endif()
# Selective Arduino Update also builds HttpsOTAUpdate.cpp, whose includes need
# these IDF dependencies explicitly when COMPONENTS is restricted to main.
idf_component_get_property(arduino_lib arduino COMPONENT_LIB)
target_link_libraries(${arduino_lib} PUBLIC idf::esp_https_ota idf::esp_http_client)
