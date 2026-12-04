#pragma once
// Persistent device settings stored in the last 64 KB of flash.
// Internal to pico_captive_connect.
#include <stdbool.h>
#include <stdint.h>

// NOTE: the layout of this struct is stored in flash. Do not reorder or resize
// fields, or settings saved by earlier versions will no longer load.
struct DeviceCreds {
    bool valid;
    bool dirty;              // unused since v0.2.0; kept for flash layout compatibility

    // wifi creds
    char ssid[33];           // 32 + NUL
    char wifi_pass[65];      // 64 + NUL

    // mqtt creds
    char mqtt_host[64];
    uint16_t mqtt_port;
    char mqtt_user[32];
    char mqtt_pass[64];
    char mqtt_topic[64];     // reserved

    // device identity
    char hostname[32];
};

// Load settings from flash. Returns true if a valid record was found.
// Read-only: never writes flash.
bool creds_load(DeviceCreds &out);

// Save settings to flash (sets valid = true). Must be called from normal
// main-loop context, never from an lwIP/IRQ callback.
bool creds_save(const DeviceCreds &in);

// Erase the settings sector.
bool creds_clear();
