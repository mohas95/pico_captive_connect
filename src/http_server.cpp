#include "http_server.h"

#include "pico/cyw43_arch.h"
#include "lwip/tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef HTTP_MAX_CONNS
#define HTTP_MAX_CONNS 4
#endif
#ifndef HTTP_REQ_MAX
#define HTTP_REQ_MAX 2048          // request line + headers + body
#endif
#ifndef HTTP_IDLE_TIMEOUT_S
#define HTTP_IDLE_TIMEOUT_S 10
#endif
#define HTTP_POLL_INTERVAL 2       // lwIP poll units of 500 ms -> once a second

struct Conn {
    bool used;
    bool done;
    uint8_t idle_s;
    struct tcp_pcb *pcb;
    size_t len;
    char buf[HTTP_REQ_MAX + 1];
};

static Conn conns[HTTP_MAX_CONNS];
static struct tcp_pcb *listen_pcb = nullptr;
static http_handler_t g_handler = nullptr;
static char scratch[2048];

char *http_scratch(size_t *size) {
    if (size) *size = sizeof(scratch);
    return scratch;
}

// ---------------------------------------------------------------------------
// connection lifetime
// ---------------------------------------------------------------------------

static void detach(struct tcp_pcb *pcb) {
    tcp_arg(pcb, nullptr);
    tcp_recv(pcb, nullptr);
    tcp_sent(pcb, nullptr);
    tcp_err(pcb, nullptr);
    tcp_poll(pcb, nullptr, 0);
}

static void conn_release(Conn *c) {
    c->used = false;
    c->done = false;
    c->pcb = nullptr;
    c->len = 0;
    c->idle_s = 0;
}

// Graceful close (queued response data is still sent). Returns ERR_ABRT if
// it had to fall back to tcp_abort(), which callers must propagate to lwIP.
static err_t conn_close(Conn *c) {
    struct tcp_pcb *pcb = c->pcb;
    conn_release(c);
    if (!pcb) return ERR_OK;
    detach(pcb);
    if (tcp_close(pcb) != ERR_OK) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    return ERR_OK;
}

static err_t conn_abort(Conn *c) {
    struct tcp_pcb *pcb = c->pcb;
    conn_release(c);
    if (pcb) {
        detach(pcb);
        tcp_abort(pcb);
    }
    return ERR_ABRT;
}

// ---------------------------------------------------------------------------
// responses
// ---------------------------------------------------------------------------

static const char *status_text(int s) {
    switch (s) {
        case 200: return "OK";
        case 302: return "Found";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        default:  return "Error";
    }
}

static err_t send_response(Conn *c, const HttpResponse &r) {
    char hdr[320];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %u\r\n"
                     "Cache-Control: no-store\r\n"
                     "Connection: close\r\n"
                     "%s%s%s"
                     "\r\n",
                     r.status, status_text(r.status),
                     r.content_type ? r.content_type : "text/plain",
                     (unsigned)r.body_len,
                     r.location ? "Location: " : "",
                     r.location ? r.location : "",
                     r.location ? "\r\n" : "");
    if (n < 0 || n >= (int)sizeof(hdr)) return ERR_VAL;
    if ((size_t)n + r.body_len > tcp_sndbuf(c->pcb)) return ERR_MEM;

    err_t e = tcp_write(c->pcb, hdr, (u16_t)n,
                        TCP_WRITE_FLAG_COPY | (r.body_len ? TCP_WRITE_FLAG_MORE : 0));
    if (e == ERR_OK && r.body_len)
        e = tcp_write(c->pcb, r.body, (u16_t)r.body_len, TCP_WRITE_FLAG_COPY);
    if (e == ERR_OK) tcp_output(c->pcb);
    return e;
}

static err_t respond_and_close(Conn *c, const HttpResponse &r) {
    c->done = true;
    if (send_response(c, r) != ERR_OK) return conn_abort(c);
    return conn_close(c);
}

static err_t respond_status(Conn *c, int status) {
    HttpResponse r;
    r.status = status;
    r.content_type = "text/plain";
    r.body = status_text(status);
    r.body_len = strlen(r.body);
    return respond_and_close(c, r);
}

// ---------------------------------------------------------------------------
// request parsing
// ---------------------------------------------------------------------------

// Returns ERR_OK while waiting for more data, or the result of closing.
static err_t try_handle(Conn *c) {
    char *hdr_end = strstr(c->buf, "\r\n\r\n");
    if (!hdr_end) return ERR_OK;                       // headers incomplete
    const size_t hdr_len = (size_t)(hdr_end + 4 - c->buf);

    char *first_eol = strstr(c->buf, "\r\n");          // never null here

    // Content-Length (case-insensitive header name)
    size_t content_length = 0;
    for (char *line = first_eol + 2; line < hdr_end;) {
        char *eol = strstr(line, "\r\n");
        if (!eol) break;
        if (strncasecmp(line, "content-length:", 15) == 0)
            content_length = strtoul(line + 15, nullptr, 10);
        line = eol + 2;
    }
    if (content_length > HTTP_REQ_MAX - hdr_len) return respond_status(c, 413);
    if (c->len - hdr_len < content_length) return ERR_OK; // body incomplete

    // Request line: METHOD SP PATH SP VERSION
    *first_eol = 0;
    char *method = c->buf;
    char *sp = strchr(method, ' ');
    if (!sp) return respond_status(c, 400);
    *sp = 0;
    char *path = sp + 1;
    char *sp2 = strchr(path, ' ');
    if (sp2) *sp2 = 0;
    char *q = strchr(path, '?');
    if (q) *q = 0;

    char *body = c->buf + hdr_len;
    body[content_length] = 0;                          // within buf (len <= HTTP_REQ_MAX)

    HttpRequest req{method, path, body, content_length};
    HttpResponse resp;
    if (g_handler) {
        g_handler(req, resp);
    } else {
        resp.status = 404;
    }
    return respond_and_close(c, resp);
}

// ---------------------------------------------------------------------------
// lwIP callbacks (run in lwIP context, lock already held)
// ---------------------------------------------------------------------------

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    Conn *c = (Conn *)arg;
    if (!c) {                                          // stray callback after release
        if (p) {
            tcp_recved(pcb, p->tot_len);
            pbuf_free(p);
        }
        return ERR_OK;
    }
    if (!p) return conn_close(c);                      // peer closed
    if (err != ERR_OK) {
        pbuf_free(p);
        return conn_abort(c);
    }

    tcp_recved(pcb, p->tot_len);
    c->idle_s = 0;

    if (c->done) {                                     // ignore anything after the response
        pbuf_free(p);
        return ERR_OK;
    }

    const size_t room = HTTP_REQ_MAX - c->len;
    const bool overflow = p->tot_len > room;
    const size_t n = overflow ? room : p->tot_len;
    pbuf_copy_partial(p, c->buf + c->len, (u16_t)n, 0);
    pbuf_free(p);
    c->len += n;
    c->buf[c->len] = 0;

    if (overflow) return respond_status(c, 413);
    return try_handle(c);
}

static void on_err(void *arg, err_t err) {
    (void)err;
    Conn *c = (Conn *)arg;                             // pcb is already freed by lwIP
    if (c) conn_release(c);
}

static err_t on_poll(void *arg, struct tcp_pcb *pcb) {
    Conn *c = (Conn *)arg;
    if (!c) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    if (++c->idle_s >= HTTP_IDLE_TIMEOUT_S) return conn_abort(c);
    return ERR_OK;
}

static err_t on_accept(void *arg, struct tcp_pcb *newpcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !newpcb) return ERR_VAL;

    Conn *c = nullptr;
    for (auto &slot : conns) {
        if (!slot.used) { c = &slot; break; }
    }
    if (!c) {                                          // all slots busy: refuse
        tcp_abort(newpcb);
        return ERR_ABRT;
    }

    conn_release(c);
    c->used = true;
    c->pcb = newpcb;

    tcp_arg(newpcb, c);
    tcp_recv(newpcb, on_recv);
    tcp_err(newpcb, on_err);
    tcp_poll(newpcb, on_poll, HTTP_POLL_INTERVAL);
    return ERR_OK;
}

// ---------------------------------------------------------------------------
// public
// ---------------------------------------------------------------------------

bool http_server_start(http_handler_t handler) {
    bool ok = false;
    cyw43_arch_lwip_begin();
    g_handler = handler;
    if (listen_pcb) {
        ok = true;
    } else {
        struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
        if (pcb) {
            if (tcp_bind(pcb, IP_ANY_TYPE, 80) == ERR_OK) {
                struct tcp_pcb *l = tcp_listen_with_backlog(pcb, HTTP_MAX_CONNS);
                if (l) {
                    tcp_accept(l, on_accept);
                    listen_pcb = l;
                    ok = true;
                } else {
                    tcp_close(pcb);
                }
            } else {
                tcp_close(pcb);
            }
        }
    }
    cyw43_arch_lwip_end();
    if (!ok) printf("[HTTP] failed to start server on port 80\n");
    return ok;
}

void http_server_stop() {
    cyw43_arch_lwip_begin();
    for (auto &c : conns) {
        if (c.used) conn_abort(&c);
    }
    if (listen_pcb) {
        tcp_accept(listen_pcb, nullptr);
        tcp_close(listen_pcb);
        listen_pcb = nullptr;
    }
    cyw43_arch_lwip_end();
}
