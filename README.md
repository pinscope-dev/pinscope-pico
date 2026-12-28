# Pinscope for the Raspberry Pi Pico 2 W

Remote access, logs, metrics, HardFault reports and A/B firmware updates for the
Pico 2 W with the Pico SDK, over one outbound connection to
[Pinscope](https://pinscope.dev). About 9 KB of RAM (and 4 KB more
for a moment while it writes flash), no TLS library. Also for
WIZnet's Ethernet boards with the same RP2350: [W5500, W6100 and W6300](#ethernet-wiznet-w5500-w6100-and-w6300).

Featured on [Hackaday](https://hackaday.com/2026/11/27/esp32-remote-access-done-light/) and [CNX Software](https://www.cnx-software.com/2026/11/25/pinscope-a-web-based-remote-access-and-vulnerability-tracking-solution-for-esp32-zephyr-pico-2-w-and-linux-sbcs/).

## Try it in five minutes

You need CMake, Ninja and the Arm GCC (`arm-none-eabi-gcc`; on macOS
`brew install --cask gcc-arm-embedded`, on Debian or Ubuntu
`sudo apt install gcc-arm-none-eabi`), and the project key from **Connect a
device** in the [dashboard](https://pinscope.dev/#/).

```sh
git clone https://github.com/pinscope-dev/pinscope-pico && cd pinscope-pico
PINSCOPE_KEY=psk_... WIFI_SSID=... WIFI_PASSWORD=... cmake -S sample -B build -G Ninja
cmake --build build
```

Hold BOOTSEL while plugging the board in and copy `build/pinscope_pico.uf2` to
it. Without `PICO_SDK_PATH`, the Pico SDK 2.3.1 and the FreeRTOS kernel are
downloaded into `build/` the first time.

For updates, the board needs the A/B partition table once:
`picotool partition create sample/partitions.json pt.uf2`, copy `pt.uf2` to the
board, then the sample. Upload `pinscope_pico.uf2` under Firmware.

## Use it in your project

Clone this repository next to your project, then in `CMakeLists.txt`, after
`pico_sdk_init()`:

```cmake
include(pinscope-pico/pinscope.cmake)
target_link_libraries(app pinscope pico_cyw43_arch_lwip_sys_freertos FreeRTOS-Kernel-Heap4)
```

and once WiFi is connected:

```c
#include "pinscope.h"

pinscope_start(&(pinscope_config_t){ .project_key = "psk_..." });
```

`lwipopts.h` needs `NO_SYS 0`, `LWIP_SOCKET 1` and `LWIP_NETIF_LOOPBACK 1`; the
build says so if not. Take `MEM_SIZE`, `TCP_WND`, `TCP_SND_BUF` and
`LWIP_LOOPBACK_MAX_PBUFS` from `sample/lwipopts.h` too: with less memory a
large page can stop the network. `printf` output becomes the device log.

## Ethernet: WIZnet W5500, W6100 and W6300

For the W5500-EVB-Pico2, W6100-EVB-Pico2 and W6300-EVB-Pico2. No WiFi settings,
the cable and DHCP are enough:

```sh
PINSCOPE_KEY=psk_... cmake -S sample -B build -G Ninja -DPINSCOPE_NET=w5500   # or w6100, w6300
cmake --build build
```

These boards have 2 MB of flash: for updates use `sample/partitions-2m.json`.

The chip is driven by WIZnet's own
[ioLibrary_Driver](https://github.com/Wiznet/ioLibrary_Driver) (MIT), and the
W6300 by the QSPI code of [WIZnet-PICO-C](https://github.com/WIZnet-ioNIC/WIZnet-PICO-C)
too, both downloaded into `build/` at a fixed version. `eth/ps_wiznet.c` joins
them to lwIP and FreeRTOS, so your code uses lwIP's sockets as it would over
WiFi. In your own project:

```cmake
include(pinscope-pico/pinscope.cmake)
include(pinscope-pico/eth/wiznet.cmake)
pinscope_wiznet(w5500)
target_link_libraries(app pinscope pinscope_wiznet pico_async_context_freertos
  pico_lwip_freertos FreeRTOS-Kernel-Heap4)
```

then `ps_wiznet_start()` before `pinscope_start()`, as in `sample/main.c`. Other
pins: `eth/ps_wiznet.h`.

## Post-quantum handshake (optional)

Call `pinscope_use_post_quantum();` before `pinscope_start()` (or build the
sample with `-DPINSCOPE_PQ=ON`) to agree the session keys with X25519 and
ML-KEM-768 (FIPS 203) together, as browsers now do for HTTPS, so traffic
recorded today stays closed even if X25519 is broken later. As on the ESP32,
ML-KEM runs on a short-lived task with a 6 KB stack and gives all its memory
back before the session starts, so the RAM held while connected stays the
same. It adds 14.7 KB of flash. ML-KEM is
[mlkem-native](https://github.com/pq-code-package/mlkem-native) (Apache-2.0,
ISC or MIT), in `mlkem/`. The server still proves who it is with X25519.

Documentation: https://pinscope.dev/docs/pico

## Free tools in the browser

No account needed, and your files stay in the browser:

- [Cortex-M HardFault decoder](https://pinscope.dev/tools/cortex-m-hardfault-decoder): CFSR,
  HFSR and the fault addresses explained.
- [UF2 converter](https://pinscope.dev/tools/uf2-converter): UF2 to .bin and back.

## Licence

Source-available: the licence in `LICENSE` allows use in any product, including
commercial ones, for connecting to [Pinscope](https://pinscope.dev). Questions:
hello@pinscope.dev.

News and releases: [X](https://x.com/pinscope_dev)
