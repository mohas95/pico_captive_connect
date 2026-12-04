// Pure helpers (no lwIP / hardware dependencies, so they can be unit-tested on a PC).
#include "pcc_util.h"
#include <string.h>

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode_into(const char *r, const char *end, char *out, size_t outlen) {
    size_t w = 0;
    while (r < end) {
        char ch;
        if (*r == '+') {
            ch = ' ';
            r++;
        } else if (*r == '%' && r + 2 < end && hexval(r[1]) >= 0 && hexval(r[2]) >= 0) {
            // r[1] and r[2] are both inside the segment
            ch = (char)(hexval(r[1]) * 16 + hexval(r[2]));
            r += 3;
        } else {
            ch = *r++;
        }
        if (w + 1 < outlen) out[w++] = ch;
    }
    out[w] = 0;
}

bool form_get(const char *body, size_t len, const char *key, char *out, size_t outlen) {
    if (!out || outlen == 0) return false;
    out[0] = 0;
    if (!body || !key) return false;

    const size_t klen = strlen(key);
    const char *p = body;
    const char *end = body + len;

    while (p < end) {
        const char *amp = (const char *)memchr(p, '&', (size_t)(end - p));
        const char *seg_end = amp ? amp : end;
        const size_t seg_len = (size_t)(seg_end - p);

        if (seg_len >= klen && memcmp(p, key, klen) == 0) {
            if (seg_len == klen) return true;                 // "key" with no value
            if (p[klen] == '=') {
                url_decode_into(p + klen + 1, seg_end, out, outlen);
                return true;
            }
        }
        p = seg_end + 1;
    }
    return false;
}

void html_escape(const char *in, char *out, size_t outlen) {
    if (!out || outlen == 0) return;
    size_t w = 0;
    for (; in && *in; ++in) {
        const char *rep = nullptr;
        switch (*in) {
            case '&':  rep = "&amp;";  break;
            case '<':  rep = "&lt;";   break;
            case '>':  rep = "&gt;";   break;
            case '"':  rep = "&quot;"; break;
            case '\'': rep = "&#39;";  break;
            default: break;
        }
        if (rep) {
            size_t rl = strlen(rep);
            if (w + rl + 1 > outlen) break;
            memcpy(out + w, rep, rl);
            w += rl;
        } else {
            if (w + 2 > outlen) break;
            out[w++] = *in;
        }
    }
    out[w] = 0;
}

bool mqtt_topic_matches(const char *f, const char *t) {
    if (t[0] == '$' && (f[0] == '+' || f[0] == '#')) return false;
    while (true) {
        if (*f == '#') return true;
        if (*f == '+') {
            while (*t && *t != '/') t++;
            f++;
        } else {
            while (*f && *f != '/') {
                if (*f != *t) return false;
                f++;
                t++;
            }
            if (*t && *t != '/') return false;
        }
        // Both at a level boundary ('/' or end).
        if (*f == 0 && *t == 0) return true;
        if (*f == '/' && *t == '/') { f++; t++; continue; }
        if (*f == '/' && *t == 0) return strcmp(f, "/#") == 0;   // "a/#" matches "a"
        return false;
    }
}
