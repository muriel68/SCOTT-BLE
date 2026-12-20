#include "scott_eq_view.h"
#include "scott_eq_catalog.h"
#include <string.h>
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put32(uint8_t *p,uint32_t v){for(int i=3;i>=0;--i){p[i]=(uint8_t)v;v>>=8;}}
void scott_eq_view(const uint8_t q[16],const scott_manual_t *m,const scott_live_t *live,const scott_slot_t *s,unsigned index,const uint8_t xml[32],bool healthy,uint8_t p[EQ_VIEW_BYTES]){
 memset(p,0,EQ_VIEW_BYTES);p[0]=1;p[1]=EQ_VIEW_FAILED;p[2]=q[1];p[3]=q[2];memcpy(p+4,q+4,12);p[16]=q[3];p[18]=1;
 if(q[0]!=1||q[1]>=3||q[2]>=10||q[3]<1||q[3]>10||!get32(q+4)||!m||!live||!s||!xml||!healthy||
    m->generation!=get32(q+8)||s->generation!=m->generation||live->generation!=m->generation||s->eq.generation!=m->generation||
    s->eq_token!=get32(q+12)||!s->eq_token||!s->query_valid||!s->bracketed||s->hold||scott_slot_busy(s)||s->phase==SLOT_FAILED||
    s->reported!=q[3]||s->snapshot_slot!=s->reported||index+1!=s->reported||s->eq.state!=LIVE_DONE||live->state!=LIVE_DONE||live->completed!=180||
    !m->healthy||!m->connected||m->fault||m->inspection_busy||live->verified_revision!=m->verified_revision)return;
 put32(p+20,m->verified_revision);memcpy(p+24,xml,32);memcpy(p+56,live->sha256,32);p[19]=1;
 scott_manual_timing(m,q[1],q[2],p+88);
 bool coherent=!m->active&&!m->waiting&&!m->resetting;for(unsigned i=0;i<30;++i)if(m->slots[i].pending)coherent=false;
 if(coherent){
  p[19]|=2;const manual_slot_t *v=&m->slots[q[1]*10+q[2]];
  for(unsigned j=0;j<2;++j)if(v->member[j].target.verified){
   unsigned output=q[1]*2+j,k;for(k=0;k<30;++k)if(scott_eq_stage[output][k]==v->member[j].target.address)break;
   if(k==30){p[18]=2;return;}
   uint8_t *r=p+144+j*24;r[0]=(uint8_t)(v->member[j].target.address>>8);r[1]=(uint8_t)v->member[j].target.address;r[2]=1;
   memcpy(r+4,live->words[output][k],20);p[17]|=(uint8_t)(1u<<j);
  }
 }
 p[1]=EQ_VIEW_COMPLETE;p[18]=0;
}
