#include "scott_research_ble.h"
#include "scott_ble.h"
#include "scott_eq_catalog.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <math.h>
#include <string.h>
typedef struct {acoustic_capture_t captures[3];acoustic_context_t context,snapshot;acoustic_preview_t preview;uint8_t blob[RESEARCH_BYTES];} research_t;
static research_t *r;
static portMUX_TYPE guard=portMUX_INITIALIZER_UNLOCKED;
static uint8_t status[RESEARCH_STATUS]={1},selected;
static bool pending,working;static uint8_t operation,group;static uint32_t token,request_epoch,source_serial,order;
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void p32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
static void p16(uint8_t *p,int n){p[0]=(uint8_t)((uint16_t)n>>8);p[1]=(uint8_t)n;}
static int level(double d){return isfinite(d)?(int)lround(fmax(-32767,fmin(32767,d*100))):-32768;}
bool scott_research_init(void){r=heap_caps_calloc(1,sizeof(*r),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);return r!=NULL;}
void scott_research_invalidate(void){portENTER_CRITICAL(&guard);if(r){r->context.ready=false;r->context.serial=++source_serial;}status[1]=3;status[2]=ACOUSTIC_STALE;portEXIT_CRITICAL(&guard);}
void scott_research_context(const scott_response_model_t *model,const scott_manual_t *m,const scott_live_t *live){
 if(!r||!model||!m||!live)return;
 bool ready=model&&model->ready&&model->loaded&&m->healthy&&!m->fault&&!m->active&&live->state==LIVE_DONE&&live->generation==m->generation;
 for(unsigned b=0;b<30;++b)if(m->slots[b].pending)ready=false;
 portENTER_CRITICAL(&guard);
 bool changed=r->context.ready!=ready||r->context.generation!=m->generation||r->context.revision!=m->verified_revision||memcmp(r->context.xml,model->source_xml_sha256,32);
 if(!changed){portEXIT_CRITICAL(&guard);return;}
 r->context.ready=false;r->context.generation=m->generation;r->context.revision=m->verified_revision;memcpy(r->context.xml,model->source_xml_sha256,32);r->context.serial=++source_serial;
 if(status[1]==2||status[1]==1){status[1]=3;status[2]=ACOUSTIC_STALE;}
 portEXIT_CRITICAL(&guard);
 if(!ready)return;
 for(unsigned out=0;out<6;++out){const scott_response_output_t *o=NULL;for(unsigned i=0;i<model->output_count;++i)if(model->outputs[i].xml_index==out+9)o=&model->outputs[i];
  double low=20,high=20000;bool crossover_known=o&&o->eq_bypass==0&&!o->unknown_active&&!o->invalid;
  if(o)for(unsigned k=0;k<o->filter_count;++k){const scott_response_filter_t *f=&o->filters[k];if(f->bypass==1||f->gain_or_slope==0)continue;if(f->type>=9&&f->type<=16){if(f->bypass!=0||(f->present&7)!=7||f->gain_or_slope>=0){crossover_known=false;continue;}if(f->type%2)high=fmin(high,f->frequency_hz/2);else low=fmax(low,f->frequency_hz*2);}}
  for(unsigned b=0;b<10;++b){const manual_member_t *v=&m->slots[(out/2)*10+b].member[out%2];acoustic_filter_t f={0};f.target=v->target;f.approx=v->target.original_gain!=0||fabs(v->target.frequency-scott_manual_hz[b])>0.01||fabs(v->target.q-1)>0.001;f.current=m->slots[(out/2)*10+b].value.confirmed_known?m->slots[(out/2)*10+b].value.confirmed:0;
   for(unsigned k=0;k<30;++k)if(v->target.verified&&v->target.address==scott_eq_stage[out][k]){memcpy(f.baseline,v->baseline?v->original:live->words[out][k],20);memcpy(f.live,v->baseline?v->last:live->words[out][k],20);uint8_t predicted[20];f.usable=scott_manual_coefficients(f.target.frequency,f.target.q,f.target.original_gain,predicted)&&!memcmp(predicted,f.baseline,20);}
   f.boost_allowed=f.usable&&crossover_known&&f.target.frequency>=low&&f.target.frequency<=high;
   portENTER_CRITICAL(&guard);r->context.filters[out][b]=f;portEXIT_CRITICAL(&guard);
  }
 }
 portENTER_CRITICAL(&guard);r->context.ready=true;portEXIT_CRITICAL(&guard);
}
void scott_research_begin(unsigned slot,uint32_t id,uint32_t epoch){if(!r||slot>=3)return;portENTER_CRITICAL(&guard);acoustic_capture_t *c=&r->captures[slot];memset(c,0,sizeof(*c));c->data.id=id;c->epoch=epoch;c->generation=r->context.generation;c->revision=r->context.revision;c->order=++order;c->captured_ms=(uint64_t)esp_timer_get_time()/1000;memcpy(c->xml,r->context.xml,32);status[1]=3;status[2]=ACOUSTIC_STALE;portEXIT_CRITICAL(&guard);}
void scott_research_capture(unsigned slot,const scott_capture_result_t *capture,bool valid){if(!r||slot>=3)return;portENTER_CRITICAL(&guard);if(capture)r->captures[slot].data=*capture;r->captures[slot].valid=valid;portEXIT_CRITICAL(&guard);}
bool scott_research_request(const uint8_t *p,size_t n){if(!r||n!=8||p[0]!=1||p[1]<1||p[1]>3||p[2]>=3||p[3]||!u32(p+4)||!scott_ble_connected())return false;uint32_t epoch=scott_ble_epoch();portENTER_CRITICAL(&guard);if(pending||working||status[1]==1){portEXIT_CRITICAL(&guard);return false;}operation=p[1];group=p[2];token=u32(p+4);request_epoch=epoch;pending=true;status[1]=1;status[2]=0;p32(status+4,token);portEXIT_CRITICAL(&guard);return true;}
void scott_research_poll(bool busy){
 if(!r)return;
 uint32_t epoch=scott_ble_epoch();bool connected=scott_ble_connected();
 portENTER_CRITICAL(&guard);
 if(!connected||request_epoch!=epoch){pending=false;if(status[1]==1||status[1]==2){status[1]=3;status[2]=ACOUSTIC_STALE;}}
 if(!pending||busy){portEXIT_CRITICAL(&guard);return;}
 pending=false;working=true;unsigned op=operation,g=group;uint32_t id=token;r->snapshot=r->context;portEXIT_CRITICAL(&guard);
 if(op==2){portENTER_CRITICAL(&guard);working=false;memset(status,0,sizeof(status));status[0]=1;p32(status+4,id);portEXIT_CRITICAL(&guard);return;}
 bool ok=scott_acoustic_generate(r->captures,&r->snapshot,g,epoch,op==3,&r->preview);
 uint8_t *p=r->blob;memset(p,0,RESEARCH_BYTES);p[0]=2;p[1]=(uint8_t)op;p[2]=(uint8_t)g;p[3]=(uint8_t)r->preview.confidence;p32(p+4,r->snapshot.generation);p32(p+8,r->snapshot.revision);memcpy(p+12,r->snapshot.xml,32);
 for(unsigned i=0;i<3;++i){p32(p+44+i*4,r->captures[i].data.id);p32(p+56+i*4,r->captures[i].order);p32(p+68+i*4,(uint32_t)r->captures[i].captured_ms);}
 p[80]=r->preview.analysis_ready;p[81]=r->preview.valid;p[82]=(uint8_t)r->preview.compared;p[83]=(uint8_t)r->preview.consistent;p[84]=(uint8_t)r->preview.contradictory;p[85]=(uint8_t)r->preview.error;
 unsigned offset=96;
 for(unsigned j=0;j<2;++j)for(unsigned b=0;b<10;++b){const acoustic_filter_t *f=&r->snapshot.filters[g*2+j][b];p[offset]=r->preview.quality[j][b];p[offset+1]=(uint8_t)f->boost_allowed;p16(p+offset+2,f->target.address);p32(p+offset+4,(uint32_t)lround(f->target.frequency*1000));p16(p+offset+8,(int)lround(f->target.q*1000));p16(p+offset+10,f->current);p16(p+offset+12,r->preview.proposed[j][b]);p16(p+offset+14,r->preview.requested[b]);p16(p+offset+16,level(r->preview.noise_music[b]));p16(p+offset+18,level(r->preview.combination_error[b]));p16(p+offset+20,(int)lround(f->target.original_gain*100));offset+=24;}
 for(unsigned k=0;k<256;++k)for(unsigned j=0;j<2;++j){p16(p+offset,level(r->preview.change[j][k]));offset+=2;}
 for(unsigned k=0;k<257;++k){p16(p+offset,level(r->preview.predicted[k]));p16(p+offset+2,level(r->preview.measured[k]));p16(p+offset+4,level(r->preview.ratio[k]));p16(p+offset+6,level(r->preview.residual[k]));offset+=8;}
 for(unsigned b=0;b<10;++b){p16(p+offset,level(r->preview.band_predicted[b]));p16(p+offset+2,level(r->preview.band_measured[b]));p16(p+offset+4,level(r->preview.noise_music[b]));p16(p+offset+6,level(r->preview.combination_error[b]));p[offset+8]=r->preview.band_state[b];offset+=12;}
 uint32_t hash=scott_capture_hash(p,RESEARCH_BYTES);
 portENTER_CRITICAL(&guard);bool same=r->context.ready&&r->context.serial==r->snapshot.serial;
 working=false;status[0]=1;status[1]=(uint8_t)((ok||r->preview.analysis_ready)&&same&&scott_ble_epoch()==epoch?2:3);status[2]=(uint8_t)(same?r->preview.error:ACOUSTIC_STALE);status[3]=(uint8_t)g;p32(status+4,id);p32(status+8,r->snapshot.generation);p32(status+12,r->snapshot.revision);p32(status+16,RESEARCH_BYTES);p32(status+20,hash);for(unsigned i=0;i<3;++i)p32(status+24+i*4,r->captures[i].data.id);p32(status+36,r->snapshot.serial);status[40]=(uint8_t)op;portEXIT_CRITICAL(&guard);
}
void scott_research_status(uint8_t p[RESEARCH_STATUS]){portENTER_CRITICAL(&guard);memcpy(p,status,RESEARCH_STATUS);if(!r){p[1]=3;p[2]=ACOUSTIC_MISSING;}portEXIT_CRITICAL(&guard);}
bool scott_research_select(const uint8_t *p,size_t n){if(!r||n!=8||p[0]!=1||p[1]!=4||p[2]>=RESEARCH_PAGES||p[3])return false;portENTER_CRITICAL(&guard);bool ok=status[1]==2&&u32(p+4)==u32(status+4);if(ok)selected=p[2];portEXIT_CRITICAL(&guard);return ok;}
void scott_research_chunk(uint8_t p[RESEARCH_PACKET]){memset(p,0,RESEARCH_PACKET);portENTER_CRITICAL(&guard);if(r&&status[1]==2){unsigned start=selected*128,count=RESEARCH_BYTES-start;if(count>128)count=128;p[0]=1;p[1]=selected;p[2]=(uint8_t)count;p[3]=2;memcpy(p+4,status+4,4);p32(p+8,scott_capture_hash(r->blob+start,count));memcpy(p+16,r->blob+start,count);}portEXIT_CRITICAL(&guard);}
