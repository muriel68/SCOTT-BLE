#include "scott_gain.h"
#include <math.h>
#include <string.h>
static const uint16_t candidate[6]={0x1696,0x1697,0x1698,0x1699,0x169a,0x169b};
static uint32_t word(const uint8_t p[4]){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put(uint8_t p[4],uint32_t v){for(int i=3;i>=0;--i){p[i]=(uint8_t)v;v>>=8;}}
static bool fail(scott_gain_t *s,unsigned error){s->error=(uint8_t)error;s->state=GAIN_UNCERTAIN;s->waiting=false;return false;}
bool scott_gain_relative(const uint8_t original[4],int gain,uint8_t result[4]){
 if(!original||!result||gain>300||gain < -2000)return false;
 if(!gain){memcpy(result,original,4);return true;}
 // Preserve raw polarity and mute. Signed8.24 is external corroboration; bench qualification required.
 uint32_t raw=word(original);double signed_word=raw<=INT32_MAX?(double)raw:(double)raw-4294967296.0;
 double scaled=trunc(signed_word*pow(10.0,gain/2000.0));
 if(!isfinite(scaled)||scaled<INT32_MIN||scaled>INT32_MAX||(signed_word!=0&&scaled==0))return false;
 put(result,(uint32_t)(int32_t)scaled);return true;
}
void scott_gain_session(scott_gain_t *s,uint32_t gen,uint8_t slot){
 if(s->generation!=gen||s->slot!=slot){memset(s,0,sizeof(*s));s->generation=gen;s->slot=slot;}
}
bool scott_gain_begin(scott_gain_t *s,unsigned group,unsigned op,int gain,uint32_t gen,uint8_t slot,uint64_t now){
 if(s->state==GAIN_BUSY)return false;
 if((s->state==GAIN_UNCERTAIN&&op!=1)||!gen||slot<1||slot>10||s->generation!=gen||s->slot!=slot)return false;
 s->state=GAIN_REJECTED;
 if(group>=3||op<1||op>3||gain>300||gain < -2000||(op!=2&&gain)){s->error=GAIN_RANGE;return false;}
 if(op!=1&&!s->verified_binding[group]){s->error=GAIN_BINDING;return false;}
 if(op==3&&(!s->baseline[group*2]||!s->baseline[group*2+1])){s->error=GAIN_CHANGED;return false;}
 s->group=(uint8_t)group;s->operation=(uint8_t)op;s->requested=(int16_t)gain;s->member=s->phase=s->mask=s->read_mask=s->error=0;s->used=0;s->waiting=false;s->next_ms=now;if(op==1&&!s->baseline[group*2]&&!s->baseline[group*2+1])s->relative_known[group]=true;
 s->state=GAIN_BUSY;return true;
}
size_t scott_gain_next(scott_gain_t *s,uint64_t now,uint8_t q[14]){
 if(s->state!=GAIN_BUSY)return 0;
 if(s->waiting){if(now>=s->deadline)fail(s,GAIN_TIMEOUT);return 0;}
 if(now<s->next_ms)return 0;
 uint16_t a=candidate[s->group*2+s->member];size_t n=s->phase==1?14:13;memset(q,0,14);q[0]=0x42;q[1]=(uint8_t)(n-4);q[2]=(uint8_t)~q[1];q[3]=1;
 if(s->phase==1){q[4]=3;q[6]=1;q[7]=(uint8_t)(a>>8);q[8]=(uint8_t)a;memcpy(q+9,s->proposed[s->member],4);}
 else{q[4]=2;q[6]=(uint8_t)(a>>8);q[7]=(uint8_t)a;}
 for(size_t i=4;i<n-1;++i){q[n-1]=(uint8_t)(q[n-1]+q[i]);}
 s->waiting=true;s->used=0;s->deadline=now+2000;return n;
}
bool scott_gain_receive(scott_gain_t *s,const uint8_t *p,size_t n,uint32_t gen,uint8_t slot,uint64_t now){
 size_t expected=s->phase==1?10:13;
 if(s->state!=GAIN_BUSY||!s->waiting||s->generation!=gen||s->slot!=slot||now>=s->deadline||!p||!n||s->used>expected||n>expected-s->used)return fail(s,GAIN_RESPONSE);
 memcpy(s->rx+s->used,p,n);s->used+=n;return true;
}
bool scott_gain_accept(scott_gain_t *s,uint32_t gen,uint8_t slot,bool healthy,bool drained,uint64_t now){
 if(s->state!=GAIN_BUSY||!s->waiting)return false;
 if(s->generation!=gen||s->slot!=slot||!healthy)return fail(s,GAIN_SESSION);
 if(now>=s->deadline)return fail(s,GAIN_TIMEOUT);
 size_t n=s->phase==1?10:13;if(!drained||s->used!=n)return false;
 uint16_t a=candidate[s->group*2+s->member];uint8_t *p=s->rx;
 if(!scott_frame_valid(p,n,0x43)||p[3]!=1||p[4]!=(s->phase==1?3:2)||p[5]||
    (s->phase==1?(p[6]!=1||p[7]!=(uint8_t)(a>>8)||p[8]!=(uint8_t)a):(p[6]!=(uint8_t)(a>>8)||p[7]!=(uint8_t)a)))return fail(s,GAIN_RESPONSE);
 unsigned out=s->group*2+s->member;s->waiting=false;s->next_ms=now+100;
 if(s->phase==0){
  s->read_mask|=(uint8_t)(1u<<s->member);
  if(s->baseline[out]&&memcmp(s->last[out],p+8,4)){if(s->operation!=1)return fail(s,GAIN_CHANGED);s->relative_known[s->group]=false;memcpy(s->last[out],p+8,4);}
  if(!s->baseline[out]){memcpy(s->original[out],p+8,4);memcpy(s->last[out],p+8,4);s->baseline[out]=true;}
  if(++s->member==2){s->member=0;
   if(s->operation==1){s->state=GAIN_INSPECTED;return true;}
   for(unsigned j=0;j<2;++j){if(s->operation==3)memcpy(s->proposed[j],s->original[s->group*2+j],4);else if(!scott_gain_relative(s->original[s->group*2+j],s->requested,s->proposed[j]))return fail(s,GAIN_RANGE);}
   s->phase=1;
  }
 }else if(s->phase==1){s->phase=2;} // ACK alone never confirms the scalar.
 else{
  if(memcmp(p+8,s->proposed[s->member],4))return fail(s,GAIN_RESPONSE);
  memcpy(s->last[out],p+8,4);s->mask|=(uint8_t)(1u<<s->member);
  if(++s->member==2){s->relative[s->group]=s->operation==3?0:s->requested;s->relative_known[s->group]=true;s->state=s->operation==3?GAIN_RESTORED:GAIN_APPLIED;}else s->phase=1;
 }
 return true;
}
