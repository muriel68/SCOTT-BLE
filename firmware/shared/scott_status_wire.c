#include "scott_status_wire.h"
#include <string.h>
static void p32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
static uint32_t g32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
uint32_t scott_status_crc(const uint8_t *p,size_t n){
    uint32_t c=UINT32_MAX;
    for(size_t i=0;i<n;++i){c^=p[i];for(unsigned b=0;b<8;++b)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}
    return ~c;
}
void scott_status_encode(const scott_status_t *s,uint8_t p[SCOTT_STATUS_BYTES]){
    memset(p,0,SCOTT_STATUS_BYTES);memcpy(p,"SCST",4);p[4]=1;p[5]=1;p[6]=SCOTT_STATUS_BYTES;
    p32(p+8,s->boot);p32(p+12,s->sequence);p32(p+16,s->uptime_ms);p32(p+20,s->source_age_ms);
    p32(p+24,s->generation);p32(p+28,s->revision);p[32]=s->slot;p[33]=s->flags;
    p[34]=s->baseline_reason;p[35]=s->baseline_control;p[36]=(uint8_t)(s->baseline_address>>8);p[37]=(uint8_t)s->baseline_address;
    memcpy(p+40,s->version,15);p32(p+60,scott_status_crc(p,60));
}
bool scott_status_decode(const uint8_t p[SCOTT_STATUS_BYTES],scott_status_t *s){
    if(memcmp(p,"SCST",4)||p[4]!=1||p[5]!=1||p[6]!=SCOTT_STATUS_BYTES||p[7]||
       p[38]||p[39]||p[55]||g32(p+56)||g32(p+60)!=scott_status_crc(p,60)||
       !g32(p+8)||!g32(p+12)||p[32]>10||(p[33]&~31u)||p[34]>5||
       (p[35]>=60&&p[35]!=255))return false;
    if((p[33]&STATUS_BASELINE)&&((p[33]&(STATUS_HEALTHY|STATUS_FAULT|STATUS_BUSY))!=STATUS_HEALTHY||p[34]))return false;
    for(unsigned i=40;i<55;++i)if(p[i]&&(p[i]<32||p[i]>126))return false;
    memset(s,0,sizeof(*s));s->boot=g32(p+8);s->sequence=g32(p+12);s->uptime_ms=g32(p+16);
    s->source_age_ms=g32(p+20);s->generation=g32(p+24);s->revision=g32(p+28);
    s->slot=p[32];s->flags=p[33];s->baseline_reason=p[34];s->baseline_control=p[35];
    s->baseline_address=(uint16_t)((uint16_t)p[36]<<8|p[37]);memcpy(s->version,p+40,15);return true;
}
bool scott_status_feed(scott_status_reader_t *r,uint8_t byte,uint32_t now){
    if(r->used==SCOTT_STATUS_BYTES){memmove(r->bytes,r->bytes+1,--r->used);}
    r->bytes[r->used++]=byte;
    if(r->used!=SCOTT_STATUS_BYTES)return false;
    scott_status_t s;if(!scott_status_decode(r->bytes,&s))return false;
    r->used=0;
    if(r->seen){
        if(s.boot==r->status.boot){uint32_t delta=s.sequence-r->status.sequence;if(!delta||delta>=0x80000000u)return false;}
        else {if(s.boot==r->previous_boot)return false;r->previous_boot=r->status.boot;}
    }
    r->status=s;r->received_ms=now;r->seen=true;return true;
}
bool scott_status_fresh(const scott_status_reader_t *r,uint32_t now){
    return r->seen&&(uint32_t)(now-r->received_ms)<SCOTT_STATUS_STALE_MS&&
        r->status.source_age_ms<SCOTT_STATUS_STALE_MS&&
        (uint32_t)(now-r->received_ms)<SCOTT_STATUS_STALE_MS-r->status.source_age_ms;
}
