/* SPDX-License-Identifier: LicenseRef-Pinscope-Device-1.0
 * Copyright (c) 2026 Pinscope. See LICENSE: for use with the Pinscope service only. */
/*
 * A WIZnet W5500, W6100 or W6300 as an lwIP Ethernet interface, on top of
 * WIZnet's own ioLibrary_Driver. lwIP does TCP/IP and the chip only moves
 * Ethernet frames (MACRAW), so lwIP's sockets work as they do over WiFi.
 * wiznet.cmake builds it for the chip.
 */
#ifndef PS_WIZNET_H
#define PS_WIZNET_H

#include <stdbool.h>
#include "lwip/netif.h"

/* The wiring of WIZnet's EVB-Pico and EVB-Pico2 boards; define these to use other pins. */
#if PS_WIZNET_CHIP == 6300 /* QSPI through the PIO: four data pins in a row */
#ifndef PS_WIZNET_PIN_INT
#define PS_WIZNET_PIN_INT  15
#endif
#ifndef PS_WIZNET_PIN_CS
#define PS_WIZNET_PIN_CS   16
#endif
#ifndef PS_WIZNET_PIN_SCK
#define PS_WIZNET_PIN_SCK  17
#endif
#ifndef PS_WIZNET_PIN_IO0
#define PS_WIZNET_PIN_IO0  18
#endif
#ifndef PS_WIZNET_PIN_RST
#define PS_WIZNET_PIN_RST  22
#endif
#ifndef PS_WIZNET_QSPI_CLKDIV /* clock = clk_sys / (2 * this): 37.5 MHz at 150 MHz */
#define PS_WIZNET_QSPI_CLKDIV 2
#endif
#else /* W5500 and W6100: the hardware SPI */
#ifndef PS_WIZNET_SPI
#define PS_WIZNET_SPI      spi0
#endif
#ifndef PS_WIZNET_PIN_MISO
#define PS_WIZNET_PIN_MISO 16
#endif
#ifndef PS_WIZNET_PIN_CS
#define PS_WIZNET_PIN_CS   17
#endif
#ifndef PS_WIZNET_PIN_SCK
#define PS_WIZNET_PIN_SCK  18
#endif
#ifndef PS_WIZNET_PIN_MOSI
#define PS_WIZNET_PIN_MOSI 19
#endif
#ifndef PS_WIZNET_PIN_RST
#define PS_WIZNET_PIN_RST  20
#endif
#ifndef PS_WIZNET_SPI_HZ
#define PS_WIZNET_SPI_HZ   (33 * 1000 * 1000)
#endif
#endif

/*
 * Resets and checks the chip, adds `nif` as lwIP's default interface with
 * DHCP, and starts the task that moves frames. Call it once, from a task,
 * after lwIP is running (lwip_freertos_init). The MAC address comes from the
 * board's unique id (locally administered). False if the chip does not answer.
 */
bool ps_wiznet_start(struct netif *nif);

#endif
