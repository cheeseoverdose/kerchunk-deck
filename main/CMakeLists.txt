# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
idf_component_register(
    SRCS app_main.c hw_tdeck.c radio_tdeck.c tnb_glue.c app_common.c gps.c aprs_svc.c bal_svc.c tiles.c
         scr_map.c scr_main.c scr_bal.c scr_bt.c bt_parse.c bt_core.c bt_nimble.c ui/gfx.c ui/ui.c
    INCLUDE_DIRS . ui
    REQUIRES tlink tnb esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_uart esp_driver_i2s
             esp_driver_sdspi esp_adc esp_timer fatfs nvs_flash sdmmc esp_partition esp_rom vfs log wear_levelling
             bt esp_hw_support tjpgd)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation)
