#pragma once
// pico_captive_connect — Wi-Fi provisioning (captive portal) + MQTT for Pico W / Pico 2 W
//
// Threading rules (important):
//   * Call every function in this header from the same core, from normal
//     (non-interrupt) code — typically your main loop.
//   * net_task() must be called often (every 10–100 ms). It drives Wi-Fi
//     reconnection, MQTT reconnection, and delivers incoming MQTT messages.
//   * MQTT message callbacks run inside net_task(), in your main-loop context,
//     so they may safely call publish_mqtt(), printf(), etc.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PICO_CAPTIVE_CONNECT_VERSION_MAJOR 0
#define PICO_CAPTIVE_CONNECT_VERSION_MINOR 2
#define PICO_CAPTIVE_CONNECT_VERSION_PATCH 0
#define PICO_CAPTIVE_CONNECT_VERSION_STRING "0.2.0"

// Initialise networking. Non-blocking: starts joining the saved Wi-Fi network
// (or starts the setup access point if none is saved) and returns immediately.
void net_init();

// Background service. Call often from the main loop.
void net_task();

// Wi-Fi state
bool net_is_connected();      // true when joined to Wi-Fi and holding an IP address
bool net_in_setup_mode();     // true while the setup access point is running
const char* net_hostname();   // configured hostname, or "pico-XXXXXX" from the board ID

// MQTT state
bool mqtt_is_connected();     // true while the MQTT session is up

// The library connects (and reconnects) to the configured broker automatically
// from net_task(). These remain for compatibility; calling them is optional.
bool mqtt_connect();          // start a connection attempt now; true if already connected
void mqtt_try_connect();      // same, rate-limited

// Publish a message. Returns false if not connected or the send queue is full
// (try again later). Payload + topic must fit in MQTT_OUTPUT_RINGBUF_SIZE.
bool publish_mqtt(const char* topic, const char* payload, size_t len);

// Same, with QoS (0 or 1) and retain flag.
bool publish_mqtt_ex(const char* topic, const char* payload, size_t len,
                     uint8_t qos, bool retain);

typedef void (*mqtt_message_callback_t)(
    const char* topic,
    const char* payload,   // NUL-terminated for convenience; may be truncated
    size_t len
);

// Register a subscription. May be called at any time, including before the
// broker is connected: the library (re)subscribes automatically every time
// the MQTT session comes up. MQTT wildcards '+' and '#' are supported.
// Returns false only if the subscription table is full or arguments are bad.
bool subscribe_mqtt(const char* topic, mqtt_message_callback_t cb);
