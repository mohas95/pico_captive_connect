# Pico Captive Portal and MQTT Client
#### Author: Mohamed Debbagh
#### Version: v0.2.0 — see [CHANGES.md](CHANGES.md)

This library provides a **captive portal and network provisioning system** for the **Raspberry Pi Pico W / Pico 2 W**.
Your project can bring up its own Wi-Fi network for configuration, save the settings in flash,
join your Wi-Fi network, and connect and publish to an MQTT broker. If anything drops, it reconnects on its own.

---

## Features

- **Captive portal (setup mode)**
  - Starts the Pico as an access point (`SSID: PicoSetup`, password `pico1234`, both configurable).
  - Built-in DHCP server and DNS redirect: phones show a "Sign in to network" prompt that opens the setup page.
  - Setup page at `http://192.168.4.1/`.

- **Station mode (joined to your Wi-Fi)**
  - Joins the saved network in the background (`net_init()` doesn't block).
  - Configuration page at the device's IP for MQTT settings, hostname, and re-provisioning.
  - The device's hostname appears in your router's client list.

- **Self-healing connections**
  - Wi-Fi loss: rejoins automatically with backoff. Reboots only as a last resort after 10 minutes (configurable).
  - Router slow to start: 3 join attempts before falling back to setup mode. Setup mode keeps retrying the saved network every 3 minutes while nobody is using the setup page.
  - MQTT: connects and reconnects automatically, and re-subscribes your topics on every reconnect.

- **MQTT**
  - Publish with QoS 0/1 and retain.
  - Multiple subscriptions with `+` / `#` wildcards, each with its own callback.
  - Callbacks run in your main loop, not in an interrupt, so it's safe to publish or print from them.

---

## Requirements

- Raspberry Pi Pico W or Pico 2 W
- Pico SDK 2.0 or newer
- CMake build system

---

## API Reference

```c
// Version
#define PICO_CAPTIVE_CONNECT_VERSION_STRING "0.2.0"

// Initialise networking. Non-blocking: starts joining the saved Wi-Fi network,
// or starts setup mode if none is saved.
void net_init();

// Background service. Call often (every 10–100 ms) from the main loop.
// Handles Wi-Fi/MQTT reconnection and delivers incoming MQTT messages.
void net_task();

// Wi-Fi state
bool net_is_connected();      // joined to Wi-Fi with an IP address
bool net_in_setup_mode();     // setup access point is running
const char* net_hostname();   // configured hostname, or "pico-XXXXXX" from the board ID

// MQTT state
bool mqtt_is_connected();     // MQTT session is up

// Publish. Returns false if not connected or the send queue is full (try again later).
bool publish_mqtt(const char* topic, const char* payload, size_t len);
bool publish_mqtt_ex(const char* topic, const char* payload, size_t len, uint8_t qos, bool retain);

// Subscribe. Can be called any time, even before the broker is connected;
// the library re-subscribes automatically after every reconnect.
// Supports '+' and '#' wildcards.
bool subscribe_mqtt(const char* topic, mqtt_message_callback_t cb);

typedef void (*mqtt_message_callback_t)(const char* topic, const char* payload, size_t len);

// Kept for compatibility with v0.1. Connecting is automatic, so you don't need these.
bool mqtt_connect();
void mqtt_try_connect();
```

### Rules for using the library safely

1. Call all library functions from **one core**, from normal code (your main loop), **not** from interrupts or timer callbacks.
2. Call `net_task()` often. Incoming messages are buffered (4 by default) between calls.
3. Link only this library for Wi-Fi. It uses `pico_cyw43_arch_lwip_threadsafe_background`, so don't also link `pico_cyw43_arch_lwip_poll` or the FreeRTOS variant.
4. If you use **core 1**, call `flash_safe_execute_core_init()` on core 1. Otherwise saving settings from the web pages will fail, because flash can't be written while core 1 is running from it.
5. One MQTT message (topic + payload + about 10 bytes) must fit in `MQTT_OUTPUT_RINGBUF_SIZE` (1024 bytes by default).
6. Give each device a unique hostname, or leave it blank to use the unique default. The hostname is also the MQTT client ID, and brokers disconnect duplicates.

---

## Example usage

To add this library to your C++ project:

```bash
git clone https://github.com/mohas95/pico_captive_connect.git
```

Then in your `CMakeLists.txt`:

```cmake
add_subdirectory(<path to library>/pico_captive_connect)

target_link_libraries(my_project pico_captive_connect)
```

Then in your project code:

```cpp
#include "pico/stdlib.h"
#include "pico_captive_connect.h"
#include "hardware/watchdog.h"
#include <cstdio>
#include <cstring>

#define MQTT_SUB_TOPIC "nutrino/cmd"
#define MQTT_PUB_TOPIC "sensors/temp"

// Runs inside net_task(), in normal main-loop context.
void on_mqtt_message(const char* topic, const char* payload, size_t len) {
    printf("[MQTT RX] topic=%s payload=%.*s\n", topic, (int)len, payload);

    if (len == 5 && strncmp(payload, "calph", 5) == 0) {
        printf("starting ph_cal\n");
    } else if (len == 5 && strncmp(payload, "calec", 5) == 0) {
        printf("starting ec_cal\n");
    }
}

int main() {
    stdio_init_all();

    net_init();                                        // returns immediately
    subscribe_mqtt(MQTT_SUB_TOPIC, on_mqtt_message);   // once; re-subscribed automatically

    watchdog_enable(8000, true);                       // RP2040 hardware max is ~8.3 s

    absolute_time_t next_pub = get_absolute_time();

    while (true) {
        watchdog_update();
        net_task();

        if (mqtt_is_connected() && time_reached(next_pub)) {
            char msg[64];
            int n = snprintf(msg, sizeof(msg), "{\"temp\":%.2f}", 21.5f);

            if (publish_mqtt(MQTT_PUB_TOPIC, msg, (size_t)n)) {
                next_pub = make_timeout_time_ms(1000);
            } else {
                next_pub = make_timeout_time_ms(5000);   // queue full: back off
            }
        }

        sleep_ms(10);
    }
}
```

A complete example is in [`src/main.cpp`](src/main.cpp). It builds when this repo is the top-level CMake project.

---

## Configuration

### lwIP settings (`lwipopts.h`)

The library ships a tuned `config/lwipopts.h` and uses it by default.
**If your project already has its own `lwipopts.h`**, turn the default off *before* `add_subdirectory()`:

```cmake
set(PICO_CAPTIVE_CONNECT_DEFAULT_LWIPOPTS OFF CACHE BOOL "" FORCE)
add_subdirectory(<path to library>/pico_captive_connect)
```

Your file must enable at least `NO_SYS 1`, `LWIP_TCP`, `LWIP_UDP`, `LWIP_DHCP`, `LWIP_DNS`, `LWIP_NETIF_HOSTNAME`, and set
`MEMP_NUM_SYS_TIMEOUT` to at least `LWIP_NUM_SYS_TIMEOUT_INTERNAL + 1`. Copying the MQTT and TCP sizes from `config/lwipopts.h` is recommended.

### Library settings

Override any of these with `target_compile_definitions` on your executable. Defaults are in `include/pcc_config.h`.

```cmake
target_compile_definitions(my_project PRIVATE
    PCC_AP_SSID="GreenhouseSetup"
    PCC_AP_PASSWORD="choose-a-password"
    PCC_WIFI_PM=CYW43_NONE_PM          # most reliable link, higher current draw
)
```

| Setting | Default | Meaning |
|---|---|---|
| `PCC_AP_SSID` / `PCC_AP_PASSWORD` | `PicoSetup` / `pico1234` | Setup network name and password (8+ chars) |
| `PCC_AP_STA_RETRY_MS` | 3 min | In setup mode, how often to retry the saved Wi-Fi network (skipped while someone is connected) |
| `PCC_WIFI_AUTH` | `CYW43_AUTH_WPA2_MIXED_PSK` | Use `CYW43_AUTH_WPA3_WPA2_AES_PSK` for WPA3 networks |
| `PCC_WIFI_PM` | `CYW43_DEFAULT_PM` | Wi-Fi power saving; `CYW43_NONE_PM` for maximum reliability |
| `PCC_STA_CONNECT_TIMEOUT_MS` | 20 s | Time allowed per join attempt |
| `PCC_STA_BOOT_ATTEMPTS` | 3 | Join attempts after boot before falling back to setup mode |
| `PCC_STA_RETRY_MAX_MS` | 60 s | Longest wait between join attempts |
| `PCC_LINK_LOSS_REBOOT_MS` | 10 min | Reboot if Wi-Fi has been down this long (`0` = never) |
| `PCC_MQTT_KEEPALIVE_S` | 30 | MQTT keep-alive; dead connections are detected after ~1.5× this |
| `PCC_MQTT_RETRY_MIN_MS` / `_MAX_MS` | 2 s / 60 s | MQTT reconnect backoff |
| `PCC_MQTT_MAX_SUBS` | 8 | Maximum number of `subscribe_mqtt()` topics |
| `PCC_MQTT_RX_QUEUE` | 4 | Incoming messages buffered between `net_task()` calls |
| `PCC_MQTT_RX_PAYLOAD_MAX` | 512 | Longer incoming payloads are truncated |
| `CREDS_FLASH_OFFSET` | last 64 KB of flash | Where settings are stored |

---

## User Interface Usage

1. **First boot**
   - The device starts in **setup mode**.
   - Connect your phone/PC to Wi-Fi network **PicoSetup** (password **pico1234**).
   - Your phone should prompt you to sign in. If not, open http://192.168.4.1/.
   - Enter your Wi-Fi network, password, and optionally a hostname, then press **Save & Connect**.

2. **Joined to your Wi-Fi**
   - The device reboots and joins your network.
   - Find it by hostname (or IP) in your router's client list and open `http://<device-ip>/`.
   - Enter the MQTT broker host, port, username and password, then press **Save & Reboot**. Leaving the password blank keeps the saved one.

3. **Re-provision**
   - Press **Re-Provision Wi-Fi** on the configuration page to forget the Wi-Fi network and return to setup mode. MQTT settings are kept.
   - If the saved network can't be reached at boot, the device enters setup mode by itself and keeps retrying the saved network in the background.

---

## Troubleshooting

All library messages go to the serial/USB console with a prefix (`[NET]`, `[MQTT]`, `[PORTAL]`, `[STA HTTP]`, `[CREDS]`).

| Message | What it means |
|---|---|
| `[NET] Join failed: wrong password` | Re-provision with the correct password |
| `[NET] Join failed: network not found` | Out of range, or the network is 5 GHz only (the Pico W supports 2.4 GHz only) |
| `[MQTT] Connection closed (status=...)` | Broker rejected or dropped the session: check credentials, and that no other device uses the same hostname/client ID |
| `[MQTT] Message to ... is N bytes; max is MQTT_OUTPUT_RINGBUF_SIZE` | Make the message smaller or raise `MQTT_OUTPUT_RINGBUF_SIZE` in `lwipopts.h` |
| `[MQTT] Dropped N incoming message(s)` | Call `net_task()` more often, or raise `PCC_MQTT_RX_QUEUE` |
| `[CREDS] flash write failed` | Core 1 is running without `flash_safe_execute_core_init()` |

---

## Tests

Host-side unit tests for the request parsing, form decoding, DNS replies and MQTT topic matching run on a PC, with no Pico needed:

```bash
cd tests/host
g++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -Istubs -I../../include -I../../src test_host.cpp -o test_host && ASAN_OPTIONS=detect_leaks=0 ./test_host
```

---

## Project Structure

```
pico_captive_connect/
├── include/
│   ├── pico_captive_connect.h   # Public API (the only header you need to include)
│   ├── pcc_config.h             # Compile-time settings (PCC_* macros)
│   ├── creds_store.h            # Settings storage in flash
│   ├── http_server.h            # Small HTTP server shared by both web pages
│   ├── http_portal.h            # Setup-mode (access point) page
│   ├── sta_portal.h             # Station-mode configuration page
│   ├── dns_hijack.h             # Captive-portal DNS
│   ├── dhcpserver.h             # DHCP server for setup mode
│   ├── pcc_util.h               # Form decoding, HTML escaping, topic matching
│   └── net_internal.h           # Internal hooks between the pages and the core
├── config/
│   └── lwipopts.h               # Default lwIP configuration (optional, see Configuration)
├── src/
│   ├── pico_captive_connect.cpp # Core: Wi-Fi state machine, MQTT, setup mode
│   ├── creds_store.cpp
│   ├── http_server.cpp
│   ├── http_portal.cpp
│   ├── sta_portal.cpp
│   ├── dns_hijack.cpp
│   ├── dhcpserver.c
│   ├── pcc_util.cpp
│   └── main.cpp                 # Example app (built only as the top-level project)
├── tests/host/                  # PC unit tests (see "Tests")
├── CMakeLists.txt
├── CHANGES.md
└── README.md
```
