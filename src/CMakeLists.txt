# Copyright 2026 vsvs11
# Licensed under the Apache License, Version 2.0

FILE(GLOB_RECURSE app_sources "${CMAKE_SOURCE_DIR}/src/*.c")
FILE(GLOB dingrid_sources "${CMAKE_SOURCE_DIR}/lib/dingrid/src/*.c")

idf_component_register(
    SRCS ${app_sources} ${dingrid_sources}
    INCLUDE_DIRS "." "../include" "../lib/dingrid/include"
    REQUIRES driver esp_timer esp_wifi esp_netif esp_event nvs_flash lwip app_update mbedtls
)
