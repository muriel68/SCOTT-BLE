#include "scott_link.h"
#include <string.h>
const uint8_t scott_identity_request[7] = {0x42,0x03,0xfc,0x01,0x08,0x00,0x08};

const uint8_t scott_parameter_request[29] = {0x42,0x19,0xe6,0x01,0x02,0x00,0x14,0x7d,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x93};

bool scott_match_descriptors(uint16_t vid, uint16_t pid, const uint8_t *c, size_t n)
{
    if (vid != 0x2e4f || pid != 0x201d || !c || n < 9 || n > 4096 ||
        c[0] != 9 || c[1] != 2 || (size_t)(c[2] | c[3]<<8) != n || c[4] != 2) return false;
    int iface = -1;
    unsigned interfaces = 0, endpoints = 0;
    bool header = false, acm = false, association = false;
    for (size_t off=0; off<n;) {
        if (n-off < 2 || c[off]<2 || c[off]>n-off) return false;
        const uint8_t *d = c+off;
        size_t len=d[0];
        if (d[1] == 4) {
            if (len != 9 || d[2]>1 || d[3]!=0 || (interfaces & (1u<<d[2]))) return false;
            iface=d[2]; interfaces |= 1u<<iface;
            if (iface==0 && (d[4]!=1 || d[5]!=2 || d[6]!=2 || d[7]>1)) return false;
            if (iface==1 && (d[4]!=2 || d[5]!=10 || d[6]!=0 || d[7]!=0)) return false;
        } else if (d[1] == 5) {
            if (len!=7 || iface<0 || d[4]==0 || d[5]!=0) return false;
            unsigned bit=0;
            if (iface==0 && d[2]==0x83 && d[3]==3 && d[4]<=64 && d[6]!=0) bit=1;
            if (iface==1 && d[2]==0x81 && d[3]==2 && d[4]==64) bit=2;
            if (iface==1 && d[2]==0x02 && d[3]==2 && d[4]==64) bit=4;
            if (!bit || (endpoints & bit)) return false;
            endpoints |= bit;
        } else if (d[1] == 0x24) {
            if (iface!=0 || len<3) return false;
            if (d[2]==0) { if (len!=5 || header) return false; header=true; }
            if (d[2]==2) { if (len!=4 || acm || !(d[3]&2)) return false; acm=true; }
            if (d[2]==6) { if (len!=5 || association || d[3]!=0 || d[4]!=1) return false; association=true; }
            if (d[2]==1 && (len!=5 || d[4]!=1)) return false;
        }
        off += len;
    }
    return interfaces==3 && endpoints==7 && header && acm && association;
}

bool scott_frame_valid(const uint8_t *f, size_t n, uint8_t marker)
{
    if (!f || n<6 || (marker!=0x42 && marker!=0x43) || f[0]!=marker ||
        (uint8_t)(f[1]^f[2])!=0xff || f[3]!=1 || n!=(size_t)f[1]+(marker==0x42?4:5)) return false;
    uint8_t sum=0;
    for (size_t i=4; i<n-1; ++i) sum=(uint8_t)(sum+f[i]);
    return sum==f[n-1];
}
bool scott_identity_valid(const uint8_t *f, size_t n)
{
    static const char model[]="201D-UP6DSPMK2";
    return n==SCOTT_IDENTITY_BYTES && scott_frame_valid(f,n,0x43) && f[4]==8 && f[5]==0 &&
           memcmp(f+146,model,sizeof(model))==0;
}
bool scott_parameter_valid(const uint8_t *f, size_t n)
{
    return n==SCOTT_PARAMETER_BYTES && scott_frame_valid(f,n,0x43) &&
           f[4]==2 && f[5]==0 && f[6]==0x14 && f[7]==0x7d;
}
void scott_fail(scott_link_t *s, const char *why) { s->state=SCOTT_FAULT; s->reason=why; }
void scott_attach(scott_link_t *s)
{
    uint32_t next=s->generation+1;
    memset(s,0,sizeof(*s)); s->generation=next; s->state=SCOTT_INSPECTED;
}
void scott_detach(scott_link_t *s)
{
    uint32_t generation=s->generation;
    memset(s,0,sizeof(*s)); s->generation=generation; s->state=SCOTT_DETACHED;
}
bool scott_open_once(scott_link_t *s)
{
    if (s->state!=SCOTT_INSPECTED || s->transport_used) return false;
    s->transport_used=true; s->state=SCOTT_TRANSPORT; return true;
}
bool scott_begin_identity(scott_link_t *s, uint64_t now)
{
    bool first=s->state==SCOTT_TRANSPORT && !s->identity_used;
    bool silent=s->state==SCOTT_IDENTITY_SILENT && s->identity_tx_confirmed && s->received==0;
    if ((!first && !silent) || s->read_used || s->identity_attempts>=SCOTT_IDENTITY_MAX_ATTEMPTS) return false;
    ++s->identity_attempts; s->identity_tx_confirmed=false;
    s->identity_used=true; s->received=0; s->reason=NULL;
    memset(s->response,0,sizeof(s->response));
    s->deadline_ms=now+SCOTT_RESPONSE_MS; s->state=SCOTT_WAITING; return true;
}
bool scott_confirm_identity_tx(scott_link_t *s)
{
    if (s->state!=SCOTT_WAITING || s->identity_tx_confirmed || !s->identity_attempts || s->read_used) return false;
    s->identity_tx_confirmed=true; return true;
}
bool scott_begin_parameter_read(scott_link_t *s, uint64_t now)
{
    if (s->state!=SCOTT_IDENTIFIED || s->read_used) return false;
    s->read_used=true; s->received=0; s->deadline_ms=now+SCOTT_RESPONSE_MS;
    memset(s->response,0,sizeof(s->response));
    s->state=SCOTT_WAITING_READ; return true;
}
bool scott_receive(scott_link_t *s, const uint8_t *d, size_t n, uint64_t now)
{
    if (!n) return true; // USB zero-length packet carries no application data.
    bool reading=s->state==SCOTT_WAITING_READ;
    size_t expected=reading?SCOTT_PARAMETER_BYTES:SCOTT_IDENTITY_BYTES;
    if (!d || (s->state!=SCOTT_WAITING && !reading) || now>=s->deadline_ms || n>expected-s->received) {
        scott_fail(s,"unexpected/late/oversize RX"); return false;
    }
    memcpy(s->response+s->received,d,n); s->received+=n;
    uint8_t length=reading?0x18:0xae;
    if ((s->received>=1 && s->response[0]!=0x43) ||
        (s->received>=3 && (s->response[1]!=length || s->response[2]!=(uint8_t)(length^0xff))) ||
        (s->received>=4 && s->response[3]!=1) ||
        (s->received==expected && !(reading?scott_parameter_valid(s->response,s->received):scott_identity_valid(s->response,s->received)))) {
        scott_fail(s,"invalid response framing/checksum/model/selector"); return false;
    }
    return true;
}
void scott_poll(scott_link_t *s, uint64_t now)
{
    if ((s->state==SCOTT_WAITING || s->state==SCOTT_WAITING_READ) && now>=s->deadline_ms) {
        bool reading=s->state==SCOTT_WAITING_READ;
        if (reading?scott_parameter_valid(s->response,s->received):scott_identity_valid(s->response,s->received))
            s->state=reading?SCOTT_READ_COMPLETE:SCOTT_IDENTIFIED;
        else if (!reading && s->received==0 && s->identity_tx_confirmed) {
            s->state=SCOTT_IDENTITY_SILENT;
            s->reason="identity timeout: confirmed TX, zero RX";
        } else scott_fail(s,"response timeout/incomplete or unconfirmed TX");
    }
}

// Caller owns/drains the queue. A late extra frame is still rejected by scott_receive.
bool scott_complete_read(scott_link_t *s,uint32_t gen,uint64_t now,bool healthy,bool drained){
 if(s->state!=SCOTT_WAITING&&s->state!=SCOTT_WAITING_READ)return false;
 if(!healthy||gen!=s->generation){scott_fail(s,"completion read context invalid");return false;}
 if(!drained||now>=s->deadline_ms)return false;
 bool reading=s->state==SCOTT_WAITING_READ;
 if(s->received!=(reading?SCOTT_PARAMETER_BYTES:SCOTT_IDENTITY_BYTES))return false;
 if((!reading&&!s->identity_tx_confirmed)||!(reading?scott_parameter_valid(s->response,s->received):scott_identity_valid(s->response,s->received))){scott_fail(s,"complete read frame invalid");return false;}
 s->state=reading?SCOTT_READ_COMPLETE:SCOTT_IDENTIFIED;return true;
}
