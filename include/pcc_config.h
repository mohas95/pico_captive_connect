#pragma once
// Compile-time settings for pico_captive_connect.
// Override any of these from your CMakeLists.txt, e.g.
//   target_compile_definitions(my_app PRIVATE PCC_AP_SSID="MySetup")

#include "pico/cyw43_arch.h"

// ---- Setup access point ----------------------------------------------------
#ifndef PCC_AP_SSID
#define PCC_AP_SSID "PicoSetup"
#endif
#ifndef PCC_AP_PASSWORD
#define PCC_AP_PASSWORD "pico1234"   // WPA2 needs at least 8 characters
#endif

// While in setup mode with saved Wi-Fi credentials, reboot and retry the
// saved network after this long — but only if nobody is connected to the AP.
#ifndef PCC_AP_STA_RETRY_MS
#define PCC_AP_STA_RETRY_MS (3u * 60u * 1000u)
#endif

// ---- Station (joining your router) ------------------------------------------
// Auth used when a password is set (open networks use CYW43_AUTH_OPEN).
// For WPA3-only networks use CYW43_AUTH_WPA3_WPA2_AES_PSK.
#ifndef PCC_WIFI_AUTH
#define PCC_WIFI_AUTH CYW43_AUTH_WPA2_MIXED_PSK
#endif

// Wi-Fi chip power management. CYW43_NONE_PM gives the most reliable,
// lowest-latency link at the cost of higher current draw.
#ifndef PCC_WIFI_PM
#define PCC_WIFI_PM CYW43_DEFAULT_PM
#endif

#ifndef PCC_STA_CONNECT_TIMEOUT_MS
#define PCC_STA_CONNECT_TIMEOUT_MS 20000u   // per join attempt
#endif

// Join attempts after boot before falling back to the setup access point.
// (Only applies if the device has not connected at all since boot.)
#ifndef PCC_STA_BOOT_ATTEMPTS
#define PCC_STA_BOOT_ATTEMPTS 3
#endif

#ifndef PCC_STA_RETRY_MAX_MS
#define PCC_STA_RETRY_MAX_MS 60000u         // backoff cap between join attempts
#endif

// Link must be down this long before it's treated as lost (filters blips).
#ifndef PCC_LINK_LOSS_DEBOUNCE_MS
#define PCC_LINK_LOSS_DEBOUNCE_MS 3000u
#endif

// Last resort: reboot if Wi-Fi has been down this long. 0 disables.
#ifndef PCC_LINK_LOSS_REBOOT_MS
#define PCC_LINK_LOSS_REBOOT_MS (10u * 60u * 1000u)
#endif

// ---- MQTT -------------------------------------------------------------------
#ifndef PCC_MQTT_KEEPALIVE_S
#define PCC_MQTT_KEEPALIVE_S 30   // dead connections are detected after ~1.5x this
#endif
#ifndef PCC_MQTT_RETRY_MIN_MS
#define PCC_MQTT_RETRY_MIN_MS 2000u
#endif
#ifndef PCC_MQTT_RETRY_MAX_MS
#define PCC_MQTT_RETRY_MAX_MS 60000u
#endif
#ifndef PCC_MQTT_CONNECT_TIMEOUT_MS
#define PCC_MQTT_CONNECT_TIMEOUT_MS 15000u  // DNS + TCP + CONNACK
#endif
#ifndef PCC_MQTT_MAX_SUBS
#define PCC_MQTT_MAX_SUBS 8
#endif
#ifndef PCC_MQTT_SUB_TOPIC_MAX
#define PCC_MQTT_SUB_TOPIC_MAX 64
#endif
#ifndef PCC_MQTT_RX_QUEUE
#define PCC_MQTT_RX_QUEUE 4                 // incoming messages buffered between net_task() calls
#endif
#ifndef PCC_MQTT_RX_TOPIC_MAX
#define PCC_MQTT_RX_TOPIC_MAX 128
#endif
#ifndef PCC_MQTT_RX_PAYLOAD_MAX
#define PCC_MQTT_RX_PAYLOAD_MAX 512
#endif
