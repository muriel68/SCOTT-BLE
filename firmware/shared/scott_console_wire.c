#include "scott_console_wire.h"
#include <string.h>
static void p32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
static uint32_t g32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void p16(uint8_t *p,uint16_t n){p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}
static uint16_t g16(const uint8_t *p){return (uint16_t)((uint16_t)p[0]<<8|p[1]);}
void scott_console_encode(const scott_console_state_t *s,uint8_t p[CONSOLE_STATE_BYTES]){
 memset(p,0,CONSOLE_STATE_BYTES);memcpy(p,"SCUI",4);p[4]=1;p[5]=1;p16(p+6,CONSOLE_STATE_BYTES);
 p32(p+8,s->boot);p32(p+12,s->sequence);p32(p+16,s->generation);p32(p+20,s->revision);
 p[24]=s->slot;p[25]=s->flags;p[26]=s->overlay;p[27]=s->gain_busy;p32(p+28,s->age_ms);p32(p+32,s->eq_known);
 for(unsigned i=0;i<30;++i)p16(p+36+2*i,(uint16_t)s->eq[i]);
 for(unsigned i=0;i<3;++i){p16(p+96+2*i,(uint16_t)s->gain[i]);p16(p+104+2*i,s->available[i]);}
 p[102]=s->gain_known;p[103]=s->gain_caps;p32(p+112,s->snapshot);memcpy(p+116,s->xml,32);memcpy(p+148,s->live,32);
 p32(p+180,s->command);p[184]=s->result;p[185]=s->operation;p[186]=s->group;p[187]=s->band;p16(p+188,s->names_known);
 for(unsigned i=0;i<10;++i)memcpy(p+190+16*i,s->names[i],15);
 p[351]=1;p32(p+352,s->client);p[356]=s->owned;p32(p+380,scott_status_crc(p,380));
}
bool scott_console_feed(scott_console_reader_t *r,uint8_t b,uint32_t now){
 if(r->used==CONSOLE_STATE_BYTES)memmove(r->bytes,r->bytes+1,--r->used);
 r->bytes[r->used++]=b;if(r->used!=CONSOLE_STATE_BYTES)return false;
 const uint8_t *p=r->bytes;
 if(memcmp(p,"SCUI",4)||p[4]!=1||p[5]!=1||g16(p+6)!=CONSOLE_STATE_BYTES||p[351]!=1||g32(p+380)!=scott_status_crc(p,380))return false;
 r->used=0;uint32_t boot=g32(p+8),seq=g32(p+12);
 if(!boot||!seq||p[24]>10||(p[25]&~31u)||p[184]>CONSOLE_UNCERTAIN)return false;
 if(r->seen&&boot==r->state.boot){uint32_t delta=seq-r->state.sequence;if(!delta||delta>=0x80000000u)return false;}
 scott_console_state_t *s=&r->state;memset(s,0,sizeof(*s));s->boot=boot;s->sequence=seq;s->generation=g32(p+16);s->revision=g32(p+20);
 s->slot=p[24];s->flags=p[25];s->overlay=p[26];s->gain_busy=p[27];s->age_ms=g32(p+28);s->eq_known=g32(p+32);
 for(unsigned i=0;i<30;++i)s->eq[i]=(int16_t)g16(p+36+2*i);
 for(unsigned i=0;i<3;++i){s->gain[i]=(int16_t)g16(p+96+2*i);s->available[i]=g16(p+104+2*i);}
 s->gain_known=p[102];s->gain_caps=p[103];s->snapshot=g32(p+112);memcpy(s->xml,p+116,32);memcpy(s->live,p+148,32);
 s->command=g32(p+180);s->result=p[184];s->operation=p[185];s->group=p[186];s->band=p[187];s->names_known=g16(p+188);s->client=g32(p+352);s->owned=p[356];
 for(unsigned i=0;i<10;++i)for(unsigned j=0;j<15;++j){uint8_t c=p[190+16*i+j];s->names[i][j]=(c>=32&&c<=126)?(char)c:0;}
 r->seen=true;r->received=now;return true;
}
bool scott_console_fresh(const scott_console_reader_t *r,uint32_t now){uint32_t age=now-r->received;return r->seen&&age<2000&&r->state.age_ms<2000-age;}
void scott_console_command_encode(const scott_console_command_t *s,uint8_t p[CONSOLE_COMMAND_BYTES]){
 memset(p,0,CONSOLE_COMMAND_BYTES);memcpy(p,"SCCM",4);p[4]=1;p[5]=s->operation;p16(p+6,CONSOLE_COMMAND_BYTES);
 p32(p+8,s->boot);p32(p+12,s->client);p32(p+16,s->sequence);p32(p+20,s->generation);p32(p+24,s->revision);
 p[28]=s->slot;p[29]=s->group;p[30]=s->band;p[31]=s->target;p16(p+32,(uint16_t)s->value);p32(p+36,s->snapshot);
 memcpy(p+40,s->xml,32);memcpy(p+72,s->live,32);p32(p+104,s->sample_sequence);p32(p+124,scott_status_crc(p,124));
}
bool scott_console_command_decode(const uint8_t p[CONSOLE_COMMAND_BYTES],scott_console_command_t *s){
 if(memcmp(p,"SCCM",4)||p[4]!=1||p[5]<1||p[5]>CONSOLE_NAMES||g16(p+6)!=CONSOLE_COMMAND_BYTES||g32(p+124)!=scott_status_crc(p,124)||!g32(p+8)||!g32(p+12)||!g32(p+16)||!g32(p+104)||p[28]>10||p[29]>2||p[30]>9||p[31]>10||p[34]||p[35])return false;
 for(unsigned i=108;i<124;++i)if(p[i])return false;
 memset(s,0,sizeof(*s));s->boot=g32(p+8);s->client=g32(p+12);s->sequence=g32(p+16);s->generation=g32(p+20);s->revision=g32(p+24);
 s->operation=p[5];s->slot=p[28];s->group=p[29];s->band=p[30];s->target=p[31];s->value=(int16_t)g16(p+32);s->snapshot=g32(p+36);s->sample_sequence=g32(p+104);
 memcpy(s->xml,p+40,32);memcpy(s->live,p+72,32);return true;
}
bool scott_console_context(const scott_console_command_t *c,const scott_console_state_t *s){
 return c->boot==s->boot&&c->generation==s->generation&&c->revision==s->revision&&c->slot==s->slot&&c->snapshot==s->snapshot&&!memcmp(c->xml,s->xml,32)&&!memcmp(c->live,s->live,32);
}
