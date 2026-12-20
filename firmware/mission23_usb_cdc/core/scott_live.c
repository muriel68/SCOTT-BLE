#include "scott_live.h"
#include "scott_link.h"
#include "scott_eq_catalog.h"
#include <string.h>
#include <math.h>
static uint16_t address(const scott_live_t *s){return scott_eq_stage[s->completed/30][s->completed%30];}
void scott_live_start(scott_live_t *s,uint32_t gen,uint64_t now){memset(s,0,sizeof(*s));s->state=LIVE_READING;s->generation=gen;s->started=now;}
void scott_live_tick(scott_live_t *s,uint64_t now){if(s->state==LIVE_READING&&(now-s->started>=60000||(s->waiting&&now>=s->deadline)))s->state=LIVE_FAILED;}
size_t scott_live_next(scott_live_t *s,uint64_t now,uint8_t out[29]){
 scott_live_tick(s,now);if(s->state!=LIVE_READING||s->waiting||now<s->next_ms||s->completed>=180)return 0;
 memcpy(out,scott_parameter_request,29);uint16_t a=address(s);out[6]=(uint8_t)(a>>8);out[7]=(uint8_t)a;
 unsigned sum=0;for(unsigned i=4;i<28;++i)sum+=out[i];out[28]=(uint8_t)sum;
 s->used=0;s->waiting=true;s->deadline=now+2000;s->frame_ms=0;return 29;
}
bool scott_live_receive(scott_live_t *s,const uint8_t *data,size_t n,uint32_t gen,uint64_t now){
 if(s->state!=LIVE_READING||!s->waiting||gen!=s->generation||now>=s->deadline||!n||n>29-s->used){s->state=LIVE_FAILED;return false;}
 memcpy(s->rx+s->used,data,n);s->used+=n;s->frame_ms=now;
 if(s->used==29){uint16_t a=address(s);if(!scott_frame_valid(s->rx,29,0x43)||s->rx[0]!=0x43||s->rx[1]!=0x18||s->rx[3]!=1||s->rx[4]!=2||s->rx[5]!=0||s->rx[6]!=(uint8_t)(a>>8)||s->rx[7]!=(uint8_t)a){s->state=LIVE_FAILED;return false;}}
 return true;
}
bool scott_live_accept(scott_live_t *s,uint32_t gen,bool healthy,uint64_t now){
 scott_live_tick(s,now);if(s->state!=LIVE_READING)return false;
 if(gen!=s->generation||!healthy){s->state=LIVE_FAILED;return false;}
 if(!s->waiting||s->used!=29||(!s->completion_driven&&now-s->frame_ms<20))return false;
 memcpy(s->words[s->completed/30][s->completed%30],s->rx+8,20);++s->completed;s->waiting=false;s->next_ms=now+(s->completion_driven?0:20);
 if(s->completed==180)s->state=LIVE_DONE;
 return true;
}
static double word(const uint8_t *p){uint32_t u=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];return (double)(int32_t)u/16777216.0;}
bool scott_live_db(const scott_live_t *s,const scott_manual_t *m,unsigned out,double hz,double *db){
 if(!s||!m||!db||s->state!=LIVE_DONE||s->generation!=m->generation||!m->healthy||m->fault||out>=6||!isfinite(hz)||hz<20||hz>20000)return false;
 double w=6.2831853071795864769*hz/48000,c=cos(w),si=sin(w),c2=cos(2*w),s2=sin(2*w),sum=0;
 for(unsigned k=0;k<30;++k){const uint8_t *v=s->words[out][k];
  for(unsigned b=0;b<10;++b){const manual_member_t *member=&m->slots[(out/2)*10+b].member[out%2];if(member->baseline&&member->target.verified&&member->target.address==scott_eq_stage[out][k])v=member->last;}
  double b2=word(v),b1=word(v+4),b0=word(v+8),a2=-word(v+12),a1=-word(v+16);
  // Jury stability conditions; unknown/singular stages are never silently unity.
  if(!isfinite(a1)||fabs(a2)>=1||1+a1+a2<=0||1-a1+a2<=0)return false;
  double n=hypot(b0+b1*c+b2*c2,b1*si+b2*s2),d=hypot(1+a1*c+a2*c2,a1*si+a2*s2);
  if(!(n>0&&d>0))return false;
  sum+=20*log10(n/d);
 }
 if(!isfinite(sum))return false;
 *db=sum;return true;
}

void scott_live_update_verified(scott_live_t *s,const scott_manual_t *m){
 if(s->state!=LIVE_DONE||s->generation!=m->generation||s->verified_revision==m->verified_revision)return;
 for(unsigned g=0;g<3;++g)for(unsigned b=0;b<10;++b)for(unsigned j=0;j<2;++j){
  const manual_slot_t *slot=&m->slots[g*10+b];const manual_member_t *v=&slot->member[j];
  if(slot->verification[j]!=VERIFY_READBACK_MATCH||!v->baseline||!v->target.verified)continue;
  for(unsigned k=0;k<30;++k)if(scott_eq_stage[g*2+j][k]==v->target.address)memcpy(s->words[g*2+j][k],v->last,20);
 }
 s->verified_revision=m->verified_revision;
}
