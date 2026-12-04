// Captive-portal DNS: answers every A query with the access point's address.
#include "dns_hijack.h"

#include "pico/cyw43_arch.h"
#include "lwip/udp.h"
#include "lwip/ip_addr.h"
#include <string.h>

static struct udp_pcb *dns_pcb = nullptr;
static ip4_addr_t ap_ip;

#define DNS_MAX_MSG 512

// Runs in lwIP context.
static void dns_recv(void *arg, struct udp_pcb *upcb, struct pbuf *p,
                     const ip_addr_t *addr, u16_t port) {
    (void)arg;
    if (!p) return;

    uint8_t q[DNS_MAX_MSG];
    const u16_t len = pbuf_copy_partial(p, q, sizeof(q), 0);   // handles chained pbufs
    pbuf_free(p);

    if (len < 12) return;
    if (q[2] & 0x80) return;                       // not a query
    if (((q[2] >> 3) & 0x0F) != 0) return;         // only standard queries
    if (((q[4] << 8) | q[5]) < 1) return;          // no question

    // Walk the first question's name (uncompressed labels only in a query).
    size_t i = 12;
    while (i < len && q[i] != 0) {
        if (q[i] & 0xC0) return;                   // malformed for a query
        i += (size_t)q[i] + 1;
    }
    if (i + 5 > len) return;                       // need 0-terminator + QTYPE + QCLASS
    i += 1;
    const uint16_t qtype = (uint16_t)((q[i] << 8) | q[i + 1]);
    const size_t qend = i + 4;

    static const size_t ANSWER_LEN = 16;
    if (qend + ANSWER_LEN > DNS_MAX_MSG) return;

    uint8_t out[DNS_MAX_MSG];
    memcpy(out, q, qend);                          // header + exactly one question
    out[2] = (uint8_t)(0x84 | (q[2] & 0x01));      // QR=1, AA=1, keep RD
    out[3] = 0x80;                                 // RA=1, RCODE=0
    out[4] = 0; out[5] = 1;                        // QDCOUNT = 1

    // A or ANY: answer with our IP. Anything else (e.g. AAAA): NOERROR with no
    // answers, so clients fall back to IPv4 instead of getting a bogus record.
    const bool answer = (qtype == 1 || qtype == 255);
    out[6] = 0; out[7] = answer ? 1 : 0;           // ANCOUNT
    out[8] = out[9] = out[10] = out[11] = 0;       // NSCOUNT, ARCOUNT (drop EDNS etc.)

    size_t olen = qend;
    if (answer) {
        const uint8_t ans[ANSWER_LEN] = {
            0xC0, 0x0C,                 // name: pointer to the question
            0x00, 0x01,                 // TYPE A
            0x00, 0x01,                 // CLASS IN
            0x00, 0x00, 0x00, 0x3C,     // TTL 60 s
            0x00, 0x04,                 // RDLENGTH
            (uint8_t)ip4_addr1(&ap_ip), (uint8_t)ip4_addr2(&ap_ip),
            (uint8_t)ip4_addr3(&ap_ip), (uint8_t)ip4_addr4(&ap_ip)};
        memcpy(out + olen, ans, sizeof(ans));
        olen += sizeof(ans);
    }

    struct pbuf *r = pbuf_alloc(PBUF_TRANSPORT, (u16_t)olen, PBUF_RAM);
    if (!r) return;
    pbuf_take(r, out, (u16_t)olen);
    udp_sendto(upcb, r, addr, port);
    pbuf_free(r);
}

bool dns_hijack_start(ip4_addr_t ip) {
    bool ok = false;
    cyw43_arch_lwip_begin();
    ap_ip = ip;
    if (dns_pcb) {
        ok = true;
    } else {
        dns_pcb = udp_new();
        if (dns_pcb && udp_bind(dns_pcb, IP_ANY_TYPE, 53) == ERR_OK) {
            udp_recv(dns_pcb, dns_recv, nullptr);
            ok = true;
        } else if (dns_pcb) {
            udp_remove(dns_pcb);
            dns_pcb = nullptr;
        }
    }
    cyw43_arch_lwip_end();
    return ok;
}

void dns_hijack_stop() {
    cyw43_arch_lwip_begin();
    if (dns_pcb) {
        udp_remove(dns_pcb);
        dns_pcb = nullptr;
    }
    cyw43_arch_lwip_end();
}
