#include "scott_spectrum.h"
#include "scott_pcm.h"
#include <math.h>
#include <string.h>
void scott_spectrum_begin(scott_spectrum_t *s){memset(s,0,sizeof(*s));s->reference=-35;s->silent=true;for(unsigned i=0;i<SPECTRUM_BANDS;++i)s->smooth[i]=-100;}
void scott_spectrum_gap(scott_spectrum_t *s){s->used=0;s->skip=0;s->silent=true;memset(s->levels,0,sizeof(s->levels));}
static void transform(scott_spectrum_t *s){
 double mean=0,energy=0,sum=0;for(unsigned i=0;i<SPECTRUM_N;++i){float x=scott_pcm_decode(s->pcm[i]);mean+=x;energy+=(double)x*x;}mean/=SPECTRUM_N;
 for(unsigned i=0;i<SPECTRUM_N;++i){float w=.5f-.5f*cosf(6.28318530718f*i/(SPECTRUM_N-1));sum+=w;s->real[i]=(scott_pcm_decode(s->pcm[i])-(float)mean)*w;s->imag[i]=0;}
 for(unsigned i=1,j=0;i<SPECTRUM_N;++i){unsigned bit=SPECTRUM_N>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j){float t=s->real[i];s->real[i]=s->real[j];s->real[j]=t;}}
 for(unsigned length=2;length<=SPECTRUM_N;length<<=1){float a=-6.28318530718f/length,br=cosf(a),bi=sinf(a);for(unsigned start=0;start<SPECTRUM_N;start+=length){float re=1,im=0;for(unsigned j=0;j<length/2;++j){unsigned x=start+j,y=x+length/2;float tr=re*s->real[y]-im*s->imag[y],ti=re*s->imag[y]+im*s->real[y];s->real[y]=s->real[x]-tr;s->imag[y]=s->imag[x]-ti;s->real[x]+=tr;s->imag[x]+=ti;float nr=re*br-im*bi;im=re*bi+im*br;re=nr;}}}
 float bands[SPECTRUM_BANDS],peak=-100;for(unsigned b=0;b<SPECTRUM_BANDS;++b){float f=31.5f*powf(16000.f/31.5f,(float)b/(SPECTRUM_BANDS-1)),ratio=powf(16000.f/31.5f,.5f/(SPECTRUM_BANDS-1));unsigned lo=(unsigned)ceilf(f/ratio*SPECTRUM_N/SPECTRUM_RATE),hi=(unsigned)floorf(f*ratio*SPECTRUM_N/SPECTRUM_RATE);if(lo<1)lo=1;if(hi<lo)hi=lo;if(hi>SPECTRUM_N/2)hi=SPECTRUM_N/2;double p=0;for(unsigned k=lo;k<=hi;++k)p+=(double)s->real[k]*s->real[k]+(double)s->imag[k]*s->imag[k];p*=4/(sum*sum);bands[b]=p>1e-12?(float)(10*log10(p)):-120;if(bands[b]>peak)peak=bands[b];}
 // Fixed absolute gate plus slow normalisation. Uncalibrated shape; no EQ-axis units.
 s->silent=energy/SPECTRUM_N<1e-8||peak< -75;
 float target=fmaxf(-65,peak+6);s->reference+=(target-s->reference)*.025f;
 // Smooth levels first, then guarantee headroom for every transmitted band.
 // Fast upward reference prevents flat tops on sudden loud input; release stays slow.
 float display_peak=-120;for(unsigned b=0;b<SPECTRUM_BANDS;++b){float target_db=s->silent?-120:bands[b],alpha=target_db>s->smooth[b]?.65f:.16f;s->smooth[b]+=(target_db-s->smooth[b])*alpha;if(s->smooth[b]>display_peak)display_peak=s->smooth[b];}
 if(!s->silent)s->reference=fmaxf(s->reference,display_peak+6);
 for(unsigned b=0;b<SPECTRUM_BANDS;++b){float v=(s->smooth[b]-s->reference+45)/45;if(s->silent)v=0;s->levels[b]=(uint8_t)lroundf(255*fmaxf(0,fminf(1,v)));}++s->frames;
}
bool scott_spectrum_feed(scott_spectrum_t *s,const int32_t *pcm,size_t n){if(!s||!pcm)return false;uint32_t before=s->frames;for(size_t i=0;i<n;++i){if(s->skip){--s->skip;continue;}s->pcm[s->used++]=pcm[i];if(s->used==SPECTRUM_N){transform(s);s->used=0;s->skip=3*SPECTRUM_N;}}return before!=s->frames;}
