// Station-mode configuration page: MQTT settings, hostname, re-provision Wi-Fi.
#include "sta_portal.h"
#include "http_server.h"
#include "net_internal.h"
#include "pico_captive_connect.h"
#include "pcc_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char STYLE[] =
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<style>body{font-family:sans-serif;max-width:420px;margin:2em auto;padding:0 1em}"
    "input[type=text],input[type=password],input:not([type]){width:100%;padding:.5em;"
    "margin:.2em 0 1em;box-sizing:border-box}button{padding:.6em 1.2em}</style>";

static void build_config_page(HttpResponse &resp) {
    const DeviceCreds &c = net_current_creds();
    char host[64 * 6], user[32 * 6], name[32 * 6], ssid[33 * 6];
    html_escape(c.mqtt_host, host, sizeof(host));
    html_escape(c.mqtt_user, user, sizeof(user));
    html_escape(net_hostname(), name, sizeof(name));
    html_escape(c.ssid, ssid, sizeof(ssid));

    size_t cap;
    char *out = http_scratch(&cap);
    int n = snprintf(out, cap,
        "<!doctype html><html><head><title>Pico Device Configuration</title>%s</head><body>"
        "<h2>Pico Device Configuration</h2>"
        "<p>Wi-Fi: <b>%s</b><br>MQTT: <b>%s</b><br>Version: %s</p>"
        "<form method='POST' action='/save_mqtt'>"
        "MQTT host<input name='h' maxlength='63' value='%s'>"
        "Port<input name='o' maxlength='5' value='%u'>"
        "Username<input name='u' maxlength='31' value='%s'>"
        "Password (leave blank to keep the current one)"
        "<input name='w' type='password' maxlength='63'>"
        "<label><input type='checkbox' name='wc' value='1'> Clear saved password</label><br><br>"
        "Device hostname<input name='n' maxlength='31' value='%s'>"
        "<button type='submit'>Save &amp; Reboot</button>"
        "</form><br>"
        "<form method='POST' action='/reprovision' "
        "onsubmit=\"return confirm('Forget Wi-Fi and start the setup network?')\">"
        "<button type='submit'>Re-Provision Wi-Fi</button>"
        "</form></body></html>",
        STYLE, ssid, net_status_mqtt_connected() ? "connected" : "not connected",
        PICO_CAPTIVE_CONNECT_VERSION_STRING,
        host, (unsigned)(c.mqtt_port ? c.mqtt_port : 1883), user, name);
    if (n < 0 || (size_t)n >= cap) {
        printf("[STA HTTP] config page truncated\n");
        n = 0;
    }
    resp.body = out;
    resp.body_len = (size_t)n;
}

static void build_message(HttpResponse &resp, const char *title, const char *msg) {
    size_t cap;
    char *out = http_scratch(&cap);
    int n = snprintf(out, cap,
        "<!doctype html><html><head><title>%s</title>%s</head><body>"
        "<h2>%s</h2><p>%s</p></body></html>",
        title, STYLE, title, msg);
    if (n < 0 || (size_t)n >= cap) n = 0;
    resp.body = out;
    resp.body_len = (size_t)n;
}

static void handle(const HttpRequest &req, HttpResponse &resp) {
    const bool is_post = !strcmp(req.method, "POST");

    if (is_post && !strcmp(req.path, "/save_mqtt")) {
        DeviceCreds c = net_current_creds();
        char tmp[80];

        if (form_get(req.body, req.body_len, "h", tmp, sizeof(tmp))) {
            strncpy(c.mqtt_host, tmp, sizeof(c.mqtt_host) - 1);
            c.mqtt_host[sizeof(c.mqtt_host) - 1] = 0;
        }
        if (form_get(req.body, req.body_len, "o", tmp, sizeof(tmp))) {
            long port = strtol(tmp, nullptr, 10);
            c.mqtt_port = (port > 0 && port <= 65535) ? (uint16_t)port : 1883;
        }
        if (form_get(req.body, req.body_len, "u", tmp, sizeof(tmp))) {
            strncpy(c.mqtt_user, tmp, sizeof(c.mqtt_user) - 1);
            c.mqtt_user[sizeof(c.mqtt_user) - 1] = 0;
        }
        if (form_get(req.body, req.body_len, "wc", tmp, sizeof(tmp))) {
            c.mqtt_pass[0] = 0;
        } else if (form_get(req.body, req.body_len, "w", tmp, sizeof(tmp)) && tmp[0]) {
            strncpy(c.mqtt_pass, tmp, sizeof(c.mqtt_pass) - 1);
            c.mqtt_pass[sizeof(c.mqtt_pass) - 1] = 0;
        }
        if (form_get(req.body, req.body_len, "n", tmp, sizeof(tmp)) && tmp[0]) {
            strncpy(c.hostname, tmp, sizeof(c.hostname) - 1);
            c.hostname[sizeof(c.hostname) - 1] = 0;
        }

        printf("[STA HTTP] Saving MQTT settings: host='%s' port=%u user='%s' hostname='%s'\n",
               c.mqtt_host, (unsigned)c.mqtt_port, c.mqtt_user, c.hostname);
        net_request_save_and_reboot(c);
        build_message(resp, "Saved", "Settings saved. The device is rebooting&hellip;");
        return;
    }

    if (is_post && !strcmp(req.path, "/reprovision")) {
        DeviceCreds c = net_current_creds();   // keep MQTT settings and hostname
        memset(c.ssid, 0, sizeof(c.ssid));
        memset(c.wifi_pass, 0, sizeof(c.wifi_pass));
        printf("[STA HTTP] Re-provision requested\n");
        net_request_save_and_reboot(c);

        char msg[200];
        snprintf(msg, sizeof(msg),
                 "Rebooting into setup mode. Connect to the Wi-Fi network "
                 "<b>%s</b> and open http://192.168.4.1/", PCC_AP_SSID);
        build_message(resp, "Re-provisioning", msg);
        return;
    }

    if (!strcmp(req.method, "GET") && (!strcmp(req.path, "/") || !strcmp(req.path, "/index.html"))) {
        build_config_page(resp);
        return;
    }

    resp.status = 404;
    resp.content_type = "text/plain";
    resp.body = "Not Found";
    resp.body_len = 9;
}

bool sta_http_start(void) {
    return http_server_start(handle);
}
