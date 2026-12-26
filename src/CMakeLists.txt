# Copyright 2026 vsvs11
# Licensed under the Apache License, Version 2.0

FILE(GLOB_RECURSE app_sources "${CMAKE_SOURCE_DIR}/src/*.c")
FILE(GLOB dingrid_sources "${CMAKE_SOURCE_DIR}/lib/dingrid/src/*.c")
FILE(GLOB laos_v2_bash_sources "${CMAKE_SOURCE_DIR}/os/v2/bin/bash/*.c")
FILE(GLOB laos_v2_util_sources "${CMAKE_SOURCE_DIR}/os/v2/bin/utils/*.c")

idf_component_register(
    SRCS ${app_sources} ${dingrid_sources}
         "${CMAKE_SOURCE_DIR}/os/v2/kernel/vfs.c"
         "${CMAKE_SOURCE_DIR}/os/v2/kernel/syscall.c"
         "${CMAKE_SOURCE_DIR}/os/v2/bin/shell.c"
         "${CMAKE_SOURCE_DIR}/os/v2/bin/lcc.c"
         "${CMAKE_SOURCE_DIR}/os/lang/laos_vm.c"
         ${laos_v2_bash_sources}
         ${laos_v2_util_sources}
    INCLUDE_DIRS "." "../include" "../lib/dingrid/include"
                 "../os/v2/include" "../os/lang" "../os/v2/bin/utils"
    REQUIRES driver esp_timer esp_wifi esp_netif esp_event nvs_flash lwip app_update mbedtls
)
