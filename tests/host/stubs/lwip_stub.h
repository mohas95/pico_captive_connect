#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>
typedef int8_t err_t; typedef uint8_t u8_t; typedef uint16_t u16_t; typedef uint32_t u32_t;
enum { ERR_OK=0, ERR_MEM=-1, ERR_VAL=-6, ERR_ABRT=-13 };
struct pbuf { std::string data; u16_t tot_len; u16_t len; void* payload; };
inline u16_t pbuf_copy_partial(const pbuf* p, void* d, u16_t n, u16_t off){ size_t c = p->data.size()-off; if (c>n) c=n; memcpy(d, p->data.data()+off, c); return (u16_t)c; }
inline int g_pbuf_frees=0;
inline void pbuf_free(pbuf* p){ g_pbuf_frees++; delete p; }
inline pbuf* mkpbuf(const std::string& s){ auto*p=new pbuf; p->data=s; p->tot_len=p->len=(u16_t)s.size(); return p; }
typedef struct { uint32_t addr; } ip4_addr_t; typedef ip4_addr_t ip_addr_t;
#define IP4_ADDR(a,b,c,d,e) (a)->addr = (uint32_t)(b) | ((uint32_t)(c)<<8) | ((uint32_t)(d)<<16) | ((uint32_t)(e)<<24)
#define ip4_addr1(a) (((a)->addr)&0xff)
#define ip4_addr2(a) (((a)->addr>>8)&0xff)
#define ip4_addr3(a) (((a)->addr>>16)&0xff)
#define ip4_addr4(a) (((a)->addr>>24)&0xff)
inline void cyw43_arch_lwip_begin(){} inline void cyw43_arch_lwip_end(){}
// tcp
struct tcp_pcb { void* arg; std::string out; bool closed=false, aborted=false; uint32_t recved=0; err_t (*recv)(void*,tcp_pcb*,pbuf*,err_t)=nullptr; };
#define tcp_sndbuf(p) 8760
inline void tcp_arg(tcp_pcb* p, void* a){ p->arg=a; }
inline void tcp_recv(tcp_pcb* p, err_t (*f)(void*,tcp_pcb*,pbuf*,err_t)){ p->recv=f; }
inline void tcp_sent(tcp_pcb*, void*){}
inline void tcp_err(tcp_pcb*, void (*)(void*,err_t)){}
inline void tcp_poll(tcp_pcb*, err_t (*)(void*,tcp_pcb*), int){}
inline void tcp_recved(tcp_pcb* p, u16_t n){ p->recved+=n; }
inline err_t tcp_write(tcp_pcb* p, const void* d, u16_t n, int){ p->out.append((const char*)d,n); return ERR_OK; }
inline err_t tcp_output(tcp_pcb*){ return ERR_OK; }
inline err_t tcp_close(tcp_pcb* p){ p->closed=true; return ERR_OK; }
inline void tcp_abort(tcp_pcb* p){ p->aborted=true; }
#define TCP_WRITE_FLAG_COPY 1
#define TCP_WRITE_FLAG_MORE 2
inline tcp_pcb* tcp_new_ip_type(int){ return nullptr; }
inline err_t tcp_bind(tcp_pcb*, const void*, int){ return ERR_OK; }
inline tcp_pcb* tcp_listen_with_backlog(tcp_pcb*, int){ return nullptr; }
inline void tcp_accept(tcp_pcb*, err_t (*)(void*,tcp_pcb*,err_t)){}
#define IPADDR_TYPE_ANY 46
#define IP_ANY_TYPE nullptr
// udp
struct udp_pcb { std::vector<std::string> sent; };
inline udp_pcb* udp_new(){ return new udp_pcb; }
inline err_t udp_bind(udp_pcb*, const void*, int){ return ERR_OK; }
inline void udp_recv(udp_pcb*, void (*)(void*,udp_pcb*,pbuf*,const ip_addr_t*,u16_t), void*){}
inline void udp_remove(udp_pcb* p){ delete p; }
#define PBUF_TRANSPORT 0
#define PBUF_RAM 0
inline pbuf* pbuf_alloc(int, u16_t n, int){ auto*p=new pbuf; p->data.assign(n,0); p->tot_len=p->len=n; return p; }
inline err_t pbuf_take(pbuf* p, const void* d, u16_t n){ p->data.assign((const char*)d,n); return ERR_OK; }
inline err_t udp_sendto(udp_pcb* u, pbuf* p, const ip_addr_t*, u16_t){ u->sent.push_back(p->data); return ERR_OK; }
