#include "scott_pcm.h"
#include <math.h>
#include <string.h>
static bool pin(int n){return n==4||n==5||n==6||n==7||n==15||n==16||n==17||n==18;}
bool scott_mic_config_valid(const scott_mic_config_t *c){return c&&c->pins_confirmed&&c->bench_confirmed&&pin(c->bclk)&&pin(c->ws)&&pin(c->din)&&c->bclk!=c->ws&&c->bclk!=c->din&&c->ws!=c->din&&c->sample_rate>=8000&&c->sample_rate<=48000&&c->duration_ms>=100&&c->duration_ms<=60000&&c->slot<=1;}
float scott_pcm_decode(int32_t slot){uint32_t u=(uint32_t)slot>>8;int32_t v=(u&0x800000)?(int32_t)(u&0x7fffff)-8388608:(int32_t)u;return (float)v/8388608.0f;}
static float db(double value){return value>0?(float)(20*log10(value)):-INFINITY;}
static bool analyse(const int32_t *slots,size_t n,unsigned rate,scott_pcm_workspace_t *w,scott_pcm_result_t *r,bool levels){
 if(!slots||!w||!r||n!=SCOTT_PCM_N||rate<8000||rate>48000)return false;
 memset(r,0,sizeof(*r));r->sample_rate=rate;double sum=0,power=0,ac=0,window_sum=0;float peak=0;
 for(unsigned i=0;i<n;++i){float x=scott_pcm_decode(slots[i]);sum+=x;power+=(double)x*x;if(fabsf(x)>peak)peak=fabsf(x);if(x<=-1||x>=8388607.0f/8388608.0f)++r->clipped;}
 double mean=sum/n;r->dc=(float)mean;r->rms=(float)sqrt(power/n);r->rms_dbfs=db(r->rms);r->peak=peak;
 for(unsigned i=0;i<n;++i){double x=scott_pcm_decode(slots[i])-mean;double window=0.5-0.5*cos(6.2831853071795864769*i/(n-1));w->real[i]=(float)(x*window);w->imag[i]=0;window_sum+=window;ac+=x*x;}
 r->ac_rms=(float)sqrt(ac/n);
 for(unsigned i=1,j=0;i<n;++i){unsigned bit=(unsigned)n>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j){float t=w->real[i];w->real[i]=w->real[j];w->real[j]=t;}}
 for(unsigned length=2;length<=n;length<<=1){double theta=-6.2831853071795864769/length;float base_re=(float)cos(theta),base_im=(float)sin(theta);
  for(unsigned start=0;start<n;start+=length){float re=1,im=0;for(unsigned j=0;j<length/2;++j){unsigned a=start+j,b=a+length/2;float tr=re*w->real[b]-im*w->imag[b],ti=re*w->imag[b]+im*w->real[b];w->real[b]=w->real[a]-tr;w->imag[b]=w->imag[a]-ti;w->real[a]+=tr;w->imag[a]+=ti;float next=re*base_re-im*base_im;im=re*base_im+im*base_re;re=next;}}
 }
 double largest=-1;for(unsigned k=0;k<SCOTT_PCM_BINS;++k){double amplitude=hypot(w->real[k],w->imag[k])/window_sum;if(k&&k<SCOTT_PCM_N/2)amplitude*=2;r->spectrum_power[k]=(float)(amplitude*amplitude);r->spectrum_dbfs[k]=levels?db(amplitude):NAN;if(amplitude>largest){largest=amplitude;r->peak_bin=k;}}
 return true;
}

bool scott_pcm_analyse(const int32_t *s,size_t n,unsigned rate,scott_pcm_workspace_t *w,scott_pcm_result_t *r){return analyse(s,n,rate,w,r,true);}
bool scott_pcm_analyse_linear(const int32_t *s,size_t n,unsigned rate,scott_pcm_workspace_t *w,scott_pcm_result_t *r){return analyse(s,n,rate,w,r,false);}
