# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
idf_component_register(
    SRCS ballistics/ballistics.c ballistics/ammo.c ballistics/optics.c ballistics/compass.c
         navigate/navigate.c navigate/nav_geo.c navigate/nav_nz.c
         aprs/aprs_fmt.c aprs/ax25.c position/nmea.c weather/weather.c
    INCLUDE_DIRS . shim)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-parameter)
