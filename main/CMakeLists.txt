# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
#
# One firmware, two boards (main/Kconfig.projbuild): the services, the radio and the link are shared; each board has
# its own hardware layer and screens. The requirements are the same for both, as ESP-IDF reads them before it reads
# the board choice.
set(shared radio.c tnb_glue.c app_common.c gps.c aprs_svc.c)
if(CONFIG_KD_BOARD_TBEAM1W)
    # The T-Beam 1W: the 128 x 64 OLED and two buttons, a breadcrumb map, settings on the buttons or over its own Wi-Fi
    set(board tbeam/tb_main.c tbeam/hw_tbeam1w.c tbeam/oled.c tbeam/tb_ui.c tbeam/tb_screens.c tbeam/tb_edit.c
              tbeam/tb_settings.c tbeam/tb_json.c tbeam/tb_web.c)
    set(embed tbeam/settings.html)
    set(board_def KD_TBEAM1W=1)
else()
    set(board app_main.c hw_tdeck.c bal_svc.c tiles.c scr_map.c scr_main.c scr_bal.c scr_bt.c bt_parse.c bt_core.c
              bt_nimble.c ui/gfx.c ui/ui.c)
    set(embed)
    set(board_def KD_TBEAM1W=0)
endif()

idf_component_register(
    SRCS ${shared} ${board}
    INCLUDE_DIRS . ui tbeam
    EMBED_TXTFILES ${embed}
    REQUIRES tlink tnb esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_uart esp_driver_i2s
             esp_driver_sdspi esp_adc esp_timer fatfs nvs_flash sdmmc esp_partition esp_rom vfs log wear_levelling
             bt esp_hw_support esp_wifi esp_netif esp_event esp_http_server lwip json)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ${board_def})
