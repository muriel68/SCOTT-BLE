#include "scott_manual.h"
#include "scott_link.h"
#include "scott_eq_catalog.h"
#include <math.h>
#include <string.h>
const double scott_manual_hz[10]={31.5,63,125,250,500,1000,2000,4000,8000,16000};
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static void put32(uint8_t *p,uint32_t v) { for (int i=3;i>=0;--i) { p[i]=(uint8_t)v; v>>=8; } }
static bool stable(double a1,double a2) { return isfinite(a1)&&isfinite(a2)&&fabs(a2)<1&&1+a1+a2>0&&1-a1+a2>0; }
bool scott_manual_coefficients(double f,double q,double g,uint8_t out[20])
{
 if (!out||!isfinite(f)||f<=0||f>=24000||!isfinite(q)||q<0.1||q>20||!isfinite(g)||g < -35||g>24) return false;
 double v[5]={0,0,1,0,0};
 if (g!=0) {
  double a=pow(10,g/40),w=2*3.14159265358979323846*f/48000,alpha=sin(w)/(2*q),a0=1+alpha/a;
  v[0]=(1-alpha*a)/a0; v[1]=-2*cos(w)/a0; v[2]=(1+alpha*a)/a0;
  v[3]=-(1-alpha/a)/a0; v[4]=-v[1];
 }
 if (!stable(-v[4],-v[3])) return false;
 for (unsigned i=0;i<5;++i) {
  double s=trunc(v[i]*16777216.0);
  if (!isfinite(s)||s<INT32_MIN||s>INT32_MAX) return false;
  put32(out+4*i,(uint32_t)(int32_t)s);
 }
 return stable(-(double)(int32_t)u32(out+16)/16777216.0,-(double)(int32_t)u32(out+12)/16777216.0);
}
static unsigned members(const scott_manual_t *m) { return m->slots[m->current].member[1].target.verified?2:1; }
bool scott_manual_decode(const uint8_t *p,size_t n,manual_command_t *c)
{
 if (!p||!c||n!=16||(p[0]!=1&&p[0]!=2)||p[1]<1||p[1]>3||p[2]>=3||p[3]>=10||p[6]||p[7]) return false;
 *c=(manual_command_t){p[1],p[2],p[3],(int16_t)((unsigned)p[4]<<8|p[5]),u32(p+8),u32(p+12)};
 return c->sequence!=0&&((c->op==1&&c->gain>=-600&&c->gain<=200)||(c->op!=1&&c->gain==0));
}
void scott_manual_init(scott_manual_t *m,bool enabled) { memset(m,0,sizeof(*m)); m->enabled=enabled; }
void scott_manual_fail(scott_manual_t *m,manual_error_t e)
{
 m->fault=true; m->healthy=false;
 for (unsigned i=0;i<30;++i) {
  manual_slot_t *s=&m->slots[i];
  if (s->pending||(m->active&&m->current==i)) {
   s->value.status=MANUAL_UNCERTAIN; s->value.error=e; s->value.confirmed_known=false;
   for(unsigned j=0;j<2;++j)if(s->member[j].target.verified&&s->verification[j]!=VERIFY_READBACK_MATCH&&s->verification[j]!=VERIFY_READBACK_MISMATCH)s->verification[j]=VERIFY_UNCERTAIN;
  }
  s->pending=false;
 }
 m->active=m->waiting=false; m->resetting=false;
}
void scott_manual_session(scott_manual_t *m,uint32_t gen,bool healthy,bool connected)
{
 if (gen!=m->generation) {
  bool enabled=m->enabled; scott_manual_init(m,enabled); m->generation=gen;
 }
 if (!healthy&&m->healthy) scott_manual_fail(m,MANUAL_SESSION);
 if (!connected&&m->connected) {
  for (unsigned i=0;i<30;++i) if (m->slots[i].pending) {
   m->slots[i].pending=false; m->slots[i].value.status=MANUAL_REJECTED; m->slots[i].value.error=MANUAL_DISCONNECTED;
  }
  // An in-flight verified operation is allowed to finish; no blind restore on BLE loss.
  m->last_sequence=0;
 }
 m->healthy=healthy&&!m->fault; m->connected=connected;
}
// Exact named EQ stage starts from the pinned map, not arbitrary register access.
static bool eq_address(uint16_t a)
{
 const uint16_t eq1[]={0x1252,0x129d,0x12e8,0x1333,0x137e,0x13c9};
 const uint16_t eq2[]={0x145f,0x14af,0x14ff,0x154f,0x159f,0x15ef};
 for (unsigned i=0;i<6;++i) if ((a>=eq1[i]&&a<eq1[i]+75&&(a-eq1[i])%5==0)||
  (a>=eq2[i]&&a<eq2[i]+80&&(a-eq2[i])%5==0)) return true;
 return false;
}
static bool output_address(uint16_t a,unsigned output)
{
 const uint16_t e1[]={0x1252,0x129d,0x12e8,0x1333,0x137e,0x13c9};
 const uint16_t e2[]={0x145f,0x14af,0x14ff,0x154f,0x159f,0x15ef};
 return output<6&&((a>=e1[output]&&a<e1[output]+75)||(a>=e2[output]&&a<e2[output]+80));
}
bool scott_manual_bind(scott_manual_t *m,unsigned g,unsigned b,unsigned member,manual_target_t t)
{
 uint8_t original[20];
 if (g>=3||b>=10||member>=2||m->active||!m->healthy||!t.verified||!eq_address(t.address)||!output_address(t.address,g*2+member)||
  t.original_gain<=-35||!isfinite(t.min_hz)||!isfinite(t.max_hz)||t.min_hz<=0||t.max_hz>20000||t.min_hz>t.frequency||t.frequency>t.max_hz||
  !scott_manual_coefficients(t.frequency,t.q,t.original_gain,original)) return false;
 for (unsigned i=0;i<30;++i) for (unsigned j=0;j<2;++j)
  if (m->slots[i].member[j].target.verified&&m->slots[i].member[j].target.address==t.address) return false;
 m->slots[g*10+b].member[member].target=t; return true;
}
bool scott_manual_bind_saved(scott_manual_t *m,const scott_response_model_t *model,
 unsigned g,unsigned b,unsigned member,unsigned xml_index,unsigned filter_index,
 uint16_t address,double low,double high,bool approved)
{
 if (!model||!model->ready||!model->loaded||model->generation!=m->generation||!approved||b>=10||filter_index>=30||
  !isfinite(low)||!isfinite(high)||low<=0||high>20000||low>high) return false;
 const scott_response_output_t *o=NULL;
 for (unsigned i=0;i<model->output_count;++i) if (model->outputs[i].xml_index==xml_index) o=&model->outputs[i];
 if (!o||!o->eq_computable||o->eq_bypass!=0||o->extra_processing||filter_index>=o->filter_count) return false;
 const scott_response_filter_t *f=&o->filters[filter_index];
 if (f->bypass!=0||!(f->present&RESPONSE_HAS_TYPE)||(f->type!=1&&f->type!=17)) return false;
 double frequency=scott_manual_hz[b],q=1,gain=0;
 if (f->type==17) {
  if ((f->present&15)!=15||fabs(f->frequency_hz-frequency)>0.01) return false;
  q=f->q; gain=f->gain_or_slope; // Hold f/Q; never move an installation correction to fit the UI.
 }
 for (unsigned i=0;i<o->filter_count;++i) {
  const scott_response_filter_t *c=&o->filters[i];
  if (!(c->present&RESPONSE_HAS_TYPE)||c->type<9||c->type>16) continue;
  if (c->bypass==1||((c->present&RESPONSE_HAS_G)&&c->gain_or_slope==0)) continue;
  if (c->bypass!=0||(c->present&(RESPONSE_HAS_F|RESPONSE_HAS_G))!=(RESPONSE_HAS_F|RESPONSE_HAS_G)||
   !isfinite(c->frequency_hz)||c->frequency_hz<=0||c->gain_or_slope>=0) return false;
  if (c->type%2==0) { if (low<c->frequency_hz) low=c->frequency_hz; }
  else if (high>c->frequency_hz) high=c->frequency_hz;
 }
 // Cutoff intersection is a conservative eligibility screen, not speaker safety proof.
 manual_target_t target={true,address,frequency,q,gain,low,high};
 return scott_manual_bind(m,g,b,member,target);
}
bool scott_manual_allocate(scott_manual_t *m,const scott_response_model_t *model)
{
 if (!m->enabled||m->allocated||!m->healthy||m->active||!model||!model->loaded||!model->ready||model->generation!=m->generation) return false;
 m->allocated=true; bool any=false;
 for (unsigned output=0;output<6;++output) {
  const scott_response_output_t *o=NULL;
  for (unsigned i=0;i<model->output_count;++i) if (model->outputs[i].xml_index==9+output) o=&model->outputs[i];
  if (!o||o->eq_bypass!=0||o->enabled!=1||o->filter_count<32) continue;
  bool used[30]={false};
  for(unsigned i=0;i<30;++i) {
   const scott_response_filter_t *f=&o->filters[i];
   if(f->bypass==0&&(f->type==1||(f->type==17&&(f->present&RESPONSE_HAS_G)&&f->gain_or_slope==0))) ++m->free_stages[output];
   else ++m->occupied_stages[output];
  }
  for (unsigned band=0;band<10;++band) {
   int selected=-1; double best=1e9; bool neutral=false;
   for (unsigned i=0;i<30;++i) {
    const scott_response_filter_t *f=&o->filters[i];
    if(used[i]||f->bypass!=0||!(f->present&RESPONSE_HAS_TYPE)) continue;
    bool empty=f->type==1||(f->type==17&&(f->present&RESPONSE_HAS_G)&&f->gain_or_slope==0);
    if(!empty) continue;
    double score=1+i/1000.0;
    if((f->present&RESPONSE_HAS_F)&&fabs(f->frequency_hz-scott_manual_hz[band])<0.01) score=i/1000.0;
    if(score<best) { selected=(int)i;best=score;neutral=true; }
   }
   if(selected<0) {
    // No spare SOS: best valid approximation is attenuation at an existing fixed f/Q.
    // Within one sixth octave only; never move/flatten an expert correction to fake a new band.
    for(unsigned i=0;i<30;++i) {
     const scott_response_filter_t *f=&o->filters[i];
     if(used[i]||f->bypass!=0||f->type!=17||(f->present&15)!=15||f->gain_or_slope<=-29||f->gain_or_slope>24||
       f->frequency_hz<20||f->frequency_hz>20000||f->q<0.1||f->q>20) continue;
     double distance=fabs(log(f->frequency_hz/scott_manual_hz[band]));
     if(distance<=log(2.0)/6&&distance<best) {selected=(int)i;best=distance;neutral=false;}
    }
   }
   if(selected<0) continue;
   const scott_response_filter_t *f=&o->filters[selected];
   manual_target_t t={true,scott_eq_stage[output][selected],neutral?scott_manual_hz[band]:f->frequency_hz,
    neutral?1:f->q,neutral?0:f->gain_or_slope,20,20000};
   if(scott_manual_bind(m,output/2,band,output%2,t)) {used[selected]=true;++m->allocated_stages[output];any=true;}
  }
 }
 return any;
}
void scott_manual_mapping(const scott_manual_t *m,unsigned g,uint8_t data[MANUAL_MAPPING_BYTES])
{
 memset(data,0,MANUAL_MAPPING_BYTES); if(g>=3)return;
 data[0]=2;data[1]=(uint8_t)g;put32(data+2,m->generation);uint16_t mask=scott_manual_available(m,g);data[6]=(uint8_t)(mask>>8);data[7]=(uint8_t)mask;
 for(unsigned b=0;b<10;++b)for(unsigned j=0;j<2;++j) {
  const manual_member_t *v=&m->slots[g*10+b].member[j];const manual_target_t *t=&v->target;uint8_t *d=data+8+(b*2+j)*16;
  if(!t->verified)continue;
  d[0]=(uint8_t)(t->address>>8);d[1]=(uint8_t)t->address;put32(d+2,(uint32_t)llround(t->frequency*1000));
  uint16_t q=(uint16_t)lround(t->q*1000);d[6]=(uint8_t)(q>>8);d[7]=(uint8_t)q;
  int16_t gain=(int16_t)lround(t->original_gain*100);d[8]=(uint8_t)((uint16_t)gain>>8);d[9]=(uint8_t)gain;
  d[10]=(uint8_t)(1|(t->original_gain!=0?2:0)|((t->original_gain!=0||fabs(t->frequency-scott_manual_hz[b])>0.01||fabs(t->q-1)>0.001)?4:0)|(v->baseline?8:0));
  d[12]=(uint8_t)(9+g*2+j);
  for(unsigned k=0;k<30;++k)if(scott_eq_stage[g*2+j][k]==t->address)d[11]=(uint8_t)k;
 }
}
uint16_t scott_manual_available(const scott_manual_t *m,unsigned g)
{
 if (m->inspection_busy||g>=3||!m->enabled||!m->healthy||m->fault) return 0;
 uint16_t mask=0; for (unsigned b=0;b<10;++b) if (m->slots[g*10+b].member[0].target.verified&&(g==2||m->slots[g*10+b].member[1].target.verified)) mask|=(uint16_t)(1u<<b);
 return mask;
}
static bool reject(scott_manual_t *m,manual_slot_t *s,manual_error_t e)
{ if(!(m->active&&s==&m->slots[m->current]))for(unsigned j=0;j<2;++j)s->verification[j]=s->member[j].target.verified?VERIFY_REJECTED:VERIFY_UNSUPPORTED;
 s->pending=false; s->value.status=MANUAL_REJECTED; s->value.error=e; ++m->rejected; return false; }
bool scott_manual_command(scott_manual_t *m,manual_command_t c,uint64_t now)
{
 if (c.group>=3||c.band>=10) return false;
 manual_slot_t *s=&m->slots[c.group*10+c.band];
 if (c.op==3) return true; // local state query, never USB or sequencing side effect
 s->value.sequence=c.sequence; s->value.requested=c.op==2?0:c.gain; s->value.status=MANUAL_REQUESTED;
 if (!c.sequence||c.sequence<=m->last_sequence) return reject(m,s,MANUAL_SEQUENCE);
 m->last_sequence=c.sequence;
 if (c.generation!=m->generation||!m->healthy||!m->connected||m->fault) return reject(m,s,MANUAL_SESSION);
 if (m->inspection_busy) return reject(m,s,MANUAL_SESSION);
 if (!m->enabled) return reject(m,s,MANUAL_DISABLED);
 if (c.op!=1&&c.op!=2) return reject(m,s,MANUAL_FORMAT);
 if (c.gain>200||c.gain < -600||m->resetting) return reject(m,s,MANUAL_RANGE);
 if (c.op==2) {
  if (m->active) return reject(m,s,MANUAL_SESSION); // reset never interrupts a write
  m->resetting=true; bool any=false;
  for (unsigned i=0;i<30;++i) {
   manual_slot_t *v=&m->slots[i]; v->pending=false;
   bool modified=false;
   for (unsigned j=0;j<2;++j) if (v->member[j].baseline&&memcmp(v->member[j].last,v->member[j].original,20)) modified=true;
   if (!modified) { v->reset=false;v->value.sequence=c.sequence;v->value.requested=0;v->value.status=MANUAL_UNCHANGED;v->value.error=MANUAL_OK; }
   if (modified) { any=true; v->pending=true; v->reset=true; v->queued_ms=now;v->received_ms=now; v->value.sequence=c.sequence; v->value.requested=0; v->value.status=MANUAL_PENDING; }
  }
  if (!any) m->resetting=false; // Already unchanged: no write, no claim of a new live verification.
  return true;
 }
 if (!(scott_manual_available(m,c.group)&(1u<<c.band))) return reject(m,s,MANUAL_UNAVAILABLE);
 if (s->pending) ++m->coalesced;
 if(!(m->active&&m->current==(unsigned)c.group*10+c.band)){s->progress_sequence=c.sequence;for(unsigned j=0;j<2;++j)s->verification[j]=s->member[j].target.verified?VERIFY_REQUESTED:VERIFY_UNSUPPORTED;}
 s->pending=true; s->reset=false; s->queued_ms=now;s->received_ms=now; s->value.status=MANUAL_PENDING; s->value.error=MANUAL_OK; return true;
}
static double word(const uint8_t *p) { return (double)(int32_t)u32(p)/16777216.0; }
static double magnitude(const uint8_t *v,double c,double ss,double c2,double s2)
{
 double b0=word(v+8),b1=word(v+4),b2=word(v),a1=-word(v+16),a2=-word(v+12);
 double n=hypot(b0+b1*c+b2*c2,b1*ss+b2*s2),d=hypot(1+a1*c+a2*c2,a1*ss+a2*s2);
 return n>0&&d>0?n/d:NAN;
}
static bool envelope(scott_manual_t *m)
{
 unsigned group=m->current/10;uint8_t originals[2][10][20];
 for(unsigned j=0;j<members(m);++j)for(unsigned b=0;b<10;++b) {
  manual_member_t *v=&m->slots[group*10+b].member[j];if(!v->target.verified)continue;
  if(v->baseline)memcpy(originals[j][b],v->original,20);
  else if(!scott_manual_coefficients(v->target.frequency,v->target.q,v->target.original_gain,originals[j][b]))return false;
 }
 for (unsigned member=0;member<members(m);++member) for (unsigned k=0;k<286;++k) {
  double hz=k<256?20*exp(log(1000.0)*k/255.0):(m->slots[group*10+(k-256)/3].member[member].target.verified?
   m->slots[group*10+(k-256)/3].member[member].target.frequency*exp(((int)((k-256)%3)-1)*0.02):scott_manual_hz[(k-256)/3]);
  double w=2*3.14159265358979323846*hz/48000,c=cos(w),ss=sin(w),c2=cos(2*w),s2=sin(2*w),ratio=1;
  for (unsigned b=0;b<10;++b) {
   unsigned idx=group*10+b; manual_member_t *v=&m->slots[idx].member[member];
   if (!v->target.verified) continue;
   const uint8_t *original=originals[member][b];
   const uint8_t *target=idx==m->current?v->proposed:(v->baseline?v->last:original);
   if(memcmp(target,original,20))ratio*=magnitude(target,c,ss,c2,s2)/magnitude(original,c,ss,c2,s2);
  }
  double delta=20*log10(ratio);
  if (!isfinite(delta)||delta < -6.0001||delta>3.0001) return false;
 }
 return true; // Sampled numerical screen, not a certified continuous-frequency bound.
}
static void finish(scott_manual_t *m,uint64_t now)
{
 manual_slot_t *s=&m->slots[m->current];
 s->value.status=s->pending?MANUAL_PENDING:MANUAL_CONFIRMED; s->value.error=MANUAL_OK;
 // The operation's frozen target, not a newer coalesced request.
 s->value.confirmed=m->operation_gain;
 if (!s->pending) { s->value.sequence=m->operation_sequence; s->value.requested=m->operation_gain; }
 m->active=false; m->next_ms=now+100;
 s->value.latency=(uint32_t)(now-m->started_ms);
}
size_t scott_manual_next(scott_manual_t *m,uint64_t now,uint8_t out[30])
{
 if(m->inspection_busy)return 0;
 if (!m->enabled||!m->healthy||m->fault||m->waiting||now<m->next_ms) return 0;
 if (!m->active) {
  if (!m->connected&&!m->resetting) return 0;
  unsigned i; for (i=0;i<30;++i) if (m->slots[i].pending&&(m->resetting||now-m->slots[i].queued_ms>=60)) break;
  if (i==30) { m->resetting=false; return 0; }
  manual_slot_t *s=&m->slots[i];
  m->operation_gain=s->value.requested; m->operation_sequence=s->value.sequence;
  s->queue_ms=(uint32_t)(now-s->received_ms);memset(s->ack_ms,0,sizeof(s->ack_ms));memset(s->read_ms,0,sizeof(s->read_ms));
  m->current=i; m->member=0; m->phase=0; m->started_ms=s->queued_ms;
  for (unsigned j=0;j<members(m);++j) {
   manual_member_t *v=&s->member[j];
   if (!v->target.verified||(s->reset&&!v->baseline)) { reject(m,s,MANUAL_BASELINE); s->pending=false; return 0; }
   if (s->reset) memcpy(v->proposed,v->original,20);
   else if (s->value.requested==0&&v->baseline) memcpy(v->proposed,v->original,20);
   else if (!scott_manual_coefficients(v->target.frequency,v->target.q,v->target.original_gain+s->value.requested/100.0,v->proposed)) {
    reject(m,s,MANUAL_LIMIT); s->pending=false; return 0;
   }
  }
  if (!envelope(m)) { reject(m,s,MANUAL_LIMIT); s->pending=false; return 0; }
  s->value.confirmed_known=false; s->value.verified_mask=0; s->pending=false; m->active=true;
  s->progress_sequence=m->operation_sequence;for(unsigned j=0;j<2;++j)s->verification[j]=s->member[j].target.verified?VERIFY_REQUESTED:VERIFY_UNSUPPORTED;
 }
 manual_member_t *v=&m->slots[m->current].member[m->member];
 memset(out,0,30); size_t n;
 if (m->phase==1) {
  m->slots[m->current].verification[m->member]=VERIFY_SENT;
  n=30; out[0]=0x42; out[1]=0x1a; out[2]=0xe5; out[3]=1; out[4]=3; out[6]=1;
  out[7]=(uint8_t)(v->target.address>>8); out[8]=(uint8_t)v->target.address; memcpy(out+9,v->proposed,20);
 } else {
  n=29; out[0]=0x42; out[1]=0x19; out[2]=0xe6; out[3]=1; out[4]=2;
  out[6]=(uint8_t)(v->target.address>>8); out[7]=(uint8_t)v->target.address;
 }
 for (size_t i=4;i<n-1;++i) out[n-1]=(uint8_t)(out[n-1]+out[i]);
 m->slots[m->current].spacing_ms=m->last_accept_ms?(uint32_t)(now-m->last_accept_ms):0;m->tx_ms=now;
 m->used=0; m->waiting=true; m->tx_issued=true; m->deadline=now+2000; ++m->transactions; return n;
}
bool scott_manual_receive(scott_manual_t *m,const uint8_t *p,size_t n,uint64_t now)
{
 size_t expected=m->phase==1?10:29;
 if (!m->waiting||now>=m->deadline||!p||!n||n>expected-m->used) { scott_manual_fail(m,MANUAL_RESPONSE); return false; }
 memcpy(m->rx+m->used,p,n); m->used+=n;
 if (m->used==expected) {
  manual_member_t *v=&m->slots[m->current].member[m->member]; uint8_t *f=m->rx;
  bool ok=scott_frame_valid(f,expected,0x43);
  if (m->phase==1) ok=ok&&f[4]==3&&f[5]==0&&f[6]==1&&f[7]==v->target.address>>8&&f[8]==(uint8_t)v->target.address;
  else ok=ok&&f[4]==2&&f[5]==0&&f[6]==v->target.address>>8&&f[7]==(uint8_t)v->target.address;
  if (!ok) { scott_manual_fail(m,MANUAL_RESPONSE); return false; }
  m->frame_ms=now;
 }
 return true;
}
void scott_manual_tick(scott_manual_t *m,uint64_t now)
{
 if (m->waiting&&now>=m->deadline) scott_manual_fail(m,MANUAL_TIMEOUT);
}
bool scott_manual_accept(scott_manual_t *m,uint32_t gen,bool healthy,uint64_t now)
{
 if (!m->waiting) return false;
 if (!healthy||gen!=m->generation) { scott_manual_fail(m,MANUAL_SESSION); return false; }
 if (now>=m->deadline) { scott_manual_fail(m,MANUAL_TIMEOUT); return false; }
 if (m->used!=(m->phase==1?10u:29u)||now<m->frame_ms||now-m->frame_ms<20) return false;
 m->waiting=false;m->last_accept_ms=now; m->next_ms=now+100;
 manual_slot_t *s=&m->slots[m->current]; manual_member_t *v=&s->member[m->member];
 if (m->phase==0) {
  uint8_t predicted[20];
  if ((!v->baseline&&(!scott_manual_coefficients(v->target.frequency,v->target.q,v->target.original_gain,predicted)||memcmp(predicted,m->rx+8,20)))||
   (v->baseline&&memcmp(v->last,m->rx+8,20))) { scott_manual_fail(m,MANUAL_BASELINE); return false; }
  if (!v->baseline) { memcpy(v->original,m->rx+8,20); memcpy(v->last,v->original,20); v->baseline=true; }
  // Both members are read and validated before the first write.
  if (++m->member==members(m)) { m->member=0; m->phase=1; }
 } else if (m->phase==1) {s->ack_ms[m->member]=(uint32_t)(now-m->tx_ms);s->verification[m->member]=VERIFY_WRITE_ACK;m->phase=2;}
 else {
  s->read_ms[m->member]=(uint32_t)(now-m->tx_ms);
  if (memcmp(v->proposed,m->rx+8,20)) { s->verification[m->member]=VERIFY_READBACK_MISMATCH; scott_manual_fail(m,MANUAL_BASELINE); return false; }
  memcpy(v->last,m->rx+8,20); s->verification[m->member]=VERIFY_READBACK_MATCH;++m->verified_revision;m->output_revision[m->current/10*2+m->member]=m->verified_revision; s->value.verified_mask|=(uint8_t)(1u<<m->member);
  if (++m->member==members(m)) {
   // Derive confirmed delta from the frozen proposal bookkeeping, retained separately below.
   s->value.confirmed_known=true;
   finish(m,now);
  } else m->phase=1;
 }
 return !m->fault;
}
void scott_manual_telemetry(const scott_manual_t *m,unsigned g,unsigned b,uint8_t out[20])
{
 memset(out,0,20); if (g>=3||b>=10) return;
 const manual_value_t *v=&m->slots[g*10+b].value;
 out[0]=2; out[1]=(uint8_t)v->status; out[2]=(uint8_t)g; out[3]=(uint8_t)b; put32(out+4,v->sequence);
 out[8]=(uint8_t)((uint16_t)v->requested>>8); out[9]=(uint8_t)v->requested;
 out[10]=(uint8_t)((uint16_t)v->confirmed>>8); out[11]=(uint8_t)v->confirmed;
 put32(out+12,v->latency); out[16]=(uint8_t)v->error; out[17]=v->confirmed_known; out[18]=(uint8_t)((m->active?128:0)|v->verified_mask); out[19]=m->fault;
}

void scott_manual_progress(const scott_manual_t *m,unsigned g,unsigned b,uint8_t out[32]){
 memset(out,0,32);scott_manual_telemetry(m,g,b,out);out[0]=3;if(g>=3||b>=10)return;
 const manual_slot_t *s=&m->slots[g*10+b];
 for(unsigned j=0;j<2;++j){const manual_target_t *t=&s->member[j].target;
  out[20+j]=(uint8_t)(t->verified?s->verification[j]:VERIFY_UNSUPPORTED);
  out[22+j]=t->verified?(uint8_t)((t->original_gain!=0||fabs(t->frequency-scott_manual_hz[b])>0.01||fabs(t->q-1)>0.001)?2:1):0;
 }
 put32(out+24,m->verified_revision);put32(out+28,s->progress_sequence);
}

void scott_manual_timing(const scott_manual_t *m,unsigned g,unsigned b,uint8_t out[56]){
 memset(out,0,56);scott_manual_progress(m,g,b,out);out[0]=4;if(g>=3||b>=10)return;
 const manual_slot_t *s=&m->slots[g*10+b];put32(out+32,s->queue_ms);put32(out+36,s->spacing_ms);
 put32(out+40,s->ack_ms[0]);put32(out+44,s->ack_ms[1]);put32(out+48,s->read_ms[0]);put32(out+52,s->read_ms[1]);
}
