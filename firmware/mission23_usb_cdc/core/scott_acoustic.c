#include "scott_acoustic.h"
#include <math.h>
#include <string.h>
static double raw_word(const uint8_t *p){uint32_t v=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];return (double)(int32_t)v/16777216.0;}
static double db(const uint8_t *p,double hz){double w=6.283185307179586*hz/48000,c=cos(w),s=sin(w),c2=cos(2*w),s2=sin(2*w),b2=raw_word(p),b1=raw_word(p+4),b0=raw_word(p+8),a2=-raw_word(p+12),a1=-raw_word(p+16);double n=hypot(b0+b1*c+b2*c2,b1*s+b2*s2),d=hypot(1+a1*c+a2*c2,a1*s+a2*s2);return n>0&&d>0?20*log10(n/d):NAN;}
static bool power_value(float level,double *power){
 if(isnan(level)||level==INFINITY)return false;
 *power=level==-INFINITY?0:pow(10,level/10.0);return isfinite(*power)&&*power>=0;
}
static float power_db(double p){return p>0?(float)(10*log10(p)):NAN;}
static bool region_power(const scott_capture_result_t *c,double hz,double *power){
 if(!c||!power||!isfinite(hz)||hz<=0||hz>=8000||c->state!=MIC_COMPLETE||c->rate!=16000||c->samples!=48000||!c->windows||c->clipped)return false;
 double sum=0;unsigned bins=0;
 for(unsigned k=1;k<256;++k){double f=(double)k*c->rate/512;if(f<hz/sqrt(2.0)||f>hz*sqrt(2.0))continue;double p;if(!power_value(c->spectrum_dbfs[k],&p))return false;sum+=p;++bins;}
 if(!bins)return false;
 *power=sum;return true;
}
bool scott_acoustic_region(const scott_capture_result_t *c,double hz,double *power){return region_power(c,hz,power)&&*power>1e-12;}
static void analyse_mixture(const acoustic_capture_t a[3],acoustic_preview_t *r){
 r->analysis_ready=true;
 for(unsigned k=1;k<256;++k){double pa,pb,pc;if(!power_value(a[0].data.spectrum_dbfs[k],&pa)||!power_value(a[1].data.spectrum_dbfs[k],&pb)||!power_value(a[2].data.spectrum_dbfs[k],&pc))continue;
  r->predicted[k]=power_db(pa+pb);r->measured[k]=power_db(pc);
  if(pa>1e-12&&pb>1e-12)r->ratio[k]=(float)(10*log10(pa/pb));
  if(pa+pb>1e-12&&pc>1e-12)r->residual[k]=(float)(10*log10(pc/(pa+pb)));
 }
 for(unsigned b=0;b<10;++b){if(scott_manual_hz[b]>=8000)continue;double pa,pb,pc;
  if(!region_power(&a[0].data,scott_manual_hz[b],&pa)||!region_power(&a[1].data,scott_manual_hz[b],&pb)||!region_power(&a[2].data,scott_manual_hz[b],&pc)){r->band_state[b]=ACOUSTIC_BAND_INVALID;++r->contradictory;continue;}
  r->band_predicted[b]=power_db(pa+pb);r->band_measured[b]=power_db(pc);
  if(pa+pb<=1e-12){r->band_state[b]=pc<=1e-12?ACOUSTIC_BAND_SILENT:ACOUSTIC_BAND_CONTRADICTORY;if(pc>1e-12)++r->contradictory;continue;}
  if(pc<=1e-12){r->band_state[b]=ACOUSTIC_BAND_CONTRADICTORY;++r->contradictory;continue;}
  double error=10*log10(pc/(pa+pb));r->combination_error[b]=(float)error;
  if(pb<=1e-12){r->band_state[b]=fabs(error)>3?ACOUSTIC_BAND_CONTRADICTORY:ACOUSTIC_BAND_NO_REFERENCE;if(fabs(error)>3)++r->contradictory;continue;}
  ++r->compared;
  if(pa>1e-12)r->noise_music[b]=(float)(10*log10(pa/pb));
  if(fabs(error)>3){r->band_state[b]=ACOUSTIC_BAND_CONTRADICTORY;++r->contradictory;continue;}
  ++r->consistent;
  r->band_state[b]=pa>1e-12&&r->noise_music[b]>=-10?ACOUSTIC_BAND_MASKING:ACOUSTIC_BAND_MUSIC;
 }
 r->confidence=r->consistent>=3&&!r->contradictory?1:0;
}
static bool curve(const acoustic_context_t *c,unsigned g,unsigned j,const uint8_t words[10][20],double hz,double *total,double *change){
 *total=*change=0;
 for(unsigned b=0;b<10;++b){const acoustic_filter_t *f=&c->filters[g*2+j][b];if(!f->usable)continue;double proposed=db(words[b],hz),base=db(f->baseline,hz),current=db(f->live,hz);if(!isfinite(proposed)||!isfinite(base)||!isfinite(current))return false;*total+=proposed-base;*change+=proposed-current;}
 return isfinite(*total)&&isfinite(*change);
}
bool scott_acoustic_generate(const acoustic_capture_t a[3],const acoustic_context_t *c,unsigned g,uint32_t epoch,bool demo,acoustic_preview_t *r){
 memset(r,0,sizeof(*r));r->group=g;r->demo=demo;r->error=ACOUSTIC_MISSING;
 for(unsigned b=0;b<10;++b)r->noise_music[b]=r->combination_error[b]=r->band_predicted[b]=r->band_measured[b]=NAN;
 for(unsigned k=0;k<257;++k)r->predicted[k]=r->measured[k]=r->ratio[k]=r->residual[k]=NAN;
 for(unsigned j=0;j<2;++j)for(unsigned k=0;k<256;++k)r->change[j][k]=NAN;
 if(!c||!c->ready||g>=3){r->error=ACOUSTIC_STALE;return false;}
 r->generation=c->generation;r->revision=c->revision;
 if(!demo){for(unsigned i=0;i<3;++i){r->capture_ids[i]=a[i].data.id;if(!a[i].valid)return false;if(a[i].epoch!=epoch||a[i].generation!=c->generation||a[i].revision!=c->revision||memcmp(a[i].xml,c->xml,32)){r->error=ACOUSTIC_STALE;return false;}if(a[i].data.state!=MIC_COMPLETE||a[i].data.clipped||a[i].data.samples!=48000||!isfinite(a[i].data.rms)||!isfinite(a[i].data.peak)||!isfinite(a[i].data.dc)||a[i].data.rms<0||a[i].data.rms>1||a[i].data.peak<0||a[i].data.peak>1||fabsf(a[i].data.dc)>1){r->error=ACOUSTIC_INVALID;return false;}}}
 if(!demo)analyse_mixture(a,r);
 for(unsigned b=0;b<10;++b){
  if(demo){r->requested[b]=(int16_t)(b==1?50:b==2?200:b==3?75:0);}
  else if(r->band_state[b]==ACOUSTIC_BAND_MASKING){double gain=fmax(0,fmin(2,(r->noise_music[b]+10)*0.1));r->requested[b]=(int16_t)(floor(gain*4)*25);}
  for(unsigned j=0;j<2;++j){const acoustic_filter_t *f=&c->filters[g*2+j][b];if(!f->usable)continue;r->quality[j][b]=(uint8_t)(f->approx?2:1);r->proposed[j][b]=f->current;int desired=r->requested[b];if(desired>0&&f->boost_allowed){int total=f->current+desired;r->proposed[j][b]=(int16_t)(total>200?200:total);}}
 }
 if(!demo&&!r->consistent){r->error=ACOUSTIC_INCONSISTENT;return false;}
 // Regional consistency is a heuristic, not calibrated statistical confidence.
 unsigned mapped=0;
 for(unsigned j=0;j<2;++j){unsigned available=0;for(unsigned b=0;b<10;++b)available+=r->quality[j][b]!=0;if(!available)continue;mapped+=available;
  bool accepted=false;uint8_t words[10][20];
  // Reduce additions toward the current verified state until both aggregate bounds pass.
  for(unsigned attempt=0;attempt<10&&!accepted;++attempt){accepted=true;
   for(unsigned b=0;b<10;++b){const acoustic_filter_t *f=&c->filters[g*2+j][b];if(f->usable&&!scott_manual_coefficients(f->target.frequency,f->target.q,f->target.original_gain+r->proposed[j][b]/100.0,words[b])){r->error=ACOUSTIC_LIMIT;return false;}}
   for(unsigned k=0;k<286;++k){double hz=k<256?20*pow(1000.0,k/255.0):c->filters[g*2+j][(k-256)/3].target.frequency*exp(((int)((k-256)%3)-1)*0.02);if(hz<=0)continue;double total,change;if(!curve(c,g,j,(const uint8_t (*)[20])words,hz,&total,&change)||total < -6.0001||total>3.0001){accepted=false;break;}}
   if(!accepted)for(unsigned b=0;b<10;++b){int16_t current=c->filters[g*2+j][b].current;if(r->proposed[j][b]>current)r->proposed[j][b]=(int16_t)(r->proposed[j][b]-25<current?current:r->proposed[j][b]-25);}
  }
  if(!accepted){r->error=ACOUSTIC_LIMIT;return false;}
  for(unsigned k=0;k<256;++k){double total,change;if(!curve(c,g,j,(const uint8_t (*)[20])words,20*pow(1000.0,k/255.0),&total,&change)){r->error=ACOUSTIC_LIMIT;return false;}r->change[j][k]=(float)change;}
 }
 if(!mapped){r->error=ACOUSTIC_NO_MAPPING;return false;}
 r->valid=true;r->error=ACOUSTIC_OK;return true;
}
