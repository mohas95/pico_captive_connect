// Example application for pico_captive_connect (built only when this repo is
// the top-level CMake project).
#include "pico/stdlib.h"
#include "pico_captive_connect.h"
#include "pico/rand.h"
#include "hardware/watchdog.h"
#include <cstdio>
#include <cstring>

#define MQTT_SUB_TOPIC "nutrino/cmd"
#define MQTT_PUB_TOPIC "sensors/temp"

static float random_temp() {
    uint32_t r = get_rand_32();
    return 20.0f + (r % 1000) / 100.0f;
}

// Runs inside net_task(), in normal main-loop context.
static void on_mqtt_message(const char *topic, const char *payload, size_t len) {
    printf("[MQTT RX] topic=%s payload=%.*s\n", topic, (int)len, payload);

    if (len == 5 && strncmp(payload, "calph", 5) == 0) {
        printf("starting ph_cal\n");
    } else if (len == 5 && strncmp(payload, "calec", 5) == 0) {
        printf("starting ec_cal\n");
    }
}

int main() {
    stdio_init_all();
    sleep_ms(1000);

    printf(watchdog_caused_reboot() ? "[BOOT] Rebooted by watchdog\n" : "[BOOT] Normal boot\n");

    net_init();                                         // returns immediately
    subscribe_mqtt(MQTT_SUB_TOPIC, on_mqtt_message);    // re-subscribed automatically on every reconnect

    // The hardware watchdog maxes out at ~8 s on RP2040 (longer values are clamped).
    watchdog_enable(8000, true);

    absolute_time_t next_pub = get_absolute_time();

    while (true) {
        watchdog_update();
        net_task();

        if (mqtt_is_connected() && time_reached(next_pub)) {
            float temp = random_temp();
            char msg[64];
            int n = snprintf(msg, sizeof(msg), "{\"temp\":%.2f}", temp);

            if (publish_mqtt(MQTT_PUB_TOPIC, msg, (size_t)n)) {
                printf("[APP] Published temp: %.2f\n", temp);
                next_pub = make_timeout_time_ms(1000);
            } else {
                printf("[APP] Publish failed, backing off\n");
                next_pub = make_timeout_time_ms(5000);
            }
        }

        sleep_ms(10);
    }
}
