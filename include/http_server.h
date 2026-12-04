#pragma once
// Minimal HTTP/1.0-style server on lwIP's raw TCP API (internal).
//
// Handles requests split across several TCP segments (headers and form body
// often arrive separately), applies Content-Length, frees connections on
// error, and aborts idle connections so the small lwIP connection pool can't
// be exhausted by phones probing for captive portals.
//
// The handler runs in lwIP context: it must not block, sleep or write flash.

#include <stddef.h>
#include "pcc_util.h"

struct HttpRequest {
    const char *method;   // "GET", "POST", ...
    const char *path;     // "/save" (query string stripped)
    const char *body;     // NUL-terminated
    size_t body_len;
};

struct HttpResponse {
    int status = 200;
    const char *content_type = "text/html; charset=utf-8";
    const char *body = "";
    size_t body_len = 0;
    const char *location = nullptr;   // set for 302 redirects
};

typedef void (*http_handler_t)(const HttpRequest &req, HttpResponse &resp);

// Start listening on port 80 on all interfaces. Safe to call from main-loop
// context (takes the lwIP lock). Returns false on failure.
bool http_server_start(http_handler_t handler);

// Stop listening and abort any open connections.
void http_server_stop();

// Shared scratch buffer for building response bodies inside a handler.
// Valid until the handler returns (lwIP is single-threaded).
char *http_scratch(size_t *size);
