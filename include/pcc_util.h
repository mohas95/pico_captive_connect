#pragma once
// Pure helpers with no lwIP / hardware dependencies (unit-tested on a PC in tests/host).
#include <stddef.h>

// Find `key` in an application/x-www-form-urlencoded body and URL-decode its
// value into `out` (always NUL-terminated, truncated to fit). Returns true if
// the key was present (even with an empty value).
bool form_get(const char *body, size_t len, const char *key, char *out, size_t outlen);

// Escape &, <, >, ", ' for safe use inside HTML. Always NUL-terminates.
void html_escape(const char *in, char *out, size_t outlen);

// MQTT topic filter matching with '+' and '#' wildcards.
bool mqtt_topic_matches(const char *filter, const char *topic);
