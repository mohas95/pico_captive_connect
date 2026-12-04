// Setup-mode (access point) web portal.
#include "http_portal.h"
#include "http_server.h"
#include "net_internal.h"

#include <stdio.h>
#include <string.h>

static const char STYLE[] =
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<style>body{font-family:sans-serif;max-width:420px;margin:2em auto;padding:0 1em}"
    "input{width:100%;padding:.5em;margin:.2em 0 1em;box-sizing:border-box}"
    "button{padding:.6em 1.2em}</style>";

static void build_setup_page(HttpResponse &resp) {
    const DeviceCreds &cur = net_current_creds();
    char ssid[33 * 6], host[32 * 6];
    html_escape(cur.valid ? cur.ssid : "", ssid, sizeof(ssid));
    html_escape(cur.valid ? cur.hostname : "", host, sizeof(host));

    size_t cap;
    char *out = http_scratch(&cap);
    int n = snprintf(out, cap,
        "<!doctype html><html><head><title>Pico Wi-Fi Setup</title>%s</head><body>"
        "<h2>Pico Wi-Fi Setup</h2>"
        "<form method='POST' action='/save'>"
        "Wi-Fi network (SSID)<input name='s' maxlength='32' value='%s' required>"
        "Password (leave blank for an open network)"
        "<input name='p' type='password' maxlength='64'>"
        "Device hostname (optional)<input name='n' maxlength='31' value='%s'>"
        "<button type='submit'>Save &amp; Connect</button>"
        "</form></body></html>",
        STYLE, ssid, host);
    if (n < 0 || (size_t)n >= cap) n = 0;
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
    if (!strcmp(req.method, "POST") && !strcmp(req.path, "/save")) {
        DeviceCreds c = net_current_creds();   // keep MQTT settings
        char ssid[sizeof(c.ssid)] = {0};
        form_get(req.body, req.body_len, "s", ssid, sizeof(ssid));
        if (!ssid[0]) {
            build_message(resp, "Missing SSID", "Please go back and enter a network name.");
            return;
        }
        memcpy(c.ssid, ssid, sizeof(c.ssid));
        form_get(req.body, req.body_len, "p", c.wifi_pass, sizeof(c.wifi_pass));

        char host[sizeof(c.hostname)] = {0};
        if (form_get(req.body, req.body_len, "n", host, sizeof(host)) && host[0])
            memcpy(c.hostname, host, sizeof(c.hostname));

        printf("[PORTAL] Saving Wi-Fi settings: SSID='%s', password %s, hostname='%s'\n",
               c.ssid, c.wifi_pass[0] ? "set" : "empty", c.hostname);
        net_request_save_and_reboot(c);

        char ssid_html[sizeof(ssid) * 6];
        html_escape(c.ssid, ssid_html, sizeof(ssid_html));
        char msg[400];
        snprintf(msg, sizeof(msg),
                 "The device is rebooting and will join <b>%s</b>. "
                 "Reconnect this phone/computer to your normal Wi-Fi. "
                 "If it can't connect, the setup network will come back.",
                 ssid_html);
        build_message(resp, "Saved", msg);
        return;
    }

    if (!strcmp(req.method, "GET") && (!strcmp(req.path, "/") || !strcmp(req.path, "/index.html"))) {
        build_setup_page(resp);
        return;
    }

    // Anything else (including phones' captive-portal probes such as
    // /generate_204 or /hotspot-detect.html): redirect to the setup page so the
    // OS shows its "sign in to network" prompt.
    resp.status = 302;
    resp.location = "http://192.168.4.1/";
    resp.content_type = "text/plain";
    resp.body = "";
    resp.body_len = 0;
}

bool http_portal_start() {
    return http_server_start(handle);
}
