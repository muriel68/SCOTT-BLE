#include "scott_config.h"
#include <string.h>
#include <zlib.h>

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0]<<8)|p[1]); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3]; }
void scott_config_reset(scott_config_t *c) { memset(c,0,sizeof(*c)); }
bool scott_config_active(const scott_config_t *c)
{ return c->phase>=CONFIG_ID_BEFORE && c->phase<=CONFIG_DISPLAY; }
void scott_config_fail(scott_config_t *c,const char *why)
{ c->phase=CONFIG_FAILED; c->waiting=false; c->reason=why; }
static void unsupported(scott_config_t *c,const char *why)
{ c->phase=CONFIG_UNSUPPORTED; c->waiting=false; c->reason=why; }
bool scott_config_start(scott_config_t *c,uint32_t generation,uint64_t now)
{
    if (c->used || !generation || c->phase!=CONFIG_OFF) return false;
    c->used=true; c->generation=generation; c->sequence_deadline_ms=now+SCOTT_CONFIG_SEQUENCE_MS;
    c->phase=CONFIG_ID_BEFORE; return true;
}
bool scott_config_start_indexed(scott_config_t *c,uint32_t generation,uint64_t now,uint8_t slot)
{
    if(slot<1||slot>10||!scott_config_start(c,generation,now))return false;
    c->indexed_slot=slot;return true;
}
// Fixed Block05 selector only; byte offsets/count semantics audited against ten-slot capture.
static void prepare_block(scott_config_t *c)
{
    size_t offset=c->block_bytes;
    size_t remaining=(size_t)c->container_bytes+18-offset;
    uint8_t count=c->step==0?2:(uint8_t)(remaining>200?200:remaining);
    uint8_t q[]={0x42,8,0xf7,1,0x1e,(uint8_t)(offset>>8),(uint8_t)offset,5,count,c->index,0,0};
    for (size_t i=4;i<11;++i) q[11]+=q[i];
    memcpy(c->request,q,sizeof(q));
}
static const uint8_t *query(const scott_config_t *c,size_t *n)
{
    if (c->phase==CONFIG_ID_BEFORE || c->phase==CONFIG_ID_AFTER) { *n=7; return scott_identity_request; }
    if (c->phase==CONFIG_BLOCK && c->index<10 && c->step<=SCOTT_CONFIG_REQUEST_MAX) {
        *n=12; return c->request;
    }
    *n=0; return NULL;
}
const uint8_t *scott_config_request(const scott_config_t *c,size_t *n)
{
    if (c->waiting) { *n=0; return NULL; }
    return query(c,n);
}
bool scott_config_begin_request(scott_config_t *c,uint32_t generation,uint64_t now)
{
    size_t n; const uint8_t *q=scott_config_request(c,&n);
    if (!q || c->generation!=generation || now>=c->sequence_deadline_ms ||
        c->sequence_deadline_ms-now<SCOTT_RESPONSE_MS || c->requests>=SCOTT_CONFIG_REQUEST_MAX ||
        !scott_frame_valid(q,n,0x42)) {
        scott_config_fail(c,"configuration request state/budget invalid"); return false;
    }
    ++c->requests; c->received=0; c->waiting=true; c->tx_confirmed=false; c->frame_complete=false;
    c->request_started_ms=now; c->last_rx_ms=now;
    c->response_deadline_ms=now+SCOTT_RESPONSE_MS;
    memset(c->response,0,sizeof(c->response)); return true;
}
bool scott_config_confirm_tx(scott_config_t *c)
{
    if (!c->waiting || c->tx_confirmed || !scott_config_active(c)) return false;
    c->tx_confirmed=true; return true;
}
bool scott_config_receive(scott_config_t *c,const uint8_t *data,size_t n,uint32_t generation,uint64_t now)
{
    if (!n) return true;
    size_t qn; const uint8_t *q=query(c,&qn);
    size_t expected=qn==7?179:(q?(size_t)q[8]+12:0);
    if (!q || !data || !c->waiting || generation!=c->generation || now<c->request_started_ms || now<c->last_rx_ms || now>=c->response_deadline_ms ||
        c->received>expected || n>expected-c->received) {
        scott_config_fail(c,"unexpected/late/stale/oversize configuration RX"); return false;
    }
    memcpy(c->response+c->received,data,n); c->received+=n; c->last_rx_ms=now;
    if ((c->received>=1 && c->response[0]!=0x43) ||
        (c->received>=3 && (c->response[1]!=expected-5 || (uint8_t)(c->response[1]^c->response[2])!=0xff)) ||
        (c->received>=4 && c->response[3]!=1) ||
        (qn==12 && c->received>=11 && memcmp(c->response+4,q+4,7)!=0) ||
        (c->received==expected && (qn==7?!scott_identity_valid(c->response,expected):!scott_frame_valid(c->response,expected,0x43)))) {
        scott_config_fail(c,"invalid configuration frame/model/checksum/selector"); return false;
    }
    c->frame_complete=c->received==expected;
    return true;
}
static void accept(scott_config_t *c)
{
    if (c->phase==CONFIG_ID_BEFORE) {
        c->identity_slot=c->response[9];c->candidate_slot=c->indexed_slot?c->indexed_slot:c->identity_slot; c->candidate_seen=true;
        if (c->identity_slot<1 || c->identity_slot>10 || c->candidate_slot<1 || c->candidate_slot>10) { unsupported(c,"candidate slot outside captured1..10"); return; }
        c->index=(uint8_t)(c->candidate_slot-1);
        c->step=0; c->phase=CONFIG_BLOCK; prepare_block(c); return;
    }
    if (c->phase==CONFIG_ID_AFTER) {
        if (c->response[9]!=c->identity_slot) { scott_config_fail(c,"candidate slot changed during retrieval"); return; }
        c->phase=CONFIG_DECODE; return;
    }
    size_t qn; const uint8_t *q=query(c,&qn); (void)qn;
    const uint8_t *data=c->response+11;
    if (c->step==0) {
        c->reported_bytes=be16(data);
        if (c->reported_bytes<10 || c->reported_bytes>SCOTT_CONFIG_BLOCK_MAX-18) { unsupported(c,"preview outside bounded10..8174 container bytes"); return; }
        c->container_bytes=c->reported_bytes;
    } else {
        size_t count=q[8], offset=be16(q+5), total=(size_t)c->container_bytes+18;
        if (offset!=c->block_bytes || offset+count>total || total>sizeof(c->block) ||
            count!=(total-offset>200?200:total-offset)) { scott_config_fail(c,"configuration chunk assembly bounds"); return; }
        if (offset==0 && (count<24 || be16(data)!=c->reported_bytes)) { scott_config_fail(c,"wrapper/preview mismatch"); return; }
        memcpy(c->block+offset,data,count); c->block_bytes+=count;
        if (offset==0) {
            uint8_t prefix[6]; static const uint8_t key[]="ATFV6";
            for (unsigned i=0;i<6;++i) prefix[i]=data[18+i]^key[i%5];
            uint32_t xml=be32(prefix);
            if (!xml || xml>SCOTT_CONFIG_XML_MAX) { unsupported(c,"declared XML exceeds embedded64KiB cap"); return; }
            if ((prefix[4]&15)!=8 || (prefix[4]>>4)>7 || ((unsigned)prefix[4]*256+prefix[5])%31 || (prefix[5]&32)) {
                scott_config_fail(c,"unsupported/corrupt XOR-qCompress header"); return;
            }
        }
    }
    ++c->step;
    if (c->block_bytes==(size_t)c->container_bytes+18) {
        if (c->block_bytes!=(size_t)c->container_bytes+18) { scott_config_fail(c,"incomplete stored block"); return; }
        c->phase=CONFIG_ID_AFTER;
    } else prepare_block(c);
}
void scott_config_poll(scott_config_t *c,uint32_t generation,uint64_t now,bool rx_drained,bool owner_healthy)
{
    if (!scott_config_active(c)) return;
    if (generation!=c->generation || now>=c->sequence_deadline_ms) { scott_config_fail(c,"configuration generation/120s deadline invalid"); return; }
    if (!owner_healthy) { scott_config_fail(c,"owner detach/USB fault before acceptance"); return; }
    if (!c->waiting || !rx_drained) return;
    bool block=c->phase==CONFIG_BLOCK;
    bool complete=block && c->frame_complete && c->tx_confirmed;
    if (!complete && now<c->response_deadline_ms) return;
    size_t qn; const uint8_t *q=query(c,&qn);
    size_t expected=qn==7?179:(q?(size_t)q[8]+12:0);
    if (!q || !c->tx_confirmed || c->received!=expected || !scott_frame_valid(c->response,c->received,0x43) ||
        (qn==7 && !scott_identity_valid(c->response,c->received)) ||
        (qn==12 && memcmp(c->response+4,q+4,7)!=0)) {
        scott_config_fail(c,"configuration response timeout/incomplete"); return;
    }
    size_t offset=block?be16(q+5):0; uint8_t count=block?q[8]:0;
    bool chunk=block && c->step!=0;
    c->waiting=false; accept(c);
    if (c->phase==CONFIG_DECODE) c->retrieval_finished_ms=now;
    if (block && c->phase!=CONFIG_FAILED && c->phase!=CONFIG_UNSUPPORTED) {
        ++c->block_responses; c->last_offset=(uint16_t)offset; c->last_count=count;
        c->last_latency_ms=c->last_rx_ms-c->request_started_ms;
        c->last_accepted_early=now<c->response_deadline_ms;
        if (chunk) {
            if (!c->chunks || c->last_latency_ms<c->chunk_min_ms) c->chunk_min_ms=c->last_latency_ms;
            if (!c->chunks || c->last_latency_ms>c->chunk_max_ms) c->chunk_max_ms=c->last_latency_ms;
            ++c->chunks;
        }
    }
}
// Validate Unicode/XML character repertoire only. No XML syntax/schema/physical mapping inference.
static bool utf8_text(const uint8_t *s,size_t n)
{
    for (size_t i=0;i<n;) {
        uint32_t cp; unsigned more; uint8_t v=s[i++];
        if (v<0x80) { cp=v; more=0; }
        else if (v>=0xc2 && v<=0xdf) { cp=v&31; more=1; }
        else if (v>=0xe0 && v<=0xef) { cp=v&15; more=2; }
        else if (v>=0xf0 && v<=0xf4) { cp=v&7; more=3; }
        else return false;
        if (more>n-i) return false;
        for (unsigned j=0;j<more;++j) { v=s[i++]; if ((v&0xc0)!=0x80) return false; cp=(cp<<6)|(v&63); }
        if ((more==1 && cp<0x80) || (more==2 && cp<0x800) || (more==3 && cp<0x10000) ||
            cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff) || cp==0xfffe || cp==0xffff ||
            (cp<32 && cp!=9 && cp!=10 && cp!=13)) return false;
    }
    return true;
}
bool scott_config_decode(scott_config_t *c)
{
    if (c->phase!=CONFIG_DECODE || c->block_bytes!=(size_t)c->container_bytes+18 || c->container_bytes<10) return false;
    static const uint8_t key[]="ATFV6";
    for (size_t i=0;i<c->container_bytes;++i) c->decoded[i]=c->block[18+i]^key[i%5];
    uint32_t declared=be32(c->decoded);
    if (!declared || declared>SCOTT_CONFIG_XML_MAX) { unsupported(c,"decoded XML exceeds64KiB limit"); return false; }
    uLongf output=declared; uLong input=c->container_bytes-4;
    int result=uncompress2((Bytef *)c->xml,&output,c->decoded+4,&input);
    if (result!=Z_OK || output!=declared || input!=(uLong)c->container_bytes-4 || !utf8_text((const uint8_t *)c->xml,output)) {
        scott_config_fail(c,"zlib integrity/length/trailing data/UTF8 failure"); return false;
    }
    c->xml_bytes=output; c->xml[output]=0; c->display_offset=0; c->phase=CONFIG_DISPLAY; return true;
}
