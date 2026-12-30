// Our own DirectPlay: the IDirectPlay3A / IDirectPlayLobby2A interfaces, speaking Microsoft's wire protocol over plain sockets.
#include "rt.h"
#ifdef _WIN32
#define FD_SETSIZE 512
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Sock; typedef int slen;
#define closesock closesocket
#define WOULD (WSAGetLastError()==WSAEWOULDBLOCK)
#define INPROG WOULD
static void nonblock(Sock s){u_long o=1;ioctlsocket(s,FIONBIO,&o);}
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
typedef int Sock; typedef socklen_t slen;
#define INVALID_SOCKET (-1)
#define closesock close
#define WOULD (errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)
#define INPROG (errno==EINPROGRESS)
static void nonblock(Sock s){fcntl(s,F_SETFL,fcntl(s,F_GETFL,0)|O_NONBLOCK);}
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define DPERR(n) (0x88770000u|(n))
enum{E_SMALL=30,E_NOCREATE=70,E_BADPLAYER=150,E_NOCONN=170,E_NOMSG=190,E_NOSESS=220,E_BIG=230,E_TIMEOUT=240,E_NONEW=330,E_PASSWORD=340,E_NOTLOBBIED=1070};
#define INVAL 0x80070057u
#define MAXFRAME (1u<<20)
typedef struct{struct in_addr ip;u16 port;}Ad;
typedef struct{u32 flags;u8 inst[16],app[16];u32 max,cur,user[4],res;char name[128],pass[64];u16 port;struct in_addr ip;u32 seen;}Sess;
typedef struct{u32 id,flags,ev,sys,ver,heard;Ad t,u;bool local;char sn[64],ln[64];u8*data;u32 nd;u8*ldata;u32 nl;}Player;
typedef struct Qm{struct Qm*next;u32 from,to,n;u8 d[];}Qm;
static SDL_Mutex*nm;static Sess cur,found[64];static int nfound;static bool open_,host,lost;static int joinres; // joinres: 0 waiting, 1 joined, <0 refused
static Player pl[256];static int npl;static Sock lsock=INVALID_SOCKET,usock=INVALID_SOCKET,esock=INVALID_SOCKET,eusock=INVALID_SOCKET;static u16 lport,uport;
static u32 sysid,hostid,nextpeer,nextplayer;static Ad hostad;static int jstate;static u8 enumapp[16]; // the system players of this machine and of the host
static Qm*qhead,*qtail;static u32 qcount;static char target[128];static u32 enumuntil,lastq;
#define LK() SDL_LockMutex(nm)
#define UL() SDL_UnlockMutex(nm)

// Started by a lobby (see lobby/talauncher.c): what GetConnectionSettings and Connect hand to the game.
int g_lobby;char g_lobby_player[64],g_lobby_addr[128];u8 g_lobby_guid[16];static u32 lob;
// tells the launcher when the host closes the session to newcomers, which is when the match starts
static void lobbystate(void);
// ---- serialisation: little endian, every read is bounds-checked
typedef struct{u8*p;u32 n,cap;}W;typedef struct{const u8*p;u32 n;bool bad;}Rd;
static void wb(W*w,const void*d,u32 n){if(w->n+n>w->cap){w->cap=(w->n+n)*2+64;w->p=realloc(w->p,w->cap);}if(n)memcpy(w->p+w->n,d,n);w->n+=n;}
static void w4(W*w,u32 v){wb(w,&v,4);} 
static const u8*rb(Rd*r,u32 n){if(r->bad||n>r->n){r->bad=true;return 0;}const u8*p=r->p;r->p+=n;r->n-=n;return p;}
static u32 r4(Rd*r){const u8*p=rb(r,4);u32 v=0;if(p)memcpy(&v,p,4);return v;}

// ---- message queue
static void enq(u32 from,u32 to,const u8*d,u32 n){Qm*q=malloc(sizeof*q+n);q->next=0;q->from=from;q->to=to;q->n=n;if(n)memcpy(q->d,d,n);if(qtail)qtail->next=q;else qhead=q;qtail=q;qcount++;for(int i=0;i<npl;i++)if(pl[i].local&&pl[i].id==to&&pl[i].ev)event_set(pl[i].ev);}
// System messages hold pointers into their own buffer. They are queued with offsets and fixed up in Receive.
static void sysmsg(u32 type,Player*p,u32 except){if(p&&(p->flags&1))return;W w={0};u32 z=0;w4(&w,type);
    if(type==3||type==5){w4(&w,1);w4(&w,p->id);u32 hdr=type==3?48:52,ds=p->nd,o=hdr,sn=o+ds,ln=sn+(u32)strlen(p->sn)+1;
        if(type==3){w4(&w,cur.cur);w4(&w,ds?o:0);w4(&w,ds);}else{w4(&w,0);w4(&w,0);w4(&w,ds?o:0);w4(&w,ds);}
        w4(&w,16);w4(&w,0);w4(&w,sn);w4(&w,ln);w4(&w,0);w4(&w,p->flags);wb(&w,p->data,ds);wb(&w,p->sn,(u32)strlen(p->sn)+1);wb(&w,p->ln,(u32)strlen(p->ln)+1);}
    else if(type==0x102){w4(&w,1);w4(&w,p->id);w4(&w,p->nd?20:0);w4(&w,p->nd);wb(&w,p->data,p->nd);}
    else if(type==0x103){w4(&w,1);w4(&w,p->id);w4(&w,16);w4(&w,0);w4(&w,28);w4(&w,28+(u32)strlen(p->sn)+1);wb(&w,p->sn,(u32)strlen(p->sn)+1);wb(&w,p->ln,(u32)strlen(p->ln)+1);}
    else if(type==0x104){w4(&w,80);w4(&w,cur.flags);wb(&w,cur.inst,16);wb(&w,cur.app,16);w4(&w,cur.max);w4(&w,cur.cur);w4(&w,84);w4(&w,0);w4(&w,z);w4(&w,z);for(int i=0;i<4;i++)w4(&w,cur.user[i]);wb(&w,cur.name,(u32)strlen(cur.name)+1);}
    for(int i=0;i<npl;i++)if(pl[i].local&&!(pl[i].flags&1)&&pl[i].id!=except)enq(0,pl[i].id,w.p,w.n);free(w.p);}
static void fixup(u32 a,u32 n){if(n<4)return;u32 t=L32(a);static const u8 o3[]={16,32,36,0},o5[]={20,36,40,0},o2[]={12,0},o13[]={20,24,0},o4[]={52,0};const u8*o=t==3?o3:t==5?o5:t==0x102?o2:t==0x103?o13:t==0x104?o4:0;if(o)for(;*o;o++)if(*o+4u<=n&&L32(a+*o))P32(a+*o,a+L32(a+*o));}

// ---- players
static Player*pfind(u32 id){for(int i=0;i<npl;i++)if(pl[i].id==id)return &pl[i];return 0;}
static void count(void){cur.cur=0;for(int i=0;i<npl;i++)if(!(pl[i].flags&1))cur.cur++;}
static Player*padd(u32 id,bool local,const char*sn,const char*ln,const u8*d,u32 n,u32 fl){if(npl==256||pfind(id))return 0;Player*p=&pl[npl++];memset(p,0,sizeof*p);p->id=id;p->local=local;p->flags=fl;p->ver=14;snprintf(p->sn,64,"%s",sn);snprintf(p->ln,64,"%s",ln);p->data=malloc(n+1);if(n)memcpy(p->data,d,n);p->nd=n;count();return p;}
static void pdel(u32 id){Player*p=pfind(id);if(!p)return;sysmsg(5,p,id);free(p->data);free(p->ldata);memmove(p,p+1,sizeof(Player)*(size_t)(&pl[npl]-(p+1)));npl--;count();}
static void deliver(u32 from,u32 to,const u8*d,u32 n){for(int i=0;i<npl;i++)if(pl[i].local&&!(pl[i].flags&1)&&(to?pl[i].id==to:pl[i].id!=from))enq(from,pl[i].id,d,n);}

// ---- addresses and strings
static bool adeq(Ad a,Ad b){return a.ip.s_addr==b.ip.s_addr&&a.port==b.port;} static bool isloop(struct in_addr a){return (ntohl(a.s_addr)>>24)==127;}
static struct sockaddr_in sa(struct in_addr ip,u16 port){struct sockaddr_in a;memset(&a,0,sizeof a);a.sin_family=AF_INET;a.sin_addr=ip;a.sin_port=htons(port);return a;}
static const u16 cp1252[32]={0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
static u32 wlen(const char*s){return s[0]?2*((u32)strlen(s)+1):0;}

// ---- the wire: Microsoft's DirectPlay 4 protocol ([MC-DPL4CS]), so Windows players and TA Forever's bridge understand us
// A message is a 20-byte prefix (size and token, reply address), 'play', a command and a version. Each machine has a hidden
// "system player" and listens on TCP 2300-2399 and UDP 2350-2399; the host also answers session queries on port 47624.
// Every machine talks to every other directly: guaranteed data and housekeeping go over TCP, the rest over UDP.
enum{C_ENUMREPLY=1,C_ENUM=2,C_REQID=5,C_REQREPLY=7,C_CREATE=8,C_DELETE=0xb,C_PDATA=0xf,C_PNAME=0x10,C_FWDREQ=0x13,C_PACKET=0x15,C_PING=0x16,C_PONG=0x17,C_DEAD=0x18,C_WRAP=0x19,C_SDESC=0x1a,C_FWDFAIL=0x24,C_SUPER=0x29,C_FWD=0x2e,C_FWDACK=0x2f,C_PACKET2=0x30,C_PACKET2ACK=0x31,C_HOSTIS=0x35,C_VERIFY=0x38};
#define DPVER 14
#define PLAY 0x79616c70u
static void w2(W*w,u32 v){u16 x=(u16)v;wb(w,&x,2);} static u32 r2(Rd*r){const u8*p=rb(r,2);return p?p[0]|p[1]<<8:0;} static u32 r1(Rd*r){const u8*p=rb(r,1);return p?*p:0;}
static void wad(W*w,struct in_addr ip,u16 port){static const u8 z[8];w2(w,2);w2(w,htons(port));wb(w,&ip,4);wb(w,z,8);}
static Ad rad(Rd*r,Ad from){Ad a=from;r2(r);const u8*p=rb(r,2),*q=rb(r,4);rb(r,8);if(!r->bad){a.port=(u16)(p[0]<<8|p[1]);struct in_addr ip;memcpy(&ip,q,4);if(ip.s_addr&&!(isloop(ip)&&!isloop(from.ip)))a.ip=ip;}return a;} // no address, or the sender's own loopback: the sender's machine
static void wwide(W*w,const char*s){do{u8 b=(u8)*s;w2(w,b>=0x80&&b<0xa0?cp1252[b-0x80]:b);}while(*s++);}
static void rwide(Rd*r,char*o,u32 cap){u32 n=0,v;while((v=r2(r))&&!r->bad){if(v>=0x100){u32 i;for(i=0;i<32&&cp1252[i]!=v;i++);v=i<32?0x80+i:'?';}if(n+1<cap)o[n++]=(char)v;}o[n]=0;}
static void put4(W*w,u32 o,u32 v){memcpy(w->p+o,&v,4);}
static W mk(u32 cmd){W w={0};struct in_addr z={0};w4(&w,0);wad(&w,z,lport);w4(&w,PLAY);w2(&w,cmd);w2(&w,DPVER);return w;}
static void wdesc(W*w,Sess*s){w4(w,80);w4(w,s->flags|(s->pass[0]?0x400:0));wb(w,s->inst,16);wb(w,s->app,16);w4(w,s->max);w4(w,s->cur);w4(w,0);w4(w,0);w4(w,s->res);w4(w,0);for(int i=0;i<4;i++)w4(w,s->user[i]);}
static bool rdesc(Rd*r,Sess*s){u32 n=r4(r);s->flags=r4(r);const u8*a=rb(r,16),*b=rb(r,16);if(a)memcpy(s->inst,a,16);if(b)memcpy(s->app,b,16);s->max=r4(r);s->cur=r4(r);r4(r);r4(r);s->res=r4(r);r4(r);for(int i=0;i<4;i++)s->user[i]=r4(r);return !r->bad&&n==80;}
static Rd at(const u8*m,u32 n,u32 o){Rd r={m+(o<=n?o:n),o<=n?n-o:0,o>n};return r;}

// connections: each side opens its own TCP connection to send on; what arrives on any of them is read
typedef struct{Sock s;bool used,out,up,last;Ad a;u8*in;u32 nin,cin;u8*q;u32 nq,cq;u32 t0,fails;}Conn;
static Conn cn[160];static void gone(Ad a);
static void cfree(Conn*p){if(p->s!=INVALID_SOCKET)closesock(p->s);free(p->in);free(p->q);memset(p,0,sizeof*p);p->s=INVALID_SOCKET;}
static bool copen(Conn*p){if(p->s!=INVALID_SOCKET)closesock(p->s);p->up=false;p->t0=now_ms();p->s=socket(AF_INET,SOCK_STREAM,0);if(p->s==INVALID_SOCKET)return false;nonblock(p->s);int o=1;setsockopt(p->s,IPPROTO_TCP,TCP_NODELAY,(void*)&o,sizeof o);struct sockaddr_in a=sa(p->a.ip,p->a.port);return !connect(p->s,(void*)&a,sizeof a)||INPROG;}
static void cflush(Conn*p){while(p->nq){int k=(int)send(p->s,(const char*)p->q,p->nq>1<<16?1<<16:p->nq,MSG_NOSIGNAL);if(k<=0)return;memmove(p->q,p->q+k,p->nq-(u32)k);p->nq-=(u32)k;}}
static Conn*cnew(void){for(int i=0;i<160;i++)if(!cn[i].used){memset(&cn[i],0,sizeof cn[i]);cn[i].s=INVALID_SOCKET;cn[i].used=true;return &cn[i];}return 0;}
static void fin(W*w){put4(w,0,w->n|0xFAB00000u);}
static void tcp(Ad a,W*w,bool last){Conn*p=0;fin(w);if(!last)for(int i=0;i<160;i++)if(cn[i].used&&cn[i].out&&!cn[i].last&&adeq(cn[i].a,a)){p=&cn[i];break;}
    if(!p){p=cnew();if(!p){LOG("directplay: too many connections");return;}p->out=true;p->a=a;p->last=last;if(!copen(p)){cfree(p);return;}}
    if(p->nq+w->n>p->cq){p->cq=(p->nq+w->n)*2;p->q=realloc(p->q,p->cq);}memcpy(p->q+p->nq,w->p,w->n);p->nq+=w->n;if(p->up)cflush(p);}
static void udp1(Ad a,const void*d,u32 n){struct sockaddr_in s=sa(a.ip,a.port);if(usock!=INVALID_SOCKET)sendto(usock,d,n,0,(void*)&s,sizeof s);}
static void toall(W*w,Player*except){for(int i=0;i<npl;i++)if((pl[i].flags&1)&&!pl[i].local&&&pl[i]!=except)tcp(pl[i].t,w,false);}

// players on the wire
static void waddrs(W*w,Player*p){struct in_addr z={0};if(p->local){wad(w,z,lport);wad(w,z,uport);}else{wad(w,p->t.ip,p->t.port);wad(w,p->u.ip,p->u.port);}}
static W mkplayer(u32 cmd,Player*p){W w=mk(cmd);u32 a=wlen(p->sn),b=wlen(p->ln);w4(&w,0);w4(&w,p->id);w4(&w,0);w4(&w,28);w4(&w,0);
    w4(&w,48+a+b+32+p->nd);w4(&w,p->flags&~8u);w4(&w,p->id);w4(&w,a);w4(&w,b);w4(&w,32);w4(&w,p->nd);w4(&w,0);w4(&w,p->sys);w4(&w,48);w4(&w,DPVER);w4(&w,0);if(a)wwide(&w,p->sn);if(b)wwide(&w,p->ln);waddrs(&w,p);wb(&w,p->data,p->nd);return w;}
static Player*rplayer(const u8*m,u32 n,Ad from,bool*isnew){Rd r=at(m,n,8+12);u32 o=r4(&r);*isnew=false;r=at(m,n,o?o:28);r4(&r);u32 fl=r4(&r),id=r4(&r),a=r4(&r),b=r4(&r),sp=r4(&r),nd=r4(&r);r4(&r);u32 sys=r4(&r),fx=r4(&r),ver=r4(&r);
    u32 s=(o?o:28)+(fx?fx:48);if(r.bad||a>n||b>n||sp>n||nd>n)return 0;char sn[64]="",ln[64]="";if(a){r=at(m,n,s);rwide(&r,sn,64);}if(b){r=at(m,n,s+a);rwide(&r,ln,64);}
    Ad t={{0}},u={{0}};Player*sy=(fl&1)?0:pfind(sys);if(sp>=32){r=at(m,n,s+a+b);t=rad(&r,from);u=rad(&r,from);if(r.bad)return 0;}else if(sy){t=sy->t;u=sy->u;}
    r=at(m,n,s+a+b+sp);const u8*d=rb(&r,nd);if(r.bad||pfind(id)||(!(fl&1)&&!sy))return pfind(id);
    Player*p=padd(id,false,sn,ln,d,nd,fl&~8u);if(p){p->sys=fl&1?id:sys;p->t=t;p->u=u;p->ver=ver;*isnew=true;}return p;}
static u32 newid(void){return ((nextpeer++<<16)|(nextplayer++&0xffff))^cur.res;}
static W mksuper(void){W w=mk(C_SUPER);u32 dn=wlen(cur.name),pn=wlen(cur.pass);w4(&w,(u32)npl);w4(&w,0);w4(&w,36+80+dn+pn);w4(&w,0);w4(&w,36);w4(&w,dn?36+80:0);w4(&w,pn?36+80+dn:0);wdesc(&w,&cur);if(dn)wwide(&w,cur.name);if(pn)wwide(&w,cur.pass);
    for(int i=0;i<npl;i++){Player*p=&pl[i];u32 dl=p->nd==0?0:p->nd<256?1:p->nd<65536?2:3;w4(&w,16);w4(&w,p->flags&~8u);w4(&w,p->id);w4(&w,(p->sn[0]?1:0)|(p->ln[0]?2:0)|1<<2|dl<<4);w4(&w,(p->flags&1)?p->ver:p->sys);if(p->sn[0])wwide(&w,p->sn);if(p->ln[0])wwide(&w,p->ln);
        if(dl==1){u8 b=(u8)p->nd;wb(&w,&b,1);}else if(dl==2)w2(&w,p->nd);else if(dl==3)w4(&w,p->nd);wb(&w,p->data,p->nd);u8 k=32;wb(&w,&k,1);waddrs(&w,p);}return w;}
static u32 rlen(Rd*r,u32 k){return k==1?r1(r):k==2?r2(r):k==3?r4(r):0;}
static bool rsuper(const u8*m,u32 n,Ad from){Rd r=at(m,n,8);u32 np=r4(&r);r4(&r);u32 po=r4(&r);r4(&r);u32 dof=r4(&r),no=r4(&r);if(r.bad)return false;Sess s=cur;r=at(m,n,dof);if(!rdesc(&r,&s))return false;if(no){r=at(m,n,no);rwide(&r,s.name,sizeof s.name);}cur=s;
    r=at(m,n,po);while(np--&&!r.bad){u32 sz=r4(&r),fl=r4(&r),id=r4(&r),inf=r4(&r);if(sz>16)rb(&r,sz-16);u32 sv=r4(&r);char sn[64]="",ln[64]="";if(inf&1)rwide(&r,sn,64);if(inf&2)rwide(&r,ln,64);u32 nd=rlen(&r,inf>>4&3);const u8*d=rb(&r,nd);u32 sp=rlen(&r,inf>>2&3);Rd q={r.p,r.n<sp?r.n:sp,false};rb(&r,sp);Ad t={{0}},u={{0}};if(sp>=32){t=rad(&q,from);u=rad(&q,from);}
        if(inf>>6&3){u32 k=rlen(&r,inf>>6&3);rb(&r,k<65536?k*4:~0u);}if(inf&0x100)r4(&r);if(inf>>9&3){u32 k=rlen(&r,inf>>9&3);rb(&r,k<65536?k*4:~0u);}
        if(r.bad)return false;if(pfind(id))continue;Player*p=padd(id,false,sn,ln,d,nd,fl&~8u);if(!p)return false;p->sys=fl&1?id:sv;p->ver=fl&1?sv:0;p->t=t;p->u=u;if((fl&3)==3)hostid=id;}
    return !r.bad;}

// joining: the host waits for every other machine to acknowledge the newcomer (at most 15 s) before it sends the player list
static struct{u32 id,left,t0;}joining[16];static struct{u32 t;bool sys;}resv[16];static u32 reqid,reqres;static int reqwait;static u32 madelocal;
static void welcome(int i){Player*p=pfind(joining[i].id);joining[i].id=0;if(!p)return;W w=mksuper();tcp(p->t,&w,false);free(w.p);LOG("directplay: a player's machine joined (%s:%u)",inet_ntoa(p->t.ip),p->t.port);}
static void drophost(void);
static void leave(u32 sysid,bool tell){Player*s=pfind(sysid);if(!s)return;Ad a=s->t;for(int i=0;i<npl;)if(pl[i].sys==sysid&&pl[i].id!=sysid){if(tell){W w=mk(C_DELETE);w4(&w,0);w4(&w,pl[i].id);w4(&w,0);w4(&w,0);w4(&w,0);toall(&w,s);free(w.p);}pdel(pl[i].id);}else i++;
    if(tell){W w=mk(C_DELETE);w4(&w,0);w4(&w,sysid);w4(&w,0);w4(&w,0);w4(&w,0);toall(&w,s);free(w.p);}for(int i=0;i<16;i++)if(joining[i].id==sysid)joining[i].id=0;pdel(sysid);
    for(int i=0;i<160;i++)if(cn[i].used&&cn[i].out&&!cn[i].last&&adeq(cn[i].a,a))cfree(&cn[i]);LOG("directplay: a player's machine left");if(sysid==hostid&&!host)drophost();}
static void lostall(const char*why){if(!open_||lost)return;lost=true;if(!joinres)joinres=-E_NOCONN;for(int i=0;i<npl;)if(!pl[i].local){pdel(pl[i].id);}else i++;sysmsg(0x31,0,0);LOG("directplay: session lost (%s)",why);}
static void gone(Ad a){for(int i=0;i<npl;i++)if((pl[i].flags&1)&&!pl[i].local&&adeq(pl[i].t,a)){u32 id=pl[i].id;LOG("directplay: cannot reach %s:%u",inet_ntoa(a.ip),a.port);if(host||id==hostid)leave(id,host);return;}if(!host&&!joinres&&open_&&adeq(a,hostad))joinres=-E_NOCONN;}
static bool enumopen(void);
static void drophost(void){if(!(cur.flags&4)){lostall("the host left");return;}Player*b=0;for(int i=0;i<npl;i++)if((pl[i].flags&1)&&(!b||pl[i].id<b->id))b=&pl[i];if(!b){lostall("the host left");return;}
    hostid=b->id;if(!b->local){hostad=b->t;return;}b->flags|=3;host=true;nextpeer=0x4000+(now_ms()&0xfff);nextplayer=1;for(int i=0;i<npl;i++){u32 x=(pl[i].id^cur.res)&0xffff;if(x>=nextplayer)nextplayer=x+1;}enumopen();
    W w=mk(C_HOSTIS);w4(&w,0);w4(&w,b->id);w4(&w,7);w4(&w,32);waddrs(&w,b);toall(&w,0);free(w.p);sysmsg(0x101,0,0);LOG("directplay: this machine is now the host");}

static void appmsg(const u8*d,u32 n){if(n<8)return;u32 f,to;memcpy(&f,d,4);memcpy(&to,d+4,4);Player*p=pfind(f);if(!p||p->local)return;Player*s=pfind(p->sys);if(s)s->heard=now_ms();deliver(f,to,d+8,n-8);}
typedef struct{u8 g[16];u8*p;u8*have;u32 n,parts,got,t;}Asm;static Asm asmb[16]; // messages that were sent in pieces
static void sysrecv(Ad from,const u8*m,u32 n,int depth);
static void packet(Ad from,const u8*m,u32 n,bool ack,int depth){Rd r=at(m,n,8);const u8*g=rb(&r,16);u32 ix=r4(&r),dn=r4(&r),of=r4(&r),tot=r4(&r),sz=r4(&r);u32 po=r4(&r);r=at(m,n,po&&po<n?po:48);const u8*d=rb(&r,dn);if(r.bad||!g||!tot||tot>4096||ix>=tot||sz>MAXFRAME||of>sz||dn>sz-of)return;
    if(ack){W w=mk(C_PACKET2ACK);wb(&w,g,16);w4(&w,ix);tcp(from,&w,false);free(w.p);}
    Asm*a=0,*o=&asmb[0];for(int i=0;i<16;i++){if(asmb[i].p&&!memcmp(asmb[i].g,g,16))a=&asmb[i];if(!asmb[i].p||(o->p&&asmb[i].t-o->t>0x80000000u))o=&asmb[i];}
    if(!a){a=o;free(a->p);free(a->have);memset(a,0,sizeof*a);memcpy(a->g,g,16);a->n=sz;a->parts=tot;a->p=malloc(sz+1);a->have=calloc(tot,1);}a->t=now_ms();if(a->n!=sz||a->parts!=tot||a->have[ix])return;a->have[ix]=1;memcpy(a->p+of,d,dn);if(++a->got<tot)return;
    u8*p=a->p;free(a->have);memset(a,0,sizeof*a);u32 v=0;if(sz>=28)memcpy(&v,p+20,4);if(v==PLAY)sysrecv(from,p+20,sz-20,depth+1);else{if(sz>=8)memcpy(&v,p,4);if(v==PLAY)sysrecv(from,p,sz,depth+1);else appmsg(p,sz);}free(p);}
// m starts at 'play', where the protocol counts its offsets from; `from` is the sender's machine and the port it takes replies on
static void sysrecv(Ad from,const u8*m,u32 n,int depth){if(n<8||depth>2)return;u32 cmd=m[4]|m[5]<<8;Rd r=at(m,n,8);W w={0};if(g_verbose>1)LOG("dp cmd %x n%u at %u from %s:%u",cmd,n,now_ms(),inet_ntoa(from.ip),from.port);if(g_verbose>1&&cmd!=C_PING&&cmd!=C_PONG){char h[1000];u32 k=0;for(u32 i=0;i<n&&i<300;i++)k+=(u32)snprintf(h+k,sizeof h-k,"%02x%s",m[i],i%4==3?" ":"");LOG("dp in  %s",h);}
    for(int i=0;i<npl;i++)if((pl[i].flags&1)&&!pl[i].local&&adeq(pl[i].t,from))pl[i].heard=now_ms();
    switch(cmd){
    case C_ENUM:{if(!open_||!host)return;const u8*g=rb(&r,16);u32 po=r4(&r),f=r4(&r);if(r.bad)return;static const u8 z[16];if(memcmp(g,cur.app,16)&&memcmp(g,z,16))return;if((f&1)&&((cur.flags&0x21)||(cur.max&&cur.cur>=cur.max)))return;
        if(cur.pass[0]&&!(f&0x40)){char pw[64]="";if(po){r=at(m,n,po);rwide(&r,pw,64);}if(strcmp(pw,cur.pass))return;}
        w=mk(C_ENUMREPLY);wdesc(&w,&cur);w4(&w,cur.name[0]?92:0);if(cur.name[0])wwide(&w,cur.name);tcp(from,&w,true);break;}
    case C_ENUMREPLY:{Sess s={0};if(open_||!rdesc(&r,&s))return;u32 no=r4(&r);if(no){r=at(m,n,no);rwide(&r,s.name,sizeof s.name);}s.ip=from.ip;s.port=from.port;s.seen=now_ms();if(g_verbose>1)LOG("dp session '%s' flags %x players %u/%u",s.name,s.flags,s.cur,s.max);int i;for(i=0;i<nfound&&memcmp(found[i].inst,s.inst,16);i++);if(i==nfound){if(nfound==64)return;nfound++;}else if(isloop(found[i].ip)&&s.seen-found[i].seen<3000)s.ip=found[i].ip;found[i]=s;break;}
    case C_REQID:{if(!open_||!host)return;bool sys=r4(&r)&1;u32 k=cur.cur,o=0;for(int i=0;i<16;i++){if(!resv[i].t||now_ms()-resv[i].t>8000)o=(u32)i;else if(resv[i].sys==sys)k++;}
        u32 bad=(sys?cur.flags&0x20:cur.flags&1)||(cur.max&&k>=cur.max)?DPERR(E_NONEW):0;if(bad){w=mk(C_REQREPLY);w4(&w,0);}else{resv[o].t=now_ms()|1;resv[o].sys=sys;w=mk(C_REQREPLY);w4(&w,newid());}for(int i=0;i<6;i++)w4(&w,0);w4(&w,0);w4(&w,0);w4(&w,bad);tcp(from,&w,false);break;}
    case C_REQREPLY:{if(!reqwait)return;reqid=r4(&r);rb(&r,24+8);reqres=r4(&r);if(!r.bad)reqwait=0;break;}
    case C_FWDREQ:{if(!open_||!host)return;Rd q=at(m,n,8+16);u32 po=r4(&q);char pw[64]="";if(po){q=at(m,n,po);rwide(&q,pw,64);}bool nw;u32 err=strcmp(pw,cur.pass)?DPERR(E_PASSWORD):0;for(int i=0;i<16;i++)if(resv[i].t&&resv[i].sys){resv[i].t=0;break;}
        Player*p=err?0:rplayer(m,n,from,&nw);if(!p||!(p->flags&1)){w=mk(C_FWDFAIL);w4(&w,err?err:DPERR(70));tcp(from,&w,false);break;}p->t=from;p->heard=now_ms();if(!nw){W s=mksuper();tcp(from,&s,false);free(s.p);return;}
        int j;for(j=0;j<15&&joining[j].id;j++);if(joining[j].id)welcome(j);joining[j].id=p->id;joining[j].t0=now_ms();joining[j].left=0;for(int i=0;i<npl;i++)if((pl[i].flags&1)&&!pl[i].local&&&pl[i]!=p)joining[j].left++;
        w=mkplayer(C_FWD,p);toall(&w,p);if(!joining[j].left)welcome(j);break;}
    case C_FWD:{bool nw;Player*p=rplayer(m,n,from,&nw);if(!p)return;w=mk(C_FWDACK);w4(&w,p->id);tcp(from,&w,false);break;}
    case C_FWDACK:{u32 id=r4(&r);if(host)for(int i=0;i<16;i++)if(joining[i].id==id&&id&&joining[i].left&&!--joining[i].left)welcome(i);break;}
    case C_FWDFAIL:if(!host&&!joinres){u32 e=r4(&r)&0xffff;joinres=e?-(int)e:-E_NOCONN;}break;
    case C_SUPER:if(!host&&open_&&!joinres&&jstate==2)joinres=rsuper(m,n,from)?1:-E_NOCONN;break;
    case C_CREATE:case C_VERIFY:{if(!open_)return;bool nw;Player*p=rplayer(m,n,from,&nw);if(!p||!nw)return;if(p->flags&1)return;if(host)for(int i=0;i<16;i++)if(resv[i].t&&!resv[i].sys){resv[i].t=0;break;}sysmsg(3,p,0);
        if(cmd==C_CREATE&&!host&&(m[6]|m[7]<<8)>=13&&madelocal&&now_ms()-madelocal<40000){Player*s=pfind(p->sys);if(s){Ad t=s->t;for(int i=0;i<npl;i++)if(pl[i].local&&!(pl[i].flags&1)){W v=mkplayer(C_VERIFY,&pl[i]);tcp(t,&v,false);free(v.p);}}}break;}
    case C_DELETE:{r4(&r);u32 id=r4(&r);Player*p=r.bad?0:pfind(id);if(!p)return;if(p->local){if((p->flags&1)&&!host)lostall("removed by the host");else if(!host)pdel(id);return;}if(p->flags&1)leave(id,false);else pdel(id);break;}
    case C_PDATA:{r4(&r);Player*p=pfind(r4(&r));u32 nd=r4(&r),o=r4(&r);if(r.bad||!p)return;r=at(m,n,o);const u8*d=rb(&r,nd);if(r.bad)return;p->data=realloc(p->data,nd+1);if(nd)memcpy(p->data,d,nd);p->nd=nd;sysmsg(0x102,p,0);break;}
    case C_PNAME:{r4(&r);Player*p=pfind(r4(&r));u32 a=r4(&r),b=r4(&r);if(r.bad||!p)return;p->sn[0]=p->ln[0]=0;if(a){r=at(m,n,a);rwide(&r,p->sn,64);}if(b){r=at(m,n,b);rwide(&r,p->ln,64);}sysmsg(0x103,p,0);break;}
    case C_SDESC:{if(!open_||host)return;r4(&r);u32 no=r4(&r);r4(&r);Sess s=cur;if(!rdesc(&r,&s))return;if(no){r=at(m,n,no);rwide(&r,s.name,sizeof s.name);}s.cur=cur.cur;cur=s;sysmsg(0x104,0,0);break;}
    case C_PING:{u32 id=r4(&r),t=r4(&r);if(!open_||r.bad)return;Player*p=pfind(id);if(p&&p->local)return;if(!p){if(host){w=mk(C_DEAD);tcp(from,&w,false);}break;}p->heard=now_ms();w=mk(C_PONG);w4(&w,sysid);w4(&w,t);fin(&w);udp1(p->u,w.p,w.n);break;}
    case C_PONG:{Player*p=pfind(r4(&r));if(p)p->heard=now_ms();break;}
    case C_DEAD:if(!host)lostall("the host no longer knows this machine");break;
    case C_HOSTIS:{r4(&r);u32 id=r4(&r);Player*p=pfind(id);if(!p||p->local||r.bad)return;if(hostid!=id&&pfind(hostid)&&!host){u32 old=hostid;hostid=id;leave(old,false);}p->flags|=3;hostid=id;hostad=p->t;host=false;break;}
    case C_WRAP:appmsg(m+8,n-8);break;
    case C_PACKET:case C_PACKET2:packet(from,m,n,cmd==C_PACKET2,depth);break;
    default:VLOG("directplay: message %x ignored",cmd);}
    free(w.p);}
static void onmsg(struct in_addr ip,const u8*b,u32 n,bool stream){ // one whole message
    u32 v=0;if(n>=28)memcpy(&v,b+20,4);if(v==PLAY){Ad f={ip,(u16)(b[6]<<8|b[7])};if(isloop(ip)&&(b[3]!=0xFA)){struct in_addr h;memcpy(&h,b+8,4);if(h.s_addr)f.ip=h;}sysrecv(f,b+20,n-20,0);}else if(stream){if(n>=20)appmsg(b+20,n-20);}else appmsg(b,n);}
static void readconn(Conn*p){for(;;){if(p->cin-p->nin<65536){p->cin=p->nin+131072;p->in=realloc(p->in,p->cin);}int k=(int)recv(p->s,(char*)p->in+p->nin,p->cin-p->nin,0);if(k<0&&WOULD)break;
        if(k<=0){if(!p->out||p->last){cfree(p);return;}Ad a=p->a;bool peer=false;for(int i=0;i<npl;i++)if((pl[i].flags&1)&&!pl[i].local&&adeq(pl[i].t,a))peer=true;if(!peer||++p->fails>4){cfree(p);if(peer)gone(a);return;}p->nin=0;if(!copen(p)){cfree(p);gone(a);}return;} // closed: see whether that machine still answers
        p->nin+=(u32)k;u32 o=0;while(p->nin-o>=4){u32 h;memcpy(&h,p->in+o,4);u32 n=h&0xfffff,t=h>>20;if(n<20||(t!=0xFAB&&t!=0xCAB&&t!=0xBAB)){LOG("directplay: not a DirectPlay message");cfree(p);return;}if(p->nin-o<n)break;
            u8*b=malloc(n);memcpy(b,p->in+o,n);o+=n;struct in_addr ip=p->a.ip;onmsg(ip,b,n,true);free(b);if(p->s==INVALID_SOCKET||!p->in)return;}memmove(p->in,p->in+o,p->nin-o);p->nin-=o;}}
static void readudp(Sock*s){static u8 b[65536];struct sockaddr_in a;for(int i=0;i<256&&*s!=INVALID_SOCKET;i++){slen l=sizeof a;int k=(int)recvfrom(*s,(char*)b,sizeof b,0,(void*)&a,&l);if(k<0){if(WOULD)return;continue;}if(g_verbose>1)LOG("dp udp n%d at %u from %s:%u: %02x%02x%02x%02x %02x",k,now_ms(),inet_ntoa(a.sin_addr),ntohs(a.sin_port),b[0],b[1],b[2],b[3],k>8?b[8]:0);onmsg(a.sin_addr,b,(u32)k,false);}}

static u16 enumport(void){const char*e=getenv("TA_DP_PORT");int p=e?atoi(e):0;return p>0&&p<65500?(u16)p:47624;}
static void query(void){if(usock==INVALID_SOCKET)return;W w=mk(C_ENUM);wb(&w,enumapp,16);w4(&w,32);w4(&w,2|0x40);w2(&w,0);fin(&w);
    if(target[0]){char h[128];u16 port=enumport();snprintf(h,sizeof h,"%s",target);char*q=strchr(h,':');if(q){*q=0;if(atoi(q+1)>0)port=(u16)atoi(q+1);}struct addrinfo hi={.ai_family=AF_INET},*r=0;UL();int e=getaddrinfo(h,0,&hi,&r);LK();if(!e&&r){Ad a={((struct sockaddr_in*)(void*)r->ai_addr)->sin_addr,port};udp1(a,w.p,w.n);if(!open_&&lsock!=INVALID_SOCKET)tcp(a,&w,true);}if(r)freeaddrinfo(r);}
    else{Ad a={{htonl(INADDR_BROADCAST)},enumport()};udp1(a,w.p,w.n);a.ip.s_addr=htonl(INADDR_LOOPBACK);udp1(a,w.p,w.n);}free(w.p);}
static void acceptall(Sock l){for(;;){struct sockaddr_in a;slen n=sizeof a;Sock s=accept(l,(void*)&a,&n);if(s==INVALID_SOCKET)return;Conn*p=cnew();if(!p){closesock(s);return;}nonblock(s);p->s=s;p->up=true;p->a.ip=a.sin_addr;p->a.port=ntohs(a.sin_port);p->t0=now_ms();}}
static void timers(void){u32 t=now_ms();static u32 lastping;for(int i=0;i<16;i++)if(joining[i].id&&t-joining[i].t0>15000)welcome(i);
    for(int i=0;i<160;i++){Conn*p=&cn[i];if(p->used&&p->out&&((!p->up&&t-p->t0>10000)||(p->last&&t-p->t0>(p->up&&!p->nq?2000u:10000u)))){/* one-off messages: Microsoft's side drops a message whose connection closes right behind it */Ad a=p->a;bool l=p->last;cfree(p);if(!l)gone(a);}}
    if(open_&&!lost&&(cur.flags&0x40)&&t-lastping>10000){lastping=t;for(int i=0;i<npl;i++){Player*p=&pl[i];if(!(p->flags&1)||p->local||(!host&&p->id!=hostid))continue;if(!p->heard)p->heard=t;if(t-p->heard>120000){gone(p->t);break;}if(t-p->heard>30000){W w=mk(C_PING);w4(&w,sysid);w4(&w,t);fin(&w);udp1(p->u,w.p,w.n);free(w.p);}}}}
static int SDLCALL net(void*u){(void)u;for(;;){fd_set rf,wf;FD_ZERO(&rf);FD_ZERO(&wf);Sock mx=0;Sock*ls[4]={&lsock,&esock,&usock,&eusock};
#define ADD(s,f) do{FD_SET(s,&f);if((s)>mx)mx=(s);}while(0)
        LK();timers();for(int i=0;i<4;i++)if(*ls[i]!=INVALID_SOCKET)ADD(*ls[i],rf);for(int i=0;i<160;i++)if(cn[i].used){if(cn[i].up)ADD(cn[i].s,rf);if(cn[i].nq||!cn[i].up)ADD(cn[i].s,wf);}
        if((s32)(enumuntil-now_ms())>0&&now_ms()-lastq>(target[0]?1500u:400u)){lastq=now_ms();query();UL();continue;}UL();
        if(!mx){SDL_Delay(5);continue;}struct timeval tv={0,5000};
#ifdef _WIN32
        fd_set xf=wf;int k=select(0,&rf,&wf,&xf,&tv);if(k<=0)continue;for(u32 i=0;i<xf.fd_count;i++)FD_SET(xf.fd_array[i],&wf); // Windows reports a failed connect only here
#else
        if(select((int)mx+1,&rf,&wf,0,&tv)<=0)continue;
#endif
        LK();for(int i=0;i<4;i++)if(*ls[i]!=INVALID_SOCKET&&FD_ISSET(*ls[i],&rf)){if(i<2)acceptall(*ls[i]);else readudp(ls[i]);}
        for(int i=0;i<160;i++){Conn*p=&cn[i];if(!p->used||p->s==INVALID_SOCKET)continue;bool rd=p->up&&FD_ISSET(p->s,&rf);
            if(FD_ISSET(p->s,&wf)){if(!p->up){int e=0;slen l=sizeof e;getsockopt(p->s,SOL_SOCKET,SO_ERROR,(void*)&e,&l);if(e){Ad a=p->a;bool la=p->last;cfree(p);if(!la)gone(a);continue;}p->up=true;}cflush(p);}
            if(rd)readconn(p);}UL();}
    return 0;}
static void start(void){if(nm)return;
#ifdef _WIN32
    WSADATA d;WSAStartup(0x202,&d);
#endif
    nm=SDL_CreateMutex();for(int i=0;i<160;i++)cn[i].s=INVALID_SOCKET;SDL_DetachThread(SDL_CreateThread(net,"directplay",0));const char*h=getenv("TA_DP_HOST");if(h)snprintf(target,sizeof target,"%s",h);}
static Sock mkudp(int port){Sock s=socket(AF_INET,SOCK_DGRAM,0);if(s==INVALID_SOCKET)return s;int o=1;setsockopt(s,SOL_SOCKET,SO_BROADCAST,(void*)&o,sizeof o);o=1<<20;setsockopt(s,SOL_SOCKET,SO_RCVBUF,(void*)&o,sizeof o);struct in_addr any={0};struct sockaddr_in a=sa(any,(u16)port);if(bind(s,(void*)&a,sizeof a)){closesock(s);return INVALID_SOCKET;}nonblock(s);return s;}
static Sock mktcp(int port){Sock s=socket(AF_INET,SOCK_STREAM,0);if(s==INVALID_SOCKET)return s;struct in_addr any={0};struct sockaddr_in a=sa(any,(u16)port);
#ifndef _WIN32
    int o=1;setsockopt(s,SOL_SOCKET,SO_REUSEADDR,&o,sizeof o);
#endif
    if(bind(s,(void*)&a,sizeof a)||listen(s,32)){closesock(s);return INVALID_SOCKET;}nonblock(s);return s;}
static bool netopen(void){if(lsock==INVALID_SOCKET)for(int p=2300;p<2400&&lsock==INVALID_SOCKET;p++)if((lsock=mktcp(p))!=INVALID_SOCKET)lport=(u16)p;
    if(usock==INVALID_SOCKET)for(int p=2350;p<2400&&usock==INVALID_SOCKET;p++)if((usock=mkudp(p))!=INVALID_SOCKET)uport=(u16)p;return lsock!=INVALID_SOCKET&&usock!=INVALID_SOCKET;}
static bool enumopen(void){if(esock==INVALID_SOCKET)esock=mktcp(enumport());if(eusock==INVALID_SOCKET)eusock=mkudp(enumport());if(esock!=INVALID_SOCKET&&eusock!=INVALID_SOCKET)return true;LOG("directplay: port %u is in use by another game; players cannot find this session",enumport());return false;}
// ends the session; `keep` leaves the ports and connections open, as a lobby bridge holds on to the connection it answered a search on
static void reset(bool keep){if(open_&&!lost&&sysid){u32 id=sysid;for(int i=0;i<npl;i++)if(pl[i].local&&pl[i].id!=id){W w=mk(C_DELETE);w4(&w,0);w4(&w,pl[i].id);w4(&w,0);w4(&w,0);w4(&w,0);toall(&w,0);free(w.p);}W w=mk(C_DELETE);w4(&w,0);w4(&w,id);w4(&w,0);w4(&w,0);w4(&w,0);toall(&w,0);free(w.p);}
    if(!keep)for(int i=0;i<160;i++)if(cn[i].used){if(cn[i].out&&cn[i].nq){cn[i].last=true;cn[i].t0=now_ms();}else cfree(&cn[i]);}
    if(!keep){Sock*ls[4]={&lsock,&esock,&usock,&eusock};for(int i=0;i<4;i++){if(*ls[i]!=INVALID_SOCKET)closesock(*ls[i]);*ls[i]=INVALID_SOCKET;}}for(int i=0;i<npl;i++){free(pl[i].data);free(pl[i].ldata);}npl=0;while(qhead){Qm*q=qhead;qhead=q->next;free(q);}qtail=0;qcount=0;memset(joining,0,sizeof joining);memset(resv,0,sizeof resv);sysid=hostid=madelocal=0;reqwait=0;jstate=0;open_=host=lost=false;lobbystate();}
static void shut(void){reset(false);}
// asks the host for a player id; called without the net lock
static u32 askid(bool sys,u32*id){LK();reqwait=1;reqres=0;W w=mk(C_REQID);w4(&w,sys?1:0);tcp(hostad,&w,false);free(w.p);UL();u32 t=now_ms();while(reqwait&&now_ms()-t<10000&&!lost&&joinres>=0){gil_unlock();SDL_Delay(5);gil_lock();}if(reqwait){reqwait=0;return DPERR(joinres<0||lost?E_NOCONN:E_TIMEOUT);}*id=reqid;return reqres;}
static void lobbystate(void){if(!g_lobby)return;static int was=-1;int now=!open_?0:(cur.flags&0x20)?2:1;if(now!=was){was=now;shm_note("session",now==0?"none":now==1?"open":"closed");}}

// ---- guest interface
static const u8 TCPIP[16]={0xE0,0x5E,0xE9,0x36,0x77,0x85,0xcf,0x11,0x96,0x0c,0x00,0x80,0xc7,0x53,0x4e,0x82};
static const u8 G_TOTAL[16]={0x60,0xf5,0x18,0x13,0x2c,0x91,0xd0,0x11,0x9d,0xaa,0x00,0xa0,0xc9,0x0a,0x43,0xcb},G_SP[16]={0xc0,0x16,0xd9,0x07,0xaf,0xe0,0xcf,0x11,0x9c,0x4e,0x00,0xa0,0xc9,0x05,0x42,0x5e},G_INET[16]={0xa0,0x4d,0xa5,0xc4,0xaf,0xe0,0xcf,0x11,0x9c,0x4e,0x00,0xa0,0xc9,0x05,0x42,0x5e};
#define NN(...) (const char*const[]){__VA_ARGS__}
static u32 vt_dp,vt_l;static u32 mkdp(void){start();if(!vt_dp)vt_dp=hle_vtable("DP",NN("QueryInterface","AddRef","Release","AddPlayerToGroup","Close","CreateGroup","CreatePlayer","DeletePlayerFromGroup","DestroyGroup","DestroyPlayer","EnumGroupPlayers","EnumGroups","EnumPlayers","EnumSessions","GetCaps","GetGroupData","GetGroupName","GetMessageCount","GetPlayerAddress","GetPlayerCaps","GetPlayerData","GetPlayerName","GetSessionDesc","Initialize","Open","Receive","Send","SetGroupData","SetGroupName","SetPlayerData","SetPlayerName","SetSessionDesc","AddGroupToGroup","CreateGroupInGroup","DeleteGroupFromGroup","EnumConnections","EnumGroupsInGroup","GetGroupConnectionSettings","InitializeConnection","SecureOpen","SendChatMessage","SetGroupConnectionSettings","StartSession","GetGroupFlags","GetGroupParent","GetPlayerAccount","GetPlayerFlags"),0,47);return com_new(vt_dp,0);}
static u32 dpcreate(CPU*c){P32(A(1),mkdp());return 0;}
static u32 dplcreate(CPU*c){if(!vt_l)vt_l=hle_vtable("DPL",NN("QueryInterface","AddRef","Release","Connect","CreateAddress","EnumAddress","EnumAddressTypes","EnumLocalApplications","GetConnectionSettings","ReceiveLobbyMessage","RunApplication","SendLobbyMessage","SetConnectionSettings","SetLobbyMessageEvent","CreateCompoundAddress"),0,15);P32(A(1),com_new(vt_l,0));return 0;}
static u32 dpenum(CPU*c){u32 cb=A(0),x=A(1),g=galloc(16),s=gstr("Internet TCP/IP Connection For DirectPlay");memcpy(G(g),TCPIP,16);call_guest(c,cb,5,g,s,6,0,x);gfree(g);gfree(s);return 0;}
__attribute__((constructor)) static void reg(void){hle_reg("DPLAYX","#1",3,dpcreate);hle_reg("DPLAYX","#2",2,dpenum);hle_reg("DPLAYX","#4",5,dplcreate);hle_reg("DPLAYX","DirectPlayCreate",3,dpcreate);hle_reg("DPLAYX","DirectPlayEnumerateA",2,dpenum);hle_reg("DPLAYX","DirectPlayEnumerate",2,dpenum);hle_reg("DPLAYX","DirectPlayLobbyCreateA",5,dplcreate);}
static u32 addr_out(u32 a,u32 ps,const W*body){W w={0};wb(&w,G_TOTAL,16);w4(&w,4);w4(&w,24+body->n);wb(&w,body->p,body->n);u32 have=ps?L32(ps):0;if(ps)P32(ps,w.n);u32 r=0;if(!a||have<w.n)r=DPERR(E_SMALL);else memcpy(G(a),w.p,w.n);free(w.p);return r;}
static void el(W*w,const u8*g,const void*d,u32 n){wb(w,g,16);w4(w,n);wb(w,d,n);}

COM(DPL,QueryInterface,3){P32(A(2),A(0));P32(A(0)+4,L32(A(0)+4)+1);return 0;} COM(DPL,AddRef,1){return 2;} COM(DPL,Release,1){return 1;}
COM(DPL,CreateAddress,7){W w={0};el(&w,G_SP,G(A(1)),16);el(&w,G(A(2)),G(A(3)),A(4));u32 r=addr_out(A(5),A(6),&w);free(w.p);return r;}
COM(DPL,CreateCompoundAddress,5){W w={0};for(u32 i=0;i<A(2);i++){u32 e=A(1)+24*i;el(&w,G(e),G(L32(e+20)),L32(e+16));}u32 r=addr_out(A(3),A(4),&w);free(w.p);return r;}
COM(DPL,EnumAddress,5){u32 cb=A(1),a=A(2),n=A(3),x=A(4);for(u32 o=0;o+20<=n;){u32 k=L32(a+o+16);if(k>n-o-20||!call_guest(c,cb,4,a+o,k,a+o+20,x))break;o+=20+k;}return 0;}
COM(DPL,EnumAddressTypes,5){u32 cb=A(1),x=A(3),g=galloc(16);memcpy(G(g),G_INET,16);call_guest(c,cb,3,g,x,0);gfree(g);return 0;}
COM(DPL,EnumLocalApplications,4){return 0;}
// The connection a lobby prepared: DPLCONNECTION, session description, player name and address in one block.
COM(DPL,GetConnectionSettings,4){if(!g_lobby)return DPERR(E_NOTLOBBIED);u32 d=A(2),ps=A(3),pn=(u32)strlen(g_lobby_player)+1;static const char sn[]="TAF Game";W ad={0},body={0};el(&body,G_SP,TCPIP,16);const char*ip=g_lobby==1?"":g_lobby_addr;el(&body,G_INET,ip,(u32)strlen(ip)+1);
    wb(&ad,G_TOTAL,16);w4(&ad,4);w4(&ad,24+body.n);wb(&ad,body.p,body.n);free(body.p);u32 n=40+80+16+((sizeof sn+pn+3)&~3u)+ad.n,have=L32(ps);P32(ps,n);if(!d||have<n){free(ad.p);return DPERR(E_SMALL);}
    memset(G(d),0,n);u32 sd=d+40,nm_=sd+80,st=nm_+16,a=d+n-ad.n;P32(d,40);P32(d+4,g_lobby==1?2:1);P32(d+8,sd);P32(d+12,nm_);memcpy(G(d+16),TCPIP,16);P32(d+32,a);P32(d+36,ad.n);
    P32(sd,80);memcpy(G(sd+8),g_lobby_guid,16);memcpy(G(sd+24),g_lobby_guid,16);P32(sd+40,10);strcpy(GS(st),sn);strcpy(GS(st+sizeof sn),g_lobby_player);P32(sd+48,st);P32(nm_,16);P32(nm_+8,st+sizeof sn);P32(nm_+12,st+sizeof sn);memcpy(G(a),ad.p,ad.n);free(ad.p);
    LOG("directplay: started from a lobby to %s as '%s'",g_lobby==1?"host":"join",g_lobby_player);return 0;}
// The game may change the session's flags and size before it connects.
COM(DPL,SetConnectionSettings,4){u32 d=A(3);if(!g_lobby)return DPERR(E_NOTLOBBIED);if(!mem_ok(d,40)||L32(d)!=40)return INVAL;u32 s=L32(d+8);if(s){if(!lob)lob=galloc(80);memcpy(G(lob),G(s),80);}return 0;}
static u32 dpopen(CPU*c,u32 d,u32 f);static u32 enumwait(CPU*c,u32 ms,bool all);
COM(DPL,Connect,4){u32 out=A(2);if(!g_lobby)return DPERR(E_NOTLOBBIED);u32 dp=mkdp();snprintf(target,sizeof target,"%s",g_lobby==1?"":g_lobby_addr);u32 d=galloc(80),s=gstr("TAF Game");if(lob)memcpy(G(d),G(lob),80);else{memset(G(d),0,80);P32(d+40,10);}P32(d,80);memcpy(G(d+24),g_lobby_guid,16);P32(d+48,s);P32(d+52,0);u32 r;
    if(g_lobby==1)r=dpopen(c,d,2);else{r=DPERR(E_NOSESS);memcpy(enumapp,g_lobby_guid,16);u32 t=now_ms();LOG("directplay: looking for the host at %s",g_lobby_addr);
        while(now_ms()-t<120000){LK();nfound=0;bool ok=netopen();UL();if(!ok)break;enumwait(c,5000,false);LK();int i;for(i=0;i<nfound&&memcmp(found[i].app,g_lobby_guid,16);i++);if(i<nfound)memcpy(G(d+8),found[i].inst,16);bool got=i<nfound;UL();if(got){r=dpopen(c,d,1);if(r!=DPERR(E_TIMEOUT)&&r!=DPERR(E_NOCONN)&&r!=DPERR(E_NONEW))break;/* no new players: the host has not opened its battle room yet */gil_unlock();SDL_Delay(500);gil_lock();}}}
    gfree(d);gfree(s);if(!r)P32(out,dp);else {// the game cannot go on without its session; end with a plain reason that the launcher passes on as a failure
        LOG("directplay: %s (%08x)",r==DPERR(E_NONEW)?"the host does not let new players in":r==DPERR(E_PASSWORD)?"the host wants a password":g_lobby==1?"could not open the game":"the host was not found or did not answer",r);fflush(0);_Exit(1);}return r;}
COM(DPL,ReceiveLobbyMessage,6){return DPERR(E_NOMSG);} COM(DPL,SendLobbyMessage,5){return DPERR(E_NOTLOBBIED);} COM(DPL,SetLobbyMessageEvent,4){return DPERR(E_NOTLOBBIED);} COM(DPL,RunApplication,5){return DPERR(E_NOTLOBBIED);}

COM(DP,QueryInterface,3){P32(A(2),A(0));P32(A(0)+4,L32(A(0)+4)+1);return 0;} COM(DP,AddRef,1){u32 r=L32(A(0)+4)+1;P32(A(0)+4,r);return r;}
COM(DP,Release,1){u32 r=L32(A(0)+4);if(r)P32(A(0)+4,--r);if(!r){LK();shut();UL();}return r;} COM(DP,Close,1){LK();shut();UL();return 0;}
COM(DP,EnumConnections,5){u32 cb=A(2),x=A(3);W w={0};el(&w,G_SP,TCPIP,16);u32 n=24+w.n,a=galloc(n+64),ps=galloc(4);P32(ps,n);addr_out(a,ps,&w);free(w.p);u32 g=galloc(16),nm_=galloc(16),s=gstr("Internet TCP/IP Connection For DirectPlay");memcpy(G(g),TCPIP,16);P32(nm_,16);P32(nm_+8,s);P32(nm_+12,0);call_guest(c,cb,6,g,a,n,nm_,1,x);gfree(a);gfree(ps);gfree(g);gfree(nm_);gfree(s);return 0;}
COM(DP,InitializeConnection,3){u32 a=A(1);start();const char*e=getenv("TA_DP_HOST");snprintf(target,sizeof target,"%s",e?e:"");u32 n=mem_ok(a,24)?L32(a+20):0;if(n>4096||memcmp(G(a),G_TOTAL,16))return 0;
    for(u32 o=24;o+20<=n;){u32 k=L32(a+o+16);if(k>n-o-20)break;if(!memcmp(G(a+o),TCPIP,16)){}if(!memcmp(G(a+o),G_SP,16)&&k==16&&memcmp(G(a+o+20),TCPIP,16))return DPERR(250);if(!memcmp(G(a+o),G_INET,16)&&k&&!e)snprintf(target,sizeof target,"%.*s",(int)(k<127?k:127),GS(a+o+20));o+=20+k;}
    LOG("directplay: TCP/IP%s%s",target[0]?" to ":"",target);return 0;}
static void descout(u32 d,Sess*s,u32 str){memset(G(d),0,80);P32(d,80);P32(d+4,s->flags);memcpy(G(d+8),s->inst,16);memcpy(G(d+24),s->app,16);P32(d+40,s->max);P32(d+44,s->cur);strcpy(GS(str),s->name);P32(d+48,str);for(u32 i=0;i<4;i++)P32(d+64+4*i,s->user[i]);}
static u32 enumwait(CPU*c,u32 to,bool all){u32 t=now_ms();LK();enumuntil=t+to;lastq=t-5000;UL();while(now_ms()-t<to){gil_unlock();SDL_Delay(10);gil_lock();win_pump(c);LK();bool any=nfound>0&&now_ms()-t>(all?300u:0u);UL();if(any)break;}return 0;}
COM(DP,EnumSessions,6){u32 d=A(1),to=A(2),cb=A(3),x=A(4),f=A(5);if(open_)return DPERR(20);if(f&0x20){enumuntil=now_ms();return 0;}u8 app[16];memcpy(app,G(d+24),16);static const u8 z[16];if(!to)to=1500;
    LK();if(!netopen()){UL();return DPERR(E_NOCONN);}memcpy(enumapp,app,16);if(f&0x10)enumuntil=now_ms()+60000;else nfound=0;UL();if(!(f&0x10))enumwait(c,to,true);
    static Sess l[64];LK();int n=0;for(int i=0;i<nfound;i++)if(now_ms()-found[i].seen<5000&&(!memcmp(app,z,16)||!memcmp(app,found[i].app,16))&&((f&2)||(!(found[i].flags&0x21)&&(!found[i].max||found[i].cur<found[i].max))))l[n++]=found[i];UL();
    u32 g=galloc(80),s=galloc(128),pt=galloc(4);P32(pt,to);bool go=true;for(int i=0;i<n&&go;i++){descout(g,&l[i],s);go=call_guest(c,cb,4,g,pt,0,x)!=0;}if(go)call_guest(c,cb,4,0,pt,1,x);gfree(g);gfree(s);gfree(pt);return 0;}
static u32 dpopen(CPU*c,u32 d,u32 f){if(open_)return DPERR(20);if(f&2){LK();shut();memset(&cur,0,sizeof cur);cur.flags=L32(d+4);memcpy(cur.app,G(d+24),16);cur.max=L32(d+40);if(L32(d+48))snprintf(cur.name,128,"%s",GS(L32(d+48)));if(L32(d+52))snprintf(cur.pass,64,"%s",GS(L32(d+52)));for(u32 i=0;i<4;i++)cur.user[i]=L32(d+64+4*i);
        u64 r=SDL_GetPerformanceCounter()^((u64)now_ms()<<40);for(int i=0;i<16;i++){r=r*6364136223846793005ull+1442695040888963407ull;cur.inst[i]=(u8)(r>>56);}if(g_lobby==1)memcpy(cur.inst,g_lobby_guid,16);/* lobby launchers tell joiners to look for exactly this one */cur.res=(u32)((r*6364136223846793005ull+1442695040888963407ull)>>32)|0x100000;
        cur.res=(cur.res&~0xC000u)|0x4000; // TA's recorder reads the player info message 6 bytes too long and goes on at the second byte of a player number: 40-7f is no message code, 08 would be "loading started"
        if(!netopen()){UL();return DPERR(E_NOCREATE);}enumopen();nextpeer=nextplayer=0;open_=host=true;joinres=1;Player*p=padd(newid(),true,"","",0,0,7);p->sys=sysid=hostid=p->id;memcpy(G(d+8),cur.inst,16);lobbystate();UL();LOG("directplay: hosting '%s' on ports %u and %u",cur.name,lport,uport);return 0;}
    if(!(f&1))return INVAL;LK();enumuntil=now_ms();int i;for(i=0;i<nfound&&memcmp(found[i].inst,G(d+8),16);i++);if(i==nfound){UL();return DPERR(E_NOSESS);}Sess s=found[i];reset(true);cur=s;cur.pass[0]=0;if(L32(d+52))snprintf(cur.pass,64,"%s",GS(L32(d+52)));if(!netopen()){UL();return DPERR(E_NOCONN);}
    hostad.ip=s.ip;hostad.port=s.port;open_=true;host=false;joinres=0;jstate=1;UL();u32 id=0,r=askid(true,&id);
    if(!r){LK();Player*p=padd(id,true,"","",0,0,5);if(p){p->sys=sysid=id;W w=mkplayer(C_FWDREQ,p);put4(&w,28+16,w.n-20);wwide(&w,cur.pass);w4(&w,cur.res);/* the spec says a tick count, but Microsoft's host turns away anything but the session's own number */jstate=2;tcp(hostad,&w,false);free(w.p);}UL();
        u32 t=now_ms();while(!joinres&&now_ms()-t<20000){gil_unlock();SDL_Delay(5);gil_lock();}if(joinres!=1)r=DPERR(joinres?(u32)-joinres:E_TIMEOUT);}
    if(r){LOG("directplay: could not join, %08x",r);LK();shut();UL();return r;}lobbystate();LOG("directplay: joined '%s' at %s:%u, %u players",cur.name,inet_ntoa(hostad.ip),hostad.port,cur.cur);return 0;}
COM(DP,Open,3){return dpopen(c,A(1),A(2));}
COM(DP,SecureOpen,5){return m_DP_Open(c);}
COM(DP,CreatePlayer,7){u32 out=A(1),nmp=A(2);if(!open_)return DPERR(E_NOCONN);u32 id;if(host){LK();bool no=(cur.flags&1)||(cur.max&&cur.cur>=cur.max);id=newid();UL();if(no)return DPERR(E_NONEW);}else{u32 r=askid(false,&id);if(r)return r;}
    LK();Player*p=padd(id,true,nmp&&L32(nmp+8)?GS(L32(nmp+8)):"",nmp&&L32(nmp+12)?GS(L32(nmp+12)):"",A(5)?G(A(4)):0,A(4)?A(5):0,A(6)&0x300);if(!p){UL();return DPERR(60);}p->sys=sysid;p->ev=A(3);madelocal=now_ms()|1;sysmsg(3,p,id);W w=mkplayer(C_CREATE,p);w2(&w,0);w4(&w,0);toall(&w,0);free(w.p);UL();P32(out,id);LOG("directplay: created player %x '%s'",id,p->sn);return 0;}
COM(DP,DestroyPlayer,2){LK();Player*p=pfind(A(1));if(!p||(p->flags&1)||(!p->local&&!host)){UL();return DPERR(E_BADPLAYER);}W w=mk(C_DELETE);w4(&w,0);w4(&w,A(1));w4(&w,0);w4(&w,0);w4(&w,0);toall(&w,0);free(w.p);pdel(A(1));UL();return 0;}
COM(DP,EnumPlayers,5){u32 cb=A(2),x=A(3),f=A(4);static Player l[256];LK();int n=npl;memcpy(l,pl,sizeof(Player)*(size_t)n);UL();u32 d=galloc(16),s=galloc(64),q=galloc(64);/* newest first, as DirectPlay does: the game takes the first entry to be itself */
    for(int i=n-1;i>=0;i--){if(l[i].flags&1)continue;if((f&8)&&!l[i].local)continue;if((f&0x10)&&l[i].local)continue;P32(d,16);P32(d+8,s);P32(d+12,q);strcpy(GS(s),l[i].sn);strcpy(GS(q),l[i].ln);if(!call_guest(c,cb,5,l[i].id,1,d,l[i].flags|(l[i].local?8:0),x))break;}gfree(d);gfree(s);gfree(q);return 0;}
static void caps(u32 p){u32 n=L32(p);if(n>40||n<4)n=40;u32 v[10]={n,0x40|0x80|(host?2u:0),65479,0,65536,100000,50,65536,0,2000};memcpy(G(p),v,n);}
COM(DP,GetCaps,3){caps(A(1));return 0;} COM(DP,GetPlayerCaps,4){if(!pfind(A(1)))return DPERR(E_BADPLAYER);caps(A(2));return 0;}
static u32 blob(u32 d,u32 ps,const void*s,u32 n){u32 have=L32(ps);P32(ps,n);if(!d||have<n)return DPERR(E_SMALL);if(n)memcpy(G(d),s,n);return 0;}
COM(DP,GetPlayerData,5){LK();Player*p=pfind(A(1));u32 r=!p?DPERR(E_BADPLAYER):(A(4)&1)?blob(A(2),A(3),p->ldata,p->nl):blob(A(2),A(3),p->data,p->nd);UL();return r;}
COM(DP,SetPlayerData,5){LK();Player*p=pfind(A(1));if(!p||!p->local){UL();return DPERR(E_BADPLAYER);}u32 n=A(2)?A(3):0;bool lo=A(4)&1;u8**q=lo?&p->ldata:&p->data;*q=realloc(*q,n+1);if(n)memcpy(*q,G(A(2)),n);if(lo)p->nl=n;else{p->nd=n;W w=mk(C_PDATA);w4(&w,0);w4(&w,p->id);w4(&w,n);w4(&w,24);wb(&w,p->data,n);toall(&w,0);free(w.p);}UL();return 0;}
COM(DP,GetPlayerName,4){LK();Player*p=pfind(A(1));if(!p){UL();return DPERR(E_BADPLAYER);}u32 a=(u32)strlen(p->sn)+1,b=(u32)strlen(p->ln)+1,n=16+a+b,d=A(2),h=L32(A(3));P32(A(3),n);u32 r=0;if(!d||h<n)r=DPERR(E_SMALL);else{P32(d,16);P32(d+4,0);P32(d+8,d+16);P32(d+12,d+16+a);memcpy(G(d+16),p->sn,a);memcpy(G(d+16+a),p->ln,b);}UL();return r;}
COM(DP,SetPlayerName,4){LK();Player*p=pfind(A(1));u32 n=A(2);if(!p||!p->local){UL();return DPERR(E_BADPLAYER);}snprintf(p->sn,64,"%s",n&&L32(n+8)?GS(L32(n+8)):"");snprintf(p->ln,64,"%s",n&&L32(n+12)?GS(L32(n+12)):"");u32 a=wlen(p->sn),b=wlen(p->ln);W w=mk(C_PNAME);w4(&w,0);w4(&w,p->id);w4(&w,a?24:0);w4(&w,b?24+a:0);if(a)wwide(&w,p->sn);if(b)wwide(&w,p->ln);toall(&w,0);free(w.p);UL();return 0;}
COM(DP,GetPlayerAddress,4){LK();Player*p=pfind(A(1));if(!p&&A(1)){UL();return DPERR(E_BADPLAYER);}struct in_addr ip={htonl(INADDR_LOOPBACK)};if(p&&!p->local)ip=p->t.ip;UL();char s[32];snprintf(s,32,"%s",inet_ntoa(ip));W w={0};el(&w,G_SP,TCPIP,16);el(&w,G_INET,s,(u32)strlen(s)+1);u32 r=addr_out(A(2),A(3),&w);free(w.p);return r;}
COM(DP,GetPlayerFlags,3){Player*p=pfind(A(1));if(!p)return DPERR(E_BADPLAYER);P32(A(2),p->flags|(p->local?8:0));return 0;}
COM(DP,GetSessionDesc,3){if(!open_)return DPERR(E_NOCONN);u32 a=(u32)strlen(cur.name)+1,b=(u32)strlen(cur.pass)+1,n=80+a+b,d=A(1),h=L32(A(2));P32(A(2),n);if(!d||h<n)return DPERR(E_SMALL);LK();descout(d,&cur,d+80);if(cur.pass[0]){strcpy(GS(d+80+a),cur.pass);P32(d+52,d+80+a);}UL();return 0;}
COM(DP,SetSessionDesc,3){u32 d=A(1);if(!open_)return DPERR(E_NOCONN);if(!host)return DPERR(10);LK();cur.flags=L32(d+4);cur.max=L32(d+40);if(L32(d+48))snprintf(cur.name,128,"%s",GS(L32(d+48)));if(L32(d+52))snprintf(cur.pass,64,"%s",GS(L32(d+52)));for(u32 i=0;i<4;i++)cur.user[i]=L32(d+64+4*i);u32 a=wlen(cur.name),b=wlen(cur.pass);W w=mk(C_SDESC);w4(&w,0);w4(&w,a?100:0);w4(&w,b?100+a:0);wdesc(&w,&cur);if(a)wwide(&w,cur.name);if(b)wwide(&w,cur.pass);toall(&w,0);free(w.p);sysmsg(0x104,0,0);lobbystate();UL();return 0;}
COM(DP,Send,6){u32 from=A(1),to=A(2),d=A(4),n=A(5);if(g_verbose>1)LOG("dp send at %u %x>%x f%x n%u: %02x %02x %02x %02x",now_ms(),from,to,A(3),n,R8(g_mem,d),R8(g_mem,d+1),R8(g_mem,d+2),R8(g_mem,d+3));if(!open_)return DPERR(E_NOCONN);if(n>65479)return DPERR(E_BIG);LK();Player*f=pfind(from),*t=to?pfind(to):0;if(!f||!f->local||(to&&!t)){UL();return DPERR(E_BADPLAYER);}deliver(from,to,G(d),n);
    if(!to||!t->local){bool sure=A(3)&1;W w={0};struct in_addr z={0};if(sure){w4(&w,0);wad(&w,z,lport);}w4(&w,from);w4(&w,to);wb(&w,G(d),n);
        if(to){if(sure)tcp(t->t,&w,false);else udp1(t->u,w.p,w.n);}else for(int i=0;i<npl;i++){Player*p=&pl[i];if(p->local||!(p->flags&1))continue;bool has=false;for(int k=0;k<npl&&!has;k++)has=pl[k].sys==p->id&&pl[k].id!=p->id;if(!has)continue;if(sure)tcp(p->t,&w,false);else udp1(p->u,w.p,w.n);}free(w.p);}UL();return 0;}
COM(DP,Receive,6){u32 pf=A(1),pt=A(2),f=A(3),d=A(4),ps=A(5);if(!open_)return DPERR(E_NOCONN);LK();Qm*prev=0,*q=qhead;for(;q;prev=q,q=q->next){if((f&2)&&q->to!=L32(pt))continue;if((f&4)&&q->from!=L32(pf))continue;break;}if(!q){UL();return DPERR(E_NOMSG);}
    if(pf)P32(pf,q->from);if(pt)P32(pt,q->to);u32 h=L32(ps);P32(ps,q->n);if(!d||h<q->n){UL();return DPERR(E_SMALL);}if(g_verbose>1)LOG("dp recv %x>%x n%u: %02x %02x %02x %02x",q->from,q->to,q->n,q->d[0],q->d[1],q->d[2],q->d[3]);memcpy(G(d),q->d,q->n);if(!q->from)fixup(d,q->n);if(!(f&8)){if(prev)prev->next=q->next;else qhead=q->next;if(qtail==q)qtail=prev;free(q);qcount--;}UL();return 0;}
COM(DP,GetMessageCount,3){u32 n=0;LK();for(Qm*q=qhead;q;q=q->next)if(!A(1)||q->to==A(1))n++;UL();P32(A(2),n);return 0;}
COM(DP,Initialize,2){return DPERR(5);} COM(DP,EnumGroups,5){return 0;}
