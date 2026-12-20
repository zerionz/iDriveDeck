/* Read-only EntryNav2 MOST gauge worker. No generic UDS forwarding or ECU controls.
 * Framing reference: cerary/MINI-EntryNav2-MINIStats (PolyForm Noncommercial 1.0.0).
 * This implementation uses only the documented wire format and vmost ABI; it does
 * not incorporate that project's source. Existing gauge decoding remains upstream.
 */
#define _POSIX_C_SOURCE 200809L
#include "gauge_core.h"
#include "diagnostic_lease.h"
#include <dlfcn.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/un.h>

/* EntryNav2 ABI; no proprietary headers or libraries are distributed. */
struct most_msg {
    uint16_t dev; uint8_t fb, inst; uint16_t func, pad;
    uint32_t op; uint16_t len, pad2; unsigned char *data; uint32_t reserved;
};
#if defined(__arm__)
typedef char most_abi_size[(sizeof(struct most_msg)==24) ? 1 : -1];
#endif
struct most_api {
    void *library, *base, *dlt;
    int (*connect)(void (*)(const struct most_msg *,void *),void *,uint8_t);
    int (*disconnect)(void);
    int (*fd_get)(int *);
    int (*process)(void);
    int (*reg)(uint8_t,uint8_t);
    int (*unreg)(uint8_t,uint8_t);
    int (*send)(struct most_msg *);
};
struct most_link {
    struct most_api api;
    int connected, registered, fd, result;
    unsigned char request[3], reply[64];
    unsigned n, length;
};
static volatile sig_atomic_t active=1;
static void stop(int sig) { (void)sig; active=0; }
static const unsigned dids[]={0x4201,0x4205,0x5889,0x4a49,0x580f,0x56d7,0x586f,0x4300};
static int measurement_channel(unsigned index) {
    static const int channels[]={-1,BD_BOOST,BD_AFR,BD_TIMING,BD_IAT,BD_RAIL,BD_OIL,BD_COOLANT};
    return index<sizeof channels/sizeof channels[0] ? channels[index] : -1;
}
/* DME only, fixed measurement identifiers. No session, write, clear or memory requests. */
static int allowed(const unsigned char *request,unsigned n) {
    unsigned i;
    if (n!=3 || request[0]!=0x22) return 0;
    for (i=0;i<sizeof dids/sizeof dids[0];++i)
        if ((((unsigned)request[1]<<8)|request[2])==dids[i]) return 1;
    return 0;
}
static unsigned make_frame(const unsigned char *request,unsigned n,unsigned char out[12]) {
    static const unsigned char prefix[]={0x63,0xf0,0x31,1,0x0f,0x0b,0x12,0,3};
    if (!allowed(request,n)) return 0;
    memcpy(out,prefix,sizeof prefix); memcpy(out+9,request,3); return 12;
}
static void receive(const struct most_msg *m,void *user) {
    struct most_link *link=user;
    const unsigned char *p;
    unsigned size;
    if (!link->n || !m || m->fb!=6 || m->inst!=0xf0 || m->func!=0x50 ||
        m->op!=0x0c || !m->data || m->len<9) return;
    p=m->data;
    if (p[0]!=0xf0 || p[1]!=0x63 || p[2]!=0x71 || p[3]!=1 ||
        p[4]!=0x0f || p[5]!=0x0b || p[6]!=0x12) return;
    size=((unsigned)p[7]<<8)|p[8];
    if (size!=m->len-9u || size<3 || size>sizeof link->reply) return;
    p+=9;
    if (size==3 && p[0]==0x7f && p[1]==link->request[0]) {
        if (p[2]!=0x78) link->result=-2;
        return;
    }
    if (p[0]!=0x62 || p[1]!=link->request[1] || p[2]!=link->request[2]) return;
    memcpy(link->reply,p,size);link->length=size;link->result=1;
}
static void close_link(struct most_link *link) {
    if (link->registered) link->api.unreg(6,0xf0);
    if (link->connected) link->api.disconnect();
    if (link->api.library) dlclose(link->api.library);
    if (link->api.base) dlclose(link->api.base);
    if (link->api.dlt) dlclose(link->api.dlt);
    memset(link,0,sizeof *link);link->fd=-1;
}
static int load_api(struct most_link *link) {
    memset(link,0,sizeof *link);link->fd=-1;
    // libvmost uses DLT without declaring a DT_NEEDED edge on this firmware.
    link->api.dlt=dlopen("/usr/lib/libdlt.so.2",RTLD_NOW|RTLD_GLOBAL);
    if (!link->api.dlt) {fprintf(stderr,"DLT load: %s\n",dlerror());return 0;}
    link->api.base=dlopen("/usr/local/lib/libvmost.so.1",RTLD_NOW|RTLD_GLOBAL);
    if (!link->api.base) {fprintf(stderr,"MOST base load: %s\n",dlerror());close_link(link);return 0;}
    link->api.library=dlopen("/usr/local/lib/libvmostclient.so.1",RTLD_NOW|RTLD_LOCAL);
    if (!link->api.library) {fprintf(stderr,"MOST client load: %s\n",dlerror());close_link(link);return 0;}
#define LOAD(field,symbol) do { *(void **)(&link->api.field)=dlsym(link->api.library,symbol); if (!link->api.field) {fprintf(stderr,"MOST symbol unavailable: %s\n",symbol);goto fail;} } while (0)
    LOAD(connect,"vmostConnect");LOAD(disconnect,"vmostDisconnect");
    LOAD(fd_get,"vmostFileDescriptorGet");LOAD(process,"vmostProcessMessages");
    LOAD(reg,"vmostFblockShadowRegister");LOAD(unreg,"vmostFblockShadowDeregister");
    LOAD(send,"vmostMostMsgSend");
#undef LOAD
    return 1;
fail:
    close_link(link);return 0;
}
static int open_link(struct most_link *link) {
    if (!load_api(link)) return 0;
    if (link->api.connect(receive,link,0)!=0) goto fail;
    link->connected=1;
    if (link->api.fd_get(&link->fd)!=0 || link->fd<0) goto fail;
    if (link->api.reg(6,0xf0)!=0) goto fail;
    link->registered=1;return 1;
fail:
    close_link(link);return 0;
}
static int read_value(struct most_link *link,unsigned did,double *value) {
    unsigned char frame[12];
    struct most_msg msg;
    uint64_t deadline=bd_mono_ms()+400;
    link->request[0]=0x22;link->request[1]=(unsigned char)(did>>8);link->request[2]=(unsigned char)did;
    link->n=3;link->result=0;link->length=0;
    if (!make_frame(link->request,link->n,frame)) { link->n=0;return 0; }
    memset(&msg,0,sizeof msg);msg.dev=0xffff;msg.fb=6;msg.inst=0xf0;msg.func=0x50;
    msg.op=0; /* EntryNav2 diagnostic tunnel uses SET, not MOST START. */msg.len=sizeof frame;msg.data=frame;
    if (link->api.send(&msg)!=0) {link->n=0;return -1;}
    while (active && !link->result) {
        struct pollfd p;
        uint64_t now=bd_mono_ms();
        int rc;
        if (now>=deadline) break;
        p.fd=link->fd;p.events=POLLIN;p.revents=0;
        rc=poll(&p,1,(int)(deadline-now));
        if (rc<0 && errno==EINTR) continue;
        if (rc<0 || (p.revents&(POLLERR|POLLHUP|POLLNVAL))) {link->n=0;return -1;}
        if (rc>0 && (p.revents&POLLIN) && link->api.process()!=0) {link->n=0;return -1;}
    }
    link->n=0;
    if (!link->result) return -1; /* never reuse a timed-out session */
    if (link->result<0) return 0;
    return bd_decode_did(did,link->reply+3,link->length-3,value);
}
/* MINIStats uses the same vendor connection without iDriveDeck's lease.
 * Read its status only; pause rather than compete with a foreground scan/clear. */
static int snapshot_idle(const char *text) {
    return !strncmp(text,"OK SNAPSHOT\n",12) &&
           strstr(text,"\nPAGE=-1\n") && strstr(text,"\nMOST_CONNECTED=0\n");
}
static int other_most_busy(void) {
    struct sockaddr_un address;
    struct pollfd p;
    char text[1024];
    int fd=socket(AF_UNIX,SOCK_STREAM,0),error=0,rc;
    socklen_t size=sizeof error;
    ssize_t n;
    if (fd<0) return 1;
    memset(&address,0,sizeof address);address.sun_family=AF_UNIX;
    strcpy(address.sun_path,"/tmp/mini_stats.sock");
    if (fcntl(fd,F_SETFL,O_NONBLOCK)<0) {close(fd);return 1;}
    rc=connect(fd,(struct sockaddr *)&address,sizeof address);
    if (rc<0 && errno!=EINPROGRESS) {
        int absent=errno==ENOENT || errno==ECONNREFUSED;
        close(fd);return !absent;
    }
    p.fd=fd;p.events=POLLOUT;p.revents=0;
    if (poll(&p,1,100)<=0 || getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size) || error) {
        close(fd);return 1;
    }
    if (send(fd,"GET_SNAPSHOT\n",13,0)!=13) {close(fd);return 1;}
    p.events=POLLIN;p.revents=0;
    if (poll(&p,1,100)<=0) {close(fd);return 1;}
    n=recv(fd,text,sizeof text-1,0);close(fd);
    if (n<=0) return 1;
    text[n]=0;return !snapshot_idle(text);
}
int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--check-libs")) {
        struct most_link link;
        if (!load_api(&link)) return 1;
        close_link(&link);return 0;
    }
    unsigned cycles=0,count=0,i;
    int trace=0;
    pid_t parent=getppid();
    int udp,session=0;
    struct sockaddr_in dest;
    for (i=1;i<(unsigned)argc;++i) {
        if (!strcmp(argv[i],"--session")) session=1;
        else if (!strcmp(argv[i],"--trace")) trace=1;
        else if (!strcmp(argv[i],"--cycles") && i+1<(unsigned)argc) {
            char *end;unsigned long x=strtoul(argv[++i],&end,10);
            if (!*argv[i] || *end || !x || x>1000) return 2;
            cycles=(unsigned)x;
        } else return 2;
    }
    if (session && parent<=1) return 2;
    signal(SIGTERM,stop);signal(SIGINT,stop);signal(SIGPIPE,SIG_IGN);
    udp=socket(AF_INET,SOCK_DGRAM,0);if (udp<0) return 1;
    memset(&dest,0,sizeof dest);dest.sin_family=AF_INET;dest.sin_port=htons(BD_UDP_PORT);
    dest.sin_addr.s_addr=htonl(0x7f000001u);
    while (active && (!session || getppid()==parent) && (!cycles || count<cycles)) {
        struct most_link link;
        bd_frame f;
        char packet[BD_MAX_PACKET];
        double ambient=0;
        int ambient_ok=0,lock=-1,n;
        uint64_t stamps[BD_COUNT]={0};
        memset(&f,0,sizeof f);f.seq=++count;
        if (!other_most_busy()) lock=reserve_gateway();
        else if (trace) fprintf(stderr,"MOST paused: MINIStats active or status unavailable\n");
        if (lock<0 && trace) fprintf(stderr,"MOST lease unavailable\n");
        alarm(6); /* Bound vendor-library connect and teardown calls. */
        if (lock>=0 && open_link(&link)) {
            for (i=0;i<sizeof dids/sizeof dids[0] && active;++i) {
                double value=0;int rc=read_value(&link,dids[i],&value);
                unsigned channel=(unsigned)measurement_channel(i);
                if (rc<0) {if (trace) fprintf(stderr,"MOST DID %04X: timeout/link failure\n",dids[i]);break;}
                if (i==0) {ambient=value;ambient_ok=rc;continue;}
                if (!rc) continue;
                if (trace) fprintf(stderr,"MOST DID %04X = %.6f\n",dids[i],value);
                if (i==1) {if (!ambient_ok) continue;value=(value-ambient)*.145037738;}
                if (i==2) value*=14.7;
                f.value[channel]=value;f.valid|=1u<<channel;stamps[channel]=bd_mono_ms();
            }
            close_link(&link);
        }
        alarm(0);
        if (lock>=0) close(lock);
        f.sent_ms=bd_mono_ms();
        for (i=0;i<BD_COUNT;++i) f.age_ms[i]=stamps[i]?(unsigned)(f.sent_ms-stamps[i]):999999u;
        n=bd_encode(&f,packet,sizeof packet);
        if (n>0) sendto(udp,packet,(size_t)n,0,(struct sockaddr *)&dest,sizeof dest);
        if (active && (!cycles || count<cycles)) poll(0,0,500);
    }
    close(udp);return 0;
}
