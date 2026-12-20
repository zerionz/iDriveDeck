#define main worker_main
#include "../src/boostdeck_most.c"
#undef main
#include <assert.h>
static struct most_link *pending;
static unsigned sends;
static int fake_send(struct most_msg *request) {
    unsigned char bytes[]={0xf0,0x63,0x71,1,0x0f,0x0b,0x12,0,5,0x62,0x58,0x6f,0x09,0xc4};
    struct most_msg response=*request;
    assert(request->dev==0xffff && request->fb==6 && request->inst==0xf0);
    assert(request->func==0x50 && request->op==0 && request->len==12);
    assert(request->data[9]==0x22 && request->data[10]==0x58 && request->data[11]==0x6f);
    response.op=0x0c;response.data=bytes;response.len=sizeof bytes;
    sends++;receive(&response,pending);return 0;
}
int main(void) {
    assert(measurement_channel(0)==-1 && measurement_channel(8)==-1);
    assert(measurement_channel(1)==BD_BOOST && measurement_channel(2)==BD_AFR);
    assert(measurement_channel(3)==BD_TIMING && measurement_channel(4)==BD_IAT);
    assert(measurement_channel(5)==BD_RAIL && measurement_channel(6)==BD_OIL);
    assert(measurement_channel(7)==BD_COOLANT);
    unsigned char out[12],req[]={0x22,0x58,0x6f};
    const unsigned char expected[]={0x63,0xf0,0x31,1,0x0f,0x0b,0x12,0,3,0x22,0x58,0x6f};
    struct most_link link;
    struct most_msg msg;
    unsigned char response[]={0xf0,0x63,0x71,1,0x0f,0x0b,0x12,0,5,0x62,0x58,0x6f,0x09,0xc4};
    memset(&link,0,sizeof link);memcpy(link.request,req,3);link.n=3;
    assert(make_frame(req,3,out)==12 && !memcmp(out,expected,12));
    for (unsigned service=0;service<256;service++) {
        req[0]=(unsigned char)service;
        assert(allowed(req,3)==(service==0x22));
    }
    req[0]=0x22;req[1]=0xf1;req[2]=0x90;assert(!allowed(req,3));
    assert(!allowed(req,2));assert(!allowed(req,4));
    memset(&msg,0,sizeof msg);msg.fb=6;msg.inst=0xf0;msg.func=0x50;msg.op=0x0c;
    msg.data=response;msg.len=sizeof response;
    receive(&msg,&link);assert(link.result==1 && link.length==5);
    double value=0;assert(bd_decode_did(0x586f,link.reply+3,2,&value) && value==2.5);
    link.result=0;response[6]=0x18;receive(&msg,&link);assert(link.result==0);
    response[6]=0x12;response[11]=0x70;receive(&msg,&link);assert(link.result==0);
    response[11]=0x6f;response[8]=6;receive(&msg,&link);assert(link.result==0);
    response[8]=5;msg.op=0x0f;receive(&msg,&link);assert(link.result==0);
    msg.op=0x0c;link.n=0;receive(&msg,&link);assert(link.result==0);
    pending=&link;link.api.send=fake_send;
    assert(read_value(&link,0x586f,&value)==1 && value==2.5 && sends==1);
    assert(read_value(&link,0xf190,&value)==0 && sends==1);
    assert(snapshot_idle("OK SNAPSHOT\nPOLLING=1\nPAGE=-1\nMOST_CONNECTED=0\n"));
    assert(!snapshot_idle("OK SNAPSHOT\nPAGE=0\nMOST_CONNECTED=1\n"));
    assert(!snapshot_idle("OK SNAPSHOT\nPAGE=-1\nMOST_CONNECTED=1\n"));
    assert(!snapshot_idle("OK SNAPSHOT\nPAGE=-1\n"));
    assert(!snapshot_idle("ERR\nPAGE=-1\nMOST_CONNECTED=0\n"));
    puts("MOST: fixed read whitelist, framing, length/source/service/DID correlation passed");
    return 0;
}
