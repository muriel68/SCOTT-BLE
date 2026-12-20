#include "scott_curve.h"
#include <math.h>
#include <string.h>
#include <limits.h>
static void put32(uint8_t *p,uint32_t v){for(int i=3;i>=0;--i){p[i]=(uint8_t)v;v>>=8;}}
static void sample(uint8_t *p,double db,uint8_t *flags){
 int v=INT16_MIN;
 if(isfinite(db)){double scaled=round(db*100);if(scaled>32767){scaled=32767;*flags|=1;}if(scaled < -32767){scaled=-32767;*flags|=1;}v=(int)scaled;}
 p[0]=(uint8_t)((uint16_t)v>>8);p[1]=(uint8_t)v;
}
void scott_curve_info(const scott_response_model_t *m,const scott_live_t *live,const scott_manual_t *control,unsigned slot,unsigned index,uint8_t p[SCOTT_CURVE_INFO]){
 memset(p,0,SCOTT_CURVE_INFO);p[0]=4;if(!m||!live||!control)return;for(unsigned i=0;i<6;++i)put32(p+212+i*4,control->output_revision[i]);put32(p+208,control->verified_revision);p[79]=(uint8_t)(control->active||control->fault||!control->healthy);for(unsigned b=0;b<30;++b)if(control->slots[b].pending)p[79]=1;put32(p+4,m->generation);
 p[72]=(uint8_t)live->state;p[73]=30;p[74]=(uint8_t)(live->completed>>8);p[75]=(uint8_t)live->completed;
 if(!m->loaded||!m->ready)return;
 p[1]=1;p[2]=(uint8_t)slot;p[3]=(uint8_t)index;memcpy(p+8,m->source_xml_sha256,32);
 if(live->state==LIVE_DONE&&live->generation==m->generation)memcpy(p+40,live->sha256,32);
 size_t n=strlen(m->profile);if(n>127)n=127;p[78]=(uint8_t)n;p[76]=(uint8_t)m->assumptions;p[77]=m->baseline_eligible;
 memcpy(p+80,m->profile,n);
}
bool scott_curve_page(const scott_response_model_t *m,const scott_manual_t *control,const scott_live_t *live,
 unsigned slot,unsigned index,unsigned group,unsigned page,uint8_t p[SCOTT_CURVE_PACKET]){
 memset(p,0,SCOTT_CURVE_PACKET);p[0]=2;p[2]=(uint8_t)group;p[3]=(uint8_t)page;
 if(!m||!control||!live||group>=3||page>=16)return false;
 put32(p+4,m->generation);put32(p+8,control->verified_revision);p[12]=(uint8_t)slot;p[13]=(uint8_t)index;
 p[16]=(uint8_t)((page*16)>>8);p[17]=(uint8_t)(page*16);p[18]=16;p[21]=20;p[22]=0x4e;p[23]=0x20;
 if(!m->loaded||!m->ready||m->generation!=control->generation||!control->healthy||control->fault||control->active)return false;
 for(unsigned b=0;b<30;++b)if(control->slots[b].pending)return false;
 for(unsigned j=0;j<2;++j){
  const scott_response_output_t *o=NULL;
  for(unsigned i=0;i<m->output_count;++i)if(m->outputs[i].xml_index==9+group*2+j)o=&m->outputs[i];
  for(unsigned k=0;k<16;++k){unsigned point=page*16+k;double full=NAN,eq=NAN,actual=NAN;
   if(o){if(o->computable)full=o->magnitude_db[point];if(o->eq_computable)eq=o->eq_magnitude_db[point];}
   if(!scott_live_db(live,control,group*2+j,m->frequency_hz[point],&actual))actual=NAN;
   double layers[4]={full,eq,actual,full+actual-eq};
   for(unsigned layer=0;layer<4;++layer){if(isfinite(layers[layer]))p[14+j]|=(uint8_t)(1u<<layer);sample(p+24+k*16+j*8+layer*2,layers[layer],p+19);}
  }
 }
 p[1]=1;return true;
}

bool scott_curve_update(const scott_response_model_t *m,const scott_manual_t *control,const scott_live_t *live,
 unsigned slot,unsigned index,unsigned group,unsigned page,unsigned mask,uint32_t token,uint8_t p[SCOTT_CURVE_PACKET]){
 if(mask==0){bool ok=scott_curve_page(m,control,live,slot,index,group,page,p);p[0]=3;put32(p+20,token);return ok;}
 memset(p,0,SCOTT_CURVE_PACKET);p[0]=3;p[2]=(uint8_t)group;p[3]=(uint8_t)page;put32(p+20,token);
 if(!m||!control||!live||mask>3||group>=3||page>=(mask==3?8u:4u))return false;
 unsigned count=mask==3?32:64,start=page*count;put32(p+4,m->generation);put32(p+8,control->verified_revision);
 p[12]=(uint8_t)slot;p[13]=(uint8_t)index;p[16]=(uint8_t)(start>>8);p[17]=(uint8_t)start;p[18]=(uint8_t)count;p[19]=(uint8_t)(mask<<4);
 if(!m->ready||!m->loaded||!control->healthy||control->fault||control->active||m->generation!=control->generation)return false;
 for(unsigned b=0;b<30;++b)if(control->slots[b].pending)return false;
 unsigned offset=24;
 for(unsigned k=0;k<count;++k)for(unsigned j=0;j<2;++j)if(mask&(1u<<j)){
  const scott_response_output_t *o=NULL;for(unsigned i=0;i<m->output_count;++i)if(m->outputs[i].xml_index==9+group*2+j)o=&m->outputs[i];
  unsigned point=start+k;double actual=NAN,hybrid=NAN;if(!scott_live_db(live,control,group*2+j,m->frequency_hz[point],&actual))actual=NAN;
  if(o&&o->computable&&o->eq_computable)hybrid=o->magnitude_db[point]+actual-o->eq_magnitude_db[point];
  if(isfinite(actual))p[14+j]|=4;
  if(isfinite(hybrid))p[14+j]|=8;
  sample(p+offset,actual,p+19);sample(p+offset+2,hybrid,p+19);offset+=4;
 }
 p[1]=1;return true;
}
