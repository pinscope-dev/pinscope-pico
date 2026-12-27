/* SPDX-License-Identifier: LicenseRef-Pinscope-Device-1.0
 * Copyright (c) 2026 Pinscope. See LICENSE: for use with the Pinscope service only. */
/*
 * Joins WIZnet's ioLibrary_Driver (registers and buffers of the W5500, W6100
 * and W6300) to lwIP and FreeRTOS. Socket 0 runs in MACRAW mode with all of
 * the chip's buffer memory; the other seven sockets are unused.
 *
 * One task polls for received frames, the PHY link and the health of the
 * chip; transmission happens in lwIP's thread. A mutex keeps the two apart.
 */
#include <string.h>

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/unique_id.h"

#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/pbuf.h"
#include "lwip/tcpip.h"
#include "netif/ethernet.h"

#include "ps_wiznet.h"
#include "wizchip_conf.h"
#if _WIZCHIP_ == W6300
#include "wizchip_qspi_pio.h"
#endif

#if _WIZCHIP_ == W6300
#define BUFFER_KB 32
#else
#define BUFFER_KB 16
#endif

#define FRAME_MIN 60 /* without the checksum, which the chip adds */
#define FRAME_MAX 1514

static SemaphoreHandle_t s_lock;
static uint8_t s_mac[6];
static uint8_t s_tx[FRAME_MAX], s_rx[FRAME_MAX]; /* used under the lock */

/* ---- the bus ---- */

#if _WIZCHIP_ == W6300

static bool bus_init(void) /* WIZnet's QSPI driver on the PIO */
{
    static const wiznet_spi_config_t config = {
        .clock_div_major = PS_WIZNET_QSPI_CLKDIV,
        .clock_pin = PS_WIZNET_PIN_SCK,
        .data_io0_pin = PS_WIZNET_PIN_IO0,
        .data_io1_pin = PS_WIZNET_PIN_IO0 + 1,
        .data_io2_pin = PS_WIZNET_PIN_IO0 + 2,
        .data_io3_pin = PS_WIZNET_PIN_IO0 + 3,
        .cs_pin = PS_WIZNET_PIN_CS,
        .reset_pin = PS_WIZNET_PIN_RST,
        .irq_pin = PS_WIZNET_PIN_INT,
    };
    wiznet_spi_handle_t spi = wiznet_spi_pio_open(&config);
    if (!spi) {
        return false; /* no free PIO state machine or DMA channel */
    }
    (*spi)->set_active(spi);
    (*spi)->frame_end();
    reg_wizchip_cs_cbfunc((*spi)->frame_start, (*spi)->frame_end);
    reg_wizchip_qspi_cbfunc((*spi)->read_byte, (*spi)->write_byte);
    return true;
}

#else

static void cs_low(void) { gpio_put(PS_WIZNET_PIN_CS, 0); }
static void cs_high(void) { gpio_put(PS_WIZNET_PIN_CS, 1); }
static void spi_rd(uint8_t *buf, uint16_t len) { spi_read_blocking(PS_WIZNET_SPI, 0, buf, len); }
static void spi_wr(uint8_t *buf, uint16_t len) { spi_write_blocking(PS_WIZNET_SPI, buf, len); }
static void spi_wr8(uint8_t v) { spi_wr(&v, 1); }
static uint8_t spi_rd8(void)
{
    uint8_t v;
    spi_rd(&v, 1);
    return v;
}

static bool bus_init(void)
{
    spi_init(PS_WIZNET_SPI, PS_WIZNET_SPI_HZ);
    gpio_set_function(PS_WIZNET_PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PS_WIZNET_PIN_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(PS_WIZNET_PIN_MISO, GPIO_FUNC_SPI);
    gpio_init(PS_WIZNET_PIN_CS);
    gpio_put(PS_WIZNET_PIN_CS, 1);
    gpio_set_dir(PS_WIZNET_PIN_CS, GPIO_OUT);
    reg_wizchip_cs_cbfunc(cs_low, cs_high);
#if _WIZCHIP_ == W6100
    reg_wizchip_spi_cbfunc(spi_rd8, spi_wr8, spi_rd, spi_wr);
#else
    reg_wizchip_spi_cbfunc(spi_rd8, spi_wr8);
    reg_wizchip_spiburst_cbfunc(spi_rd, spi_wr);
#endif
    return true;
}

#endif

/* ---- the chip ---- */

static bool chip_present(void)
{
#if _WIZCHIP_ == W5500
    return getVERSIONR() == 0x04;
#else
    return getCIDR() == (_WIZCHIP_ == W6300 ? 0x6300 : 0x6100);
#endif
}

static bool link_up(void)
{
#if _WIZCHIP_ == W5500
    return (getPHYCFGR() & PHYCFGR_LNK_ON) != 0;
#else
    return (getPHYSR() & PHYSR_LNK) != 0;
#endif
}

/* The chip clears the register within microseconds. If it stopped answering,
 * go on: the caller sees no SENDOK or a wrong socket state. */
static void command(uint8_t cmd)
{
    setSn_CR(0, cmd);
    for (int i = 0; i < 1000 && getSn_CR(0); i++) {
    }
}

static bool open_macraw(void)
{
    command(Sn_CR_CLOSE);
    setSn_IR(0, 0x1F);
#if _WIZCHIP_ == W5500
    setSn_MR(0, Sn_MR_MACRAW | Sn_MR_MFEN); /* only frames for our MAC, broadcast and multicast */
#else
    setSn_MR(0, Sn_MR_MACRAW | Sn_MR_MF);
#endif
    command(Sn_CR_OPEN);
    for (int i = 0; i < 1000; i++) { /* the state follows the command within microseconds */
        if (getSn_SR(0) == SOCK_MACRAW) {
            return true;
        }
    }
    return false;
}

static bool chip_init(void)
{
    gpio_init(PS_WIZNET_PIN_RST);
    gpio_put(PS_WIZNET_PIN_RST, 0);
    gpio_set_dir(PS_WIZNET_PIN_RST, GPIO_OUT);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_put(PS_WIZNET_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100)); /* the PLL, and the W6x00's own start */

    if (!chip_present()) {
        return false;
    }
    uint8_t kb[2][_WIZCHIP_SOCK_NUM_] = { { BUFFER_KB }, { BUFFER_KB } }; /* all of it to socket 0 */
    if (ctlwizchip(CW_INIT_WIZCHIP, kb) != 0) {
        return false;
    }
#if _WIZCHIP_ != W5500
    NETUNLOCK();
#endif
    setSHAR(s_mac);
    return open_macraw();
}

/* One received frame, or NULL when there is none (or it was dropped).
 * In the buffer each frame follows its length, which counts itself. */
static struct pbuf *receive(void)
{
    uint16_t avail = getSn_RX_RSR(0);
    if (avail < 2) {
        return NULL;
    }
    uint8_t head[2];
    wiz_recv_data(0, head, sizeof(head));
    command(Sn_CR_RECV); /* without it the next read starts at the length again */
    uint16_t total = (uint16_t)((head[0] << 8) | head[1]);
    if (total < 2 + 14 || total > avail || total - 2 > FRAME_MAX) {
        open_macraw(); /* out of step with the buffer: start the socket again */
        return NULL;
    }
    uint16_t len = (uint16_t)(total - 2);
    struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_POOL);
    if (p) {
        wiz_recv_data(0, s_rx, len);
        pbuf_take(p, s_rx, len);
    } else {
        wiz_recv_ignore(0, len);
    }
    command(Sn_CR_RECV);
    return p;
}

static err_t transmit(const struct pbuf *p)
{
    uint16_t len = pbuf_copy_partial(p, s_tx, p->tot_len, 0);
    if (len < FRAME_MIN) {
        memset(s_tx + len, 0, FRAME_MIN - len);
        len = FRAME_MIN;
    }
    TickType_t start = xTaskGetTickCount();
    while (getSn_TX_FSR(0) < len) {
        if (xTaskGetTickCount() - start > pdMS_TO_TICKS(100)) {
            return ERR_TIMEOUT;
        }
    }
    setSn_IR(0, Sn_IR_SENDOK);
    wiz_send_data(0, s_tx, len);
    command(Sn_CR_SEND);
    /* The next SEND only after this one is out. */
    start = xTaskGetTickCount();
    while (!(getSn_IR(0) & Sn_IR_SENDOK)) {
        if (xTaskGetTickCount() - start > pdMS_TO_TICKS(100)) {
            open_macraw();
            return ERR_TIMEOUT;
        }
    }
    return ERR_OK;
}

/* ---- lwIP ---- */

static err_t output(struct netif *nif, struct pbuf *p)
{
    (void)nif;
    if (p->tot_len > FRAME_MAX) {
        return ERR_BUF;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    err_t err = transmit(p);
    xSemaphoreGive(s_lock);
    return err;
}

static err_t netif_setup(struct netif *nif)
{
    nif->name[0] = 'e';
    nif->name[1] = '0';
    nif->output = etharp_output;
    nif->linkoutput = output;
    nif->mtu = 1500;
    nif->hwaddr_len = ETH_HWADDR_LEN;
    memcpy(nif->hwaddr, s_mac, ETH_HWADDR_LEN);
    nif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_IGMP;
#if LWIP_NETIF_HOSTNAME
    netif_set_hostname(nif, "pinscope");
#endif
    return ERR_OK;
}

static void eth_task(void *arg)
{
    struct netif *nif = arg;
    bool link = false;
    TickType_t checked = xTaskGetTickCount();
    for (;;) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        struct pbuf *p = receive();
        bool now_link = link;
        if (xTaskGetTickCount() - checked >= pdMS_TO_TICKS(250)) {
            /* A chip that lost power or was reset has its socket closed: set it up again. */
            bool ok = (chip_present() && getSn_SR(0) == SOCK_MACRAW) || chip_init();
            now_link = ok && link_up();
            checked = xTaskGetTickCount();
        }
        xSemaphoreGive(s_lock);

        if (p && nif->input(p, nif) != ERR_OK) {
            pbuf_free(p);
        }
        if (now_link != link) {
            link = now_link;
            LOCK_TCPIP_CORE();
            if (link) {
                netif_set_link_up(nif); /* lwIP asks DHCP again by itself */
            } else {
                netif_set_link_down(nif);
            }
            UNLOCK_TCPIP_CORE();
        }
        if (!p) {
            vTaskDelay(1); /* nothing waiting: look again next tick */
        }
    }
}

bool ps_wiznet_start(struct netif *nif)
{
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    s_mac[0] = 0x02; /* locally administered, unicast */
    memcpy(&s_mac[1], &id.id[PICO_UNIQUE_BOARD_ID_SIZE_BYTES - 5], 5);

    s_lock = xSemaphoreCreateMutex();
    if (!s_lock || !bus_init() || !chip_init()) {
        return false;
    }
    LOCK_TCPIP_CORE();
    netif_add(nif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, NULL, netif_setup, tcpip_input);
    netif_set_default(nif);
    netif_set_up(nif);
    dhcp_start(nif);
    UNLOCK_TCPIP_CORE();
    return xTaskCreate(eth_task, "ethernet", 1024, nif, tskIDLE_PRIORITY + 3, NULL) == pdPASS;
}
