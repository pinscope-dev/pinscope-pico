/*
 * Pinscope on a Pico 2 W, or on a WIZnet W5500-, W6100- or W6300-EVB-Pico2
 * (Ethernet, built with -DPINSCOPE_NET=w5500, w6100 or w6300): a small web page on port 80, reachable through
 * the device's Pinscope address, plus metrics and logs.
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#if PS_WIZNET_CHIP
#include "pico/async_context_freertos.h"
#include "pico/lwip_freertos.h"
#include "ps_wiznet.h"
#define STR_(x) #x
#define STR(x) STR_(x)
#define BOARD_NAME "W" STR(PS_WIZNET_CHIP) "-EVB-Pico2"
#else
#include "pico/cyw43_arch.h" /* before lwIP's sockets, which define a poll() macro */
#define BOARD_NAME "Pico 2 W"
#endif
#include "pico/stdlib.h"
#include "lwip/sockets.h"

#include "pinscope.h"

static void serve(void)
{
    int server = lwip_socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = PP_HTONS(80) };
    if (lwip_bind(server, (struct sockaddr *)&addr, sizeof(addr)) != 0 || lwip_listen(server, 2) != 0) {
        printf("cannot listen on port 80\n");
        return;
    }
    for (;;) {
        int client = lwip_accept(server, NULL, NULL);
        if (client < 0) {
            continue;
        }
        char request[1024], page[192], head[128];
        /* Read the whole request: closing with unread bytes resets the
         * connection, and the reply would be lost. */
        size_t got = 0;
        while (got < sizeof(request) - 1) {
            int n = (int)lwip_recv(client, request + got, sizeof(request) - 1 - got, 0);
            if (n <= 0) {
                break;
            }
            got += (size_t)n;
            request[got] = '\0';
            if (strstr(request, "\r\n\r\n")) {
                break;
            }
        }
        if (strncmp(request, "GET /crash ", 11) == 0) { /* for testing crash reports: a write to nowhere, like a real bug */
            printf("crashing on purpose\n");
            vTaskDelay(pdMS_TO_TICKS(1000)); /* the log line goes out first */
            *(volatile unsigned *)0xF0000000u = 1;
        }
        int body = snprintf(page, sizeof(page), "<!doctype html><title>" BOARD_NAME "</title><h1>Hello from a " BOARD_NAME "</h1><p>Up for %lu s.</p>",
                            (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000));
        int n = snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", body);
        lwip_send(client, head, n, 0);
        lwip_send(client, page, body, 0);
        lwip_close(client);
    }
}

#if PS_WIZNET_CHIP
static async_context_freertos_t s_context;
static struct netif s_eth;

/* lwIP on its own (no WiFi chip to start it), then the WIZnet chip under it. */
static bool network_start(void)
{
    async_context_freertos_config_t config = async_context_freertos_default_config();
    if (!async_context_freertos_init(&s_context, &config) || !lwip_freertos_init(&s_context.core)) {
        printf("lwIP did not start\n");
        return false;
    }
    if (!ps_wiznet_start(&s_eth)) {
        printf("the WIZnet chip does not answer\n");
        return false;
    }
    while (!netif_is_link_up(&s_eth) || ip4_addr_isany_val(*netif_ip4_addr(&s_eth))) {
        vTaskDelay(pdMS_TO_TICKS(200)); /* cable and DHCP */
    }
    printf("Ethernet: %s\n", ip4addr_ntoa(netif_ip4_addr(&s_eth)));
    return true;
}
#else
static bool network_start(void)
{
    if (cyw43_arch_init()) {
        printf("WiFi chip did not start\n");
        return false;
    }
    cyw43_arch_enable_sta_mode();
    while (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK, 30000)) {
        printf("WiFi: not connected, trying again\n");
    }
    return true;
}
#endif

static void main_task(void *arg)
{
    (void)arg;
    if (!network_start()) {
        vTaskDelete(NULL);
    }
    pinscope_start(&(pinscope_config_t){ .project_key = PINSCOPE_KEY }); /* the one line */
    serve();
}

int main(void)
{
    stdio_init_all();
    xTaskCreate(main_task, "main", 2048, NULL, tskIDLE_PRIORITY + 1, NULL);
    vTaskStartScheduler();
}
