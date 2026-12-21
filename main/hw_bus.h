// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// What the radio driver needs from the board (hw_tdeck.c, tbeam/hw_tbeam1w.c): the SPI bus the radio is on
#ifndef HW_BUS_H
#define HW_BUS_H
#include "driver/spi_master.h"
extern spi_host_device_t hw_spi_host;
#endif
