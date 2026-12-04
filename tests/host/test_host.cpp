// Host-side unit tests for pico_captive_connect's parsing logic.
// Runs on a PC with small stand-ins for lwIP (see stubs/). From this folder:
//   g++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -Istubs -I../../include -I../../src test_host.cpp -o test_host && ASAN_OPTIONS=detect_leaks=0 ./test_host
#include <cstdio>
#include <cassert>
#include "lwip_stub.h"
#include "pcc_util.cpp"
#include "http_server.cpp"
#include "dns_hijack.cpp"
static int fails=0;
#define CHECK(c) do{ if(!(c)){ printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#c); fails++; } }while(0)

static std::string last_method, last_path, last_body; static int handled=0;
static void handler(const HttpRequest& r, HttpResponse& resp){ handled++; last_method=r.method; last_path=r.path; last_body=std::string(r.body, r.body_len); resp.body="hi"; resp.body_len=2; }

static tcp_pcb* open_conn(){ auto* p=new tcp_pcb; CHECK(on_accept(nullptr,p,ERR_OK)==ERR_OK); return p; }
static err_t feed(tcp_pcb* p, const std::string& s){ return p->recv(p->arg,p,mkpbuf(s),ERR_OK); }
static int used(){ int n=0; for(auto&c:conns) n+=c.used; return n; }

int main(){
  g_handler = handler;
  // 1. GET split across segments
  { auto*p=open_conn(); feed(p,"GET /?x=1 HTTP/1.1\r\nHost: a\r\n"); CHECK(handled==0); CHECK(p->out.empty());
    feed(p,"\r\n"); CHECK(handled==1); CHECK(last_method=="GET"); CHECK(last_path=="/"); CHECK(p->closed);
    CHECK(p->out.find("HTTP/1.1 200 OK")==0); CHECK(p->out.find("Content-Length: 2\r\n")!=std::string::npos); CHECK(p->out.substr(p->out.size()-2)=="hi");
    CHECK(used()==0); }
  // 2. POST with body in separate segment (the iOS/Chrome case), lowercase header
  { auto*p=open_conn(); feed(p,"POST /save HTTP/1.1\r\ncontent-length: 21\r\n\r\n"); CHECK(handled==1);
    feed(p,"s=My+Net%21&p=a%26b&n"); CHECK(handled==2); CHECK(last_body=="s=My+Net%21&p=a%26b&n"); CHECK(last_path=="/save");
    char v[64]; CHECK(form_get(last_body.data(), last_body.size(), "s", v, sizeof v)); CHECK(!strcmp(v,"My Net!"));
    CHECK(form_get(last_body.data(), last_body.size(), "p", v, sizeof v)); CHECK(!strcmp(v,"a&b"));
    CHECK(form_get(last_body.data(), last_body.size(), "n", v, sizeof v)); CHECK(v[0]==0);
    CHECK(!form_get(last_body.data(), last_body.size(), "x", v, sizeof v)); CHECK(used()==0); }
  // 3. Body byte by byte
  { auto*p=open_conn(); std::string req="POST /save_mqtt HTTP/1.1\r\nContent-Length: 6\r\n\r\nh=abcd"; for(char c: req) feed(p,std::string(1,c));
    CHECK(handled==3); CHECK(last_body=="h=abcd"); CHECK(p->recved==req.size()); }
  // 4. Oversized request -> 413, never handled
  { auto*p=open_conn(); feed(p,"POST / HTTP/1.1\r\nContent-Length: 999999\r\n\r\n"); CHECK(handled==3); CHECK(p->out.find("413")!=std::string::npos); CHECK(used()==0);
    auto*q=open_conn(); feed(q,std::string(3000,'A')); CHECK(q->out.find("413")!=std::string::npos); CHECK(handled==3); CHECK(used()==0); }
  // 5. Peer closes early -> slot freed
  { auto*p=open_conn(); feed(p,"GET / HT"); CHECK(used()==1); p->recv(p->arg,p,nullptr,ERR_OK); CHECK(used()==0); CHECK(p->closed); }
  // 6. Pool exhaustion: 5th connection refused, idle timeout frees
  { tcp_pcb* ps[5]; for(int i=0;i<4;i++) ps[i]=open_conn(); ps[4]=new tcp_pcb; CHECK(on_accept(nullptr,ps[4],ERR_OK)==ERR_ABRT); CHECK(ps[4]->aborted);
    for(int t=0;t<HTTP_IDLE_TIMEOUT_S;t++) for(int i=0;i<4;i++) if(ps[i]->arg) on_poll(ps[i]->arg, ps[i]);
    CHECK(used()==0); for(int i=0;i<4;i++) CHECK(ps[i]->aborted); }
  // 7. on_err frees slot
  { auto*p=open_conn(); on_err(p->arg, ERR_ABRT); CHECK(used()==0); }
  // 8. bad request line
  { auto*p=open_conn(); feed(p,"GARBAGE\r\n\r\n"); CHECK(p->out.find("400")!=std::string::npos); }

  // form_get edge cases
  { char v[6]; CHECK(form_get("s=abcdefgh",10,"s",v,sizeof v)); CHECK(!strcmp(v,"abcde"));
    char w[16]; CHECK(form_get("ss=1&s=2",8,"s",w,sizeof w)); CHECK(!strcmp(w,"2"));
    CHECK(form_get("s=%4",4,"s",w,sizeof w)); CHECK(!strcmp(w,"%4"));
    CHECK(form_get("s=%zz%41",8,"s",w,sizeof w)); CHECK(!strcmp(w,"%zzA"));
    CHECK(form_get("a=1&s=%2",8,"s",w,sizeof w)); CHECK(!strcmp(w,"%2"));
    // value runs to segment end, not past '&'
    CHECK(form_get("s=x%&t=1",8,"s",w,sizeof w)); CHECK(!strcmp(w,"x%")); }
  // html_escape
  { char o[64]; html_escape("a'b\"<c>&",o,sizeof o); CHECK(!strcmp(o,"a&#39;b&quot;&lt;c&gt;&amp;"));
    char s[5]; html_escape("<<<",s,sizeof s); CHECK(!strcmp(s,"&lt;")); html_escape("abcdef",s,sizeof s); CHECK(!strcmp(s,"abcd")); }
  // topics
  CHECK(mqtt_topic_matches("a/b","a/b")); CHECK(!mqtt_topic_matches("a/b","a/bc")); CHECK(!mqtt_topic_matches("a/bc","a/b"));
  CHECK(mqtt_topic_matches("a/+/c","a/b/c")); CHECK(!mqtt_topic_matches("a/+","a/b/c")); CHECK(mqtt_topic_matches("a/#","a/b/c"));
  CHECK(mqtt_topic_matches("a/#","a")); CHECK(mqtt_topic_matches("#","x/y")); CHECK(!mqtt_topic_matches("#","$SYS/x")); CHECK(mqtt_topic_matches("+/b","/b"));
  CHECK(mqtt_topic_matches("nutrino/cmd","nutrino/cmd")); CHECK(!mqtt_topic_matches("a/b","a")); CHECK(mqtt_topic_matches("+","x")); CHECK(!mqtt_topic_matches("+","x/y"));

  // DNS
  { ip4_addr_t ip; IP4_ADDR(&ip,192,168,4,1); dns_hijack_start(ip);
    auto q=[](uint16_t qtype, bool edns){ std::string s; s+= std::string("\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00",10); s+= (char)0; s+=(char)(edns?1:0);
      s+= "\x07""example\x03""com"; s+=(char)0; s+=(char)(qtype>>8); s+=(char)(qtype&0xff); s+=std::string("\x00\x01",2);
      if(edns){ s+=std::string("\x00\x00\x29\x10\x00\x00\x00\x00\x00\x00\x00",11);} return s; };
    std::string a=q(1,true); dns_recv(nullptr,dns_pcb,mkpbuf(a),nullptr,53);
    CHECK(dns_pcb->sent.size()==1); if(dns_pcb->sent.empty()) return 1; auto& r=dns_pcb->sent[0]; size_t qend=12+13+4;
    CHECK(r.size()==qend+16); CHECK((uint8_t)r[2]==0x85); CHECK(r[7]==1); CHECK(r[11]==0); CHECK(r[0]==0x12);
    CHECK((uint8_t)r[r.size()-4]==192 && (uint8_t)r[r.size()-1]==1);
    dns_recv(nullptr,dns_pcb,mkpbuf(q(28,false)),nullptr,53); CHECK(dns_pcb->sent.size()==2); CHECK(dns_pcb->sent[1][7]==0); CHECK(dns_pcb->sent[1].size()==qend);
    std::string resp=q(1,false); resp[2]|=0x80; dns_recv(nullptr,dns_pcb,mkpbuf(resp),nullptr,53); CHECK(dns_pcb->sent.size()==2);
    dns_recv(nullptr,dns_pcb,mkpbuf(q(1,false).substr(0,20)),nullptr,53); CHECK(dns_pcb->sent.size()==2);
    std::string bad=q(1,false); bad[12]=(char)0xC0; dns_recv(nullptr,dns_pcb,mkpbuf(bad),nullptr,53); CHECK(dns_pcb->sent.size()==2);
    dns_hijack_stop(); }
  printf(fails? "%d FAILURES\n":"ALL TESTS PASSED\n", fails); return fails!=0;
}
