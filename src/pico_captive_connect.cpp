// pico_captive_connect — core: Wi-Fi state machine, setup mode, MQTT.
//
// Locking model (pico_cyw43_arch_lwip_threadsafe_background):
//   lwIP runs in the background from the Wi-Fi interrupt. Every lwIP call made
//   from main-loop code is wrapped in cyw43_arch_lwip_begin()/end(). lwIP
//   callbacks (MQTT, DNS, HTTP) already run with that lock held, so they never
//   take it again, never block, and never touch flash; they set flags or queue
//   data which net_task() then handles from the main loop.

#include "pico_captive_connect.h"
#include "pcc_config.h"
#include "creds_store.h"
#include "net_internal.h"
#include "http_portal.h"
#include "sta_portal.h"
#include "http_server.h"
#include "dns_hijack.h"
#include "dhcpserver.h"
#include "pcc_util.h"

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "pico/unique_id.h"
#include "hardware/watchdog.h"
#include "lwip/netif.h"
#include "lwip/ip4_addr.h"
#include "lwip/dns.h"
#include "lwip/apps/mqtt.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

// ===========================================================================
// State
// ===========================================================================

enum class NetState : uint8_t {
    OFF,              // net_init() not called / failed
    STA_CONNECTING,   // join in progress
    STA_CONNECTED,    // joined + IP
    STA_WAIT_RETRY,   // waiting before the next join attempt
    AP,               // setup access point running
};

enum class MqttState : uint8_t { IDLE, RESOLVING, CONNECTING, CONNECTED };

static bool initialised = false;
static DeviceCreds creds;
static char hostname_buf[32];
static dhcp_server_t dhcp;
static bool dhcp_running = false;

// Wi-Fi
static NetState net_state = NetState::OFF;
static bool ever_connected = false;          // joined at least once since boot
static int sta_attempts = 0;                 // consecutive failed join attempts
static absolute_time_t sta_deadline;         // end of current join attempt
static absolute_time_t sta_rejoin_at;        // NONET re-issue throttle
static absolute_time_t sta_retry_at;         // next attempt (STA_WAIT_RETRY)
static bool link_bad = false;                // link not UP while "connected"
static absolute_time_t link_bad_since;
static bool link_lost = false;               // lost after having been connected
static absolute_time_t link_lost_since;
static absolute_time_t ap_retry_at;
static bool sta_http_running = false;

// Deferred actions requested from lwIP context
static volatile bool pending_save = false;
static DeviceCreds pending_creds;
static bool reboot_scheduled = false;
static absolute_time_t reboot_at;

// MQTT — one client for the lifetime of the program, never freed
static mqtt_client_t *mqtt = nullptr;
static volatile MqttState mqtt_state = MqttState::IDLE;
static volatile bool mqtt_session_new = false;   // set by callback on CONNACK accepted
static volatile bool mqtt_dropped = false;       // set by callback on failure/disconnect
static volatile int mqtt_drop_status = 0;
static volatile int dns_result = 0;              // 0 pending, 1 ok, -1 failed
static ip_addr_t broker_ip;
static absolute_time_t mqtt_deadline;
static absolute_time_t mqtt_next_attempt;
static absolute_time_t mqtt_last_attempt;
static uint32_t mqtt_backoff_ms = PCC_MQTT_RETRY_MIN_MS;
static bool mqtt_warned_unconfigured = false;

struct Sub {
    bool used;
    bool active;                       // SUBSCRIBE sent in the current session
    volatile bool failed;              // broker/lwIP reported failure
    absolute_time_t retry_at;
    char topic[PCC_MQTT_SUB_TOPIC_MAX];
    mqtt_message_callback_t cb;
};
static Sub subs[PCC_MQTT_MAX_SUBS];

struct RxMsg {
    char topic[PCC_MQTT_RX_TOPIC_MAX];
    char payload[PCC_MQTT_RX_PAYLOAD_MAX + 1];
    size_t len;
};
// Ring buffer filled in lwIP context, drained in net_task() (under the lock).
static RxMsg rxq[PCC_MQTT_RX_QUEUE + 1];
static uint8_t rx_head = 0, rx_tail = 0;
static uint32_t rx_dropped = 0;
static char in_topic[PCC_MQTT_RX_TOPIC_MAX];
static char in_payload[PCC_MQTT_RX_PAYLOAD_MAX + 1];
static size_t in_len = 0;

// ===========================================================================
// Helpers
// ===========================================================================

static uint32_t ms_since(absolute_time_t t) {
    int64_t us = absolute_time_diff_us(t, get_absolute_time());
    return us > 0 ? (uint32_t)(us / 1000) : 0;
}

static bool creds_have_wifi(const DeviceCreds &c) { return c.valid && c.ssid[0] != '\0'; }
static bool mqtt_configured() { return creds.valid && creds.mqtt_host[0] != '\0'; }

static const char *link_status_name(int st) {
    switch (st) {
        case CYW43_LINK_DOWN:    return "down";
        case CYW43_LINK_JOIN:    return "joining";
        case CYW43_LINK_NOIP:    return "no IP yet";
        case CYW43_LINK_UP:      return "up";
        case CYW43_LINK_FAIL:    return "failed";
        case CYW43_LINK_NONET:   return "network not found";
        case CYW43_LINK_BADAUTH: return "wrong password";
        default:                 return "unknown";
    }
}

static void init_identity() {
    if (creds.valid && creds.hostname[0]) {
        snprintf(hostname_buf, sizeof(hostname_buf), "%s", creds.hostname);
        return;
    }
    char id[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    pico_get_unique_board_id_string(id, sizeof(id));
    size_t n = strlen(id);
    snprintf(hostname_buf, sizeof(hostname_buf), "pico-%s", id + (n > 6 ? n - 6 : 0));
    for (char *p = hostname_buf; *p; ++p) *p = (char)tolower((unsigned char)*p);
}

static void mqtt_mark_subs_inactive() {
    for (auto &s : subs) {
        s.active = false;
        s.failed = false;
    }
}

// Close the MQTT session from main-loop context (no callback fires).
static void mqtt_force_disconnect(const char *why) {
    if (mqtt) {
        cyw43_arch_lwip_begin();
        mqtt_disconnect(mqtt);
        cyw43_arch_lwip_end();
    }
    if (mqtt_state != MqttState::IDLE && why) printf("[MQTT] Disconnected: %s\n", why);
    mqtt_state = MqttState::IDLE;
    mqtt_session_new = false;
    mqtt_mark_subs_inactive();
}

static void schedule_reboot(uint32_t delay_ms) {
    if (reboot_scheduled) return;
    reboot_scheduled = true;
    reboot_at = make_timeout_time_ms(delay_ms);
}

static void do_reboot() {
    printf("[NET] Rebooting...\n");
    mqtt_force_disconnect(nullptr);
    http_server_stop();
    dns_hijack_stop();
    if (dhcp_running) {
        cyw43_arch_lwip_begin();
        dhcp_server_deinit(&dhcp);
        cyw43_arch_lwip_end();
        dhcp_running = false;
    }
    sleep_ms(100);
    cyw43_arch_deinit();
    watchdog_reboot(0, 0, 0);
    while (true) tight_loop_contents();
}

// ===========================================================================
// Setup mode (access point)
// ===========================================================================

static void start_ap_mode() {
    printf("[NET] Starting setup network '%s' (password '%s')\n", PCC_AP_SSID, PCC_AP_PASSWORD);

    if (net_state != NetState::OFF && net_state != NetState::AP) {
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
        cyw43_arch_disable_sta_mode();
    }
    cyw43_arch_enable_ap_mode(PCC_AP_SSID, PCC_AP_PASSWORD, CYW43_AUTH_WPA2_AES_PSK);

    ip4_addr_t gw, mask;
    IP4_ADDR(&gw, 192, 168, 4, 1);
    IP4_ADDR(&mask, 255, 255, 255, 0);

    cyw43_arch_lwip_begin();
    dhcp_server_init(&dhcp, &gw, &mask);
    cyw43_arch_lwip_end();
    dhcp_running = true;

    dns_hijack_start(gw);
    http_portal_start();

    net_state = NetState::AP;
    ap_retry_at = make_timeout_time_ms(PCC_AP_STA_RETRY_MS);
    printf("[NET] Join '%s' and open http://192.168.4.1/\n", PCC_AP_SSID);
}

static void service_ap() {
    if (!creds_have_wifi(creds) || !time_reached(ap_retry_at)) return;

    int clients = 0;
    cyw43_wifi_ap_get_stas(&cyw43_state, &clients, nullptr);
    if (clients > 0) {
        // Someone is using the setup page — don't pull the network out from under them.
        ap_retry_at = make_timeout_time_ms(60000);
        return;
    }
    printf("[NET] Saved Wi-Fi found and setup network idle; rebooting to retry '%s'\n", creds.ssid);
    schedule_reboot(100);
}

// ===========================================================================
// Station mode (joining the router)
// ===========================================================================

static void sta_begin_attempt() {
    const char *pass = creds.wifi_pass[0] ? creds.wifi_pass : nullptr;
    const uint32_t auth = pass ? PCC_WIFI_AUTH : CYW43_AUTH_OPEN;

    // Reset any half-finished join before starting a new one.
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);

    sta_attempts++;
    printf("[NET] Joining '%s' (attempt %d)...\n", creds.ssid, sta_attempts);
    int rc = cyw43_arch_wifi_connect_async(creds.ssid, pass, auth);

    sta_deadline = rc ? get_absolute_time() : make_timeout_time_ms(PCC_STA_CONNECT_TIMEOUT_MS);
    sta_rejoin_at = make_timeout_time_ms(1000);
    net_state = NetState::STA_CONNECTING;
    if (rc) printf("[NET] Join request failed (rc=%d)\n", rc);
}

static void on_sta_up() {
    net_state = NetState::STA_CONNECTED;
    ever_connected = true;
    sta_attempts = 0;
    link_bad = false;
    link_lost = false;

    char ip[16];
    cyw43_arch_lwip_begin();
    ip4addr_ntoa_r(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]), ip, sizeof(ip));
    cyw43_arch_lwip_end();
    printf("[NET] Wi-Fi connected: IP %s, hostname %s\n", ip, hostname_buf);

    if (!sta_http_running) {
        sta_http_running = sta_http_start();
        if (sta_http_running) printf("[NET] Configuration page at http://%s/\n", ip);
    }

    // Connect to MQTT right away.
    mqtt_backoff_ms = PCC_MQTT_RETRY_MIN_MS;
    mqtt_next_attempt = get_absolute_time();
}

static void on_sta_attempt_failed(int status) {
    printf("[NET] Join failed: %s\n",
           time_reached(sta_deadline) && status >= 0 ? "timed out" : link_status_name(status));

    if (!ever_connected && sta_attempts >= PCC_STA_BOOT_ATTEMPTS) {
        printf("[NET] Could not join '%s' after %d attempts; entering setup mode\n",
               creds.ssid, sta_attempts);
        start_ap_mode();
        return;
    }

    int shift = sta_attempts - 1;
    if (shift > 5) shift = 5;
    uint32_t backoff = 2000u << shift;                 // 2, 4, 8, 16, 32, 64 s
    if (backoff > PCC_STA_RETRY_MAX_MS) backoff = PCC_STA_RETRY_MAX_MS;
    sta_retry_at = make_timeout_time_ms(backoff);
    net_state = NetState::STA_WAIT_RETRY;
    printf("[NET] Retrying in %lu s\n", (unsigned long)(backoff / 1000));
}

static void on_link_lost(int status) {
    printf("[NET] Wi-Fi connection lost (%s); reconnecting\n", link_status_name(status));
    mqtt_force_disconnect("Wi-Fi lost");
    link_lost = true;
    link_lost_since = get_absolute_time();
    sta_attempts = 0;
    // Give the Wi-Fi chip a moment to rejoin on its own before forcing it.
    sta_retry_at = make_timeout_time_ms(2000);
    net_state = NetState::STA_WAIT_RETRY;
}

static void service_sta() {
    const int st = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);

    switch (net_state) {
        case NetState::STA_CONNECTING:
            if (st == CYW43_LINK_UP) {
                on_sta_up();
            } else if (st == CYW43_LINK_BADAUTH || st == CYW43_LINK_FAIL || time_reached(sta_deadline)) {
                on_sta_attempt_failed(st);
            } else if (st == CYW43_LINK_NONET && time_reached(sta_rejoin_at)) {
                // Network not seen yet (e.g. router still booting): ask again, like the SDK does.
                const char *pass = creds.wifi_pass[0] ? creds.wifi_pass : nullptr;
                cyw43_arch_wifi_connect_async(creds.ssid, pass, pass ? PCC_WIFI_AUTH : CYW43_AUTH_OPEN);
                sta_rejoin_at = make_timeout_time_ms(1000);
            }
            break;

        case NetState::STA_CONNECTED:
            if (st == CYW43_LINK_UP) {
                link_bad = false;
            } else if (!link_bad) {
                link_bad = true;
                link_bad_since = get_absolute_time();
            } else if (ms_since(link_bad_since) >= PCC_LINK_LOSS_DEBOUNCE_MS) {
                on_link_lost(st);
            }
            break;

        case NetState::STA_WAIT_RETRY:
            if (st == CYW43_LINK_UP) {
                on_sta_up();                           // rejoined by itself
            } else if (time_reached(sta_retry_at)) {
                sta_begin_attempt();
            }
            break;

        default:
            break;
    }

    if (link_lost && PCC_LINK_LOSS_REBOOT_MS > 0 &&
        net_state != NetState::STA_CONNECTED &&
        ms_since(link_lost_since) >= PCC_LINK_LOSS_REBOOT_MS) {
        printf("[NET] Wi-Fi down for %lu s; rebooting as a last resort\n",
               (unsigned long)(PCC_LINK_LOSS_REBOOT_MS / 1000));
        link_lost = false;
        schedule_reboot(100);
    }
}

// ===========================================================================
// MQTT — lwIP callbacks (lwIP context: no printf-heavy work, no blocking)
// ===========================================================================

static void mqtt_conn_cb(mqtt_client_t *client, void *arg, mqtt_connection_status_t status) {
    (void)client; (void)arg;
    if (status == MQTT_CONNECT_ACCEPTED) {
        mqtt_state = MqttState::CONNECTED;
        mqtt_session_new = true;
    } else {
        mqtt_state = MqttState::IDLE;
        mqtt_drop_status = (int)status;
        mqtt_dropped = true;
    }
}

static void mqtt_dns_cb(const char *name, const ip_addr_t *ip, void *arg) {
    (void)name; (void)arg;
    if (ip) {
        broker_ip = *ip;
        dns_result = 1;
    } else {
        dns_result = -1;
    }
}

static void mqtt_sub_cb(void *arg, err_t result) {
    Sub *s = (Sub *)arg;
    if (s && result != ERR_OK) s->failed = true;
}

static void mqtt_in_pub_cb(void *arg, const char *topic, u32_t tot_len) {
    (void)arg; (void)tot_len;
    snprintf(in_topic, sizeof(in_topic), "%s", topic ? topic : "");
    in_len = 0;
}

static void mqtt_in_data_cb(void *arg, const u8_t *data, u16_t len, u8_t flags) {
    (void)arg;
    size_t room = PCC_MQTT_RX_PAYLOAD_MAX - in_len;
    size_t n = len < room ? len : room;                // excess is truncated
    if (n) {
        memcpy(in_payload + in_len, data, n);
        in_len += n;
    }
    if (flags & MQTT_DATA_FLAG_LAST) {
        uint8_t next = (uint8_t)((rx_head + 1) % (PCC_MQTT_RX_QUEUE + 1));
        if (next == rx_tail) {
            rx_dropped++;                              // queue full: net_task() not called often enough
        } else {
            RxMsg &m = rxq[rx_head];
            memcpy(m.topic, in_topic, sizeof(m.topic));
            memcpy(m.payload, in_payload, in_len);
            m.payload[in_len] = 0;
            m.len = in_len;
            rx_head = next;
        }
        in_len = 0;
    }
}

// ===========================================================================
// MQTT — main-loop side
// ===========================================================================

static void mqtt_fail(const char *why) {
    mqtt_state = MqttState::IDLE;
    mqtt_next_attempt = make_timeout_time_ms(mqtt_backoff_ms);
    printf("[MQTT] %s; retrying in %lu s\n", why, (unsigned long)(mqtt_backoff_ms / 1000));
    mqtt_backoff_ms *= 2;
    if (mqtt_backoff_ms > PCC_MQTT_RETRY_MAX_MS) mqtt_backoff_ms = PCC_MQTT_RETRY_MAX_MS;
}

static void mqtt_open() {
    mqtt_connect_client_info_t ci{};
    ci.client_id = hostname_buf;
    ci.client_user = creds.mqtt_user[0] ? creds.mqtt_user : nullptr;
    ci.client_pass = creds.mqtt_pass[0] ? creds.mqtt_pass : nullptr;
    ci.keep_alive = PCC_MQTT_KEEPALIVE_S;
    const u16_t port = creds.mqtt_port ? creds.mqtt_port : 1883;

    cyw43_arch_lwip_begin();
    mqtt_set_inpub_callback(mqtt, mqtt_in_pub_cb, mqtt_in_data_cb, nullptr);
    mqtt_state = MqttState::CONNECTING;                // before the callback can fire
    err_t err = mqtt_client_connect(mqtt, &broker_ip, port, mqtt_conn_cb, nullptr, &ci);
    if (err != ERR_OK) mqtt_state = MqttState::IDLE;
    cyw43_arch_lwip_end();

    if (err != ERR_OK) {
        char why[48];
        snprintf(why, sizeof(why), "Connect request failed (err=%d)", err);
        mqtt_fail(why);
        return;
    }
    mqtt_deadline = make_timeout_time_ms(PCC_MQTT_CONNECT_TIMEOUT_MS);
    printf("[MQTT] Connecting to %s:%u as '%s'...\n", creds.mqtt_host, (unsigned)port, hostname_buf);
}

static void mqtt_start_attempt() {
    mqtt_last_attempt = get_absolute_time();

    if (!mqtt) {
        cyw43_arch_lwip_begin();
        mqtt = mqtt_client_new();
        cyw43_arch_lwip_end();
        if (!mqtt) {
            mqtt_fail("Out of memory allocating client");
            return;
        }
    }

    dns_result = 0;
    ip_addr_t ip;
    cyw43_arch_lwip_begin();
    err_t err = dns_gethostbyname(creds.mqtt_host, &ip, mqtt_dns_cb, nullptr);
    if (err == ERR_INPROGRESS) mqtt_state = MqttState::RESOLVING;
    cyw43_arch_lwip_end();

    if (err == ERR_OK) {
        broker_ip = ip;
        mqtt_open();
    } else if (err == ERR_INPROGRESS) {
        mqtt_deadline = make_timeout_time_ms(PCC_MQTT_CONNECT_TIMEOUT_MS);
    } else {
        mqtt_fail("DNS lookup failed");
    }
}

static void send_subscribe(Sub &s) {
    cyw43_arch_lwip_begin();
    err_t err = mqtt_subscribe(mqtt, s.topic, 0, mqtt_sub_cb, &s);
    cyw43_arch_lwip_end();
    if (err == ERR_OK) {
        s.active = true;
        s.failed = false;
        printf("[MQTT] Subscribed to %s\n", s.topic);
    } else {
        s.retry_at = make_timeout_time_ms(1000);
    }
}

static void service_subscriptions() {
    for (auto &s : subs) {
        if (!s.used) continue;
        if (s.failed) {
            printf("[MQTT] Broker rejected subscription to %s; retrying in 30 s\n", s.topic);
            s.failed = false;
            s.active = false;
            s.retry_at = make_timeout_time_ms(30000);
        }
        if (!s.active && time_reached(s.retry_at)) send_subscribe(s);
    }
}

static void service_mqtt() {
    if (mqtt_dropped) {
        mqtt_dropped = false;
        mqtt_mark_subs_inactive();
        char why[48];
        snprintf(why, sizeof(why), "Connection closed (status=%d)", mqtt_drop_status);
        mqtt_fail(why);
    }

    if (net_state != NetState::STA_CONNECTED) return;
    if (!mqtt_configured()) {
        if (!mqtt_warned_unconfigured) {
            printf("[MQTT] No broker configured; set one on the configuration page\n");
            mqtt_warned_unconfigured = true;
        }
        return;
    }

    switch (mqtt_state) {
        case MqttState::IDLE:
            if (time_reached(mqtt_next_attempt)) mqtt_start_attempt();
            break;

        case MqttState::RESOLVING:
            if (dns_result == 1) {
                mqtt_open();
            } else if (dns_result == -1) {
                mqtt_fail("Could not resolve broker hostname");
            } else if (time_reached(mqtt_deadline)) {
                mqtt_fail("DNS lookup timed out");
            }
            break;

        case MqttState::CONNECTING:
            if (time_reached(mqtt_deadline)) {
                cyw43_arch_lwip_begin();
                mqtt_disconnect(mqtt);
                cyw43_arch_lwip_end();
                mqtt_fail("Connection timed out");
            }
            break;

        case MqttState::CONNECTED:
            if (mqtt_session_new) {
                mqtt_session_new = false;
                mqtt_backoff_ms = PCC_MQTT_RETRY_MIN_MS;
                mqtt_mark_subs_inactive();
                printf("[MQTT] Connected\n");
            }
            service_subscriptions();
            break;
    }
}

static void deliver_messages() {
    static RxMsg m;                                    // static: keep it off the stack
    for (int i = 0; i < PCC_MQTT_RX_QUEUE; ++i) {
        bool have = false;
        uint32_t dropped = 0;
        cyw43_arch_lwip_begin();
        if (rx_tail != rx_head) {
            m = rxq[rx_tail];
            rx_tail = (uint8_t)((rx_tail + 1) % (PCC_MQTT_RX_QUEUE + 1));
            have = true;
        }
        dropped = rx_dropped;
        rx_dropped = 0;
        cyw43_arch_lwip_end();

        if (dropped) printf("[MQTT] Dropped %lu incoming message(s): call net_task() more often\n",
                            (unsigned long)dropped);
        if (!have) break;

        for (auto &s : subs) {
            if (s.used && s.cb && mqtt_topic_matches(s.topic, m.topic)) s.cb(m.topic, m.payload, m.len);
        }
    }
}

// ===========================================================================
// Internal hooks for the web portals (called in lwIP context)
// ===========================================================================

void net_request_save_and_reboot(const DeviceCreds &c) {
    pending_creds = c;
    pending_save = true;
}

const DeviceCreds &net_current_creds() { return creds; }

bool net_status_mqtt_connected() { return mqtt_state == MqttState::CONNECTED; }

static void service_pending() {
    if (pending_save) {
        DeviceCreds c;
        cyw43_arch_lwip_begin();
        c = pending_creds;
        pending_save = false;
        cyw43_arch_lwip_end();

        if (creds_save(c)) {
            printf("[NET] Settings saved\n");
        } else {
            printf("[NET] Saving settings FAILED\n");
        }
        schedule_reboot(1500);                         // let the browser get its response
    }
    if (reboot_scheduled && time_reached(reboot_at)) do_reboot();
}

// ===========================================================================
// Public API
// ===========================================================================

void net_init() {
    if (initialised) return;
    printf("\n[pico_captive_connect] v%s\n", PICO_CAPTIVE_CONNECT_VERSION_STRING);

    if (cyw43_arch_init()) {
        printf("[NET] Wi-Fi chip init failed\n");
        return;
    }
    initialised = true;

    if (!creds_load(creds)) memset(&creds, 0, sizeof(creds));
    init_identity();

    if (creds_have_wifi(creds)) {
        cyw43_arch_enable_sta_mode();
        cyw43_wifi_pm(&cyw43_state, PCC_WIFI_PM);
        cyw43_arch_lwip_begin();
        netif_set_hostname(&cyw43_state.netif[CYW43_ITF_STA], hostname_buf);
        cyw43_arch_lwip_end();
        net_state = NetState::STA_WAIT_RETRY;
        sta_begin_attempt();
    } else {
        start_ap_mode();
    }
}

void net_task() {
    if (!initialised) return;

    service_pending();

    if (net_state == NetState::AP) {
        service_ap();
    } else {
        service_sta();
    }

    service_mqtt();
    deliver_messages();
}

bool net_is_connected() { return net_state == NetState::STA_CONNECTED; }

bool net_in_setup_mode() { return net_state == NetState::AP; }

const char *net_hostname() {
    if (!hostname_buf[0]) init_identity();
    return hostname_buf;
}

bool mqtt_is_connected() {
    return net_state == NetState::STA_CONNECTED && mqtt_state == MqttState::CONNECTED;
}

bool mqtt_connect() {
    if (mqtt_is_connected()) return true;
    // Bring the next attempt forward, but never faster than the minimum retry interval.
    if (mqtt_state == MqttState::IDLE && net_is_connected() && mqtt_configured() &&
        ms_since(mqtt_last_attempt) >= PCC_MQTT_RETRY_MIN_MS) {
        mqtt_next_attempt = get_absolute_time();
    }
    return false;
}

void mqtt_try_connect() {
    // Reconnection is automatic in net_task(); nothing to do.
}

bool publish_mqtt_ex(const char *topic, const char *payload, size_t len, uint8_t qos, bool retain) {
    if (!topic || !topic[0] || (!payload && len) || qos > 1 || len > 0xFFFF) return false;
    if (!mqtt_is_connected()) return false;

    // Fixed header (<=5) + topic length (2) + topic + packet id (2) + payload
    const size_t need = 5 + 2 + strlen(topic) + (qos ? 2 : 0) + len;
    if (need > MQTT_OUTPUT_RINGBUF_SIZE) {
        printf("[MQTT] Message to %s is %u bytes; max is MQTT_OUTPUT_RINGBUF_SIZE (%u)\n",
               topic, (unsigned)need, (unsigned)MQTT_OUTPUT_RINGBUF_SIZE);
        return false;
    }

    cyw43_arch_lwip_begin();
    err_t err = mqtt_publish(mqtt, topic, payload, (u16_t)len, qos, retain ? 1 : 0, nullptr, nullptr);
    cyw43_arch_lwip_end();

    if (err == ERR_OK) return true;
    if (err == ERR_MEM) return false;                  // send queue full: try again later

    char why[40];
    snprintf(why, sizeof(why), "publish error %d", err);
    mqtt_force_disconnect(why);
    mqtt_fail("Reconnecting after publish error");
    return false;
}

bool publish_mqtt(const char *topic, const char *payload, size_t len) {
    return publish_mqtt_ex(topic, payload, len, 0, false);
}

bool subscribe_mqtt(const char *topic, mqtt_message_callback_t cb) {
    if (!topic || !topic[0] || !cb || strlen(topic) >= PCC_MQTT_SUB_TOPIC_MAX) {
        printf("[MQTT] subscribe_mqtt: invalid topic or callback\n");
        return false;
    }

    Sub *slot = nullptr;
    for (auto &s : subs) {
        if (s.used && !strcmp(s.topic, topic)) { slot = &s; break; }
    }
    if (!slot) {
        for (auto &s : subs) {
            if (!s.used) { slot = &s; break; }
        }
        if (!slot) {
            printf("[MQTT] subscribe_mqtt: table full (PCC_MQTT_MAX_SUBS=%d)\n", PCC_MQTT_MAX_SUBS);
            return false;
        }
        memset(slot, 0, sizeof(*slot));
        snprintf(slot->topic, sizeof(slot->topic), "%s", topic);
        slot->used = true;
        slot->retry_at = get_absolute_time();
    }
    slot->cb = cb;

    if (mqtt_is_connected() && !slot->active) send_subscribe(*slot);
    return true;
}
