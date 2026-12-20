#include "scott_capture.h"
#include <math.h>
#include <string.h>
static void u32(uint8_t *p,uint32_t v){for(int i=3;i>=0;--i){p[i]=(uint8_t)v;v>>=8;}}
static float level(double v){return v>0?(float)(20*log10(v)):-INFINITY;}
void scott_capture_begin(scott_capture_t *c,uint32_t id,unsigned rate,uint32_t samples){memset(c,0,sizeof(*c));c->result=(scott_capture_result_t){.state=MIC_CAPTURING,.id=id,.rate=rate,.expected=samples};if(!id||rate<8000||rate>48000||samples<512||samples>rate*60){c->result.state=MIC_FAILED;c->result.error=MIC_FORMAT;}}
bool scott_capture_feed(scott_capture_t *c,uint64_t first,uint32_t epoch,const int32_t *data,size_t n){
 scott_capture_result_t *r=&c->result;if(r->state!=MIC_CAPTURING)return false;
 if(!data||!n||first!=r->samples||epoch||n>r->expected-r->samples){r->state=MIC_FAILED;r->error=MIC_GAPS;return false;}
 for(size_t i=0;i<n;++i){float x=scott_pcm_decode(data[i]);c->sum+=x;c->squares+=(double)x*x;if(fabsf(x)>r->peak)r->peak=fabsf(x);if(x<=-1||x>=8388607.0f/8388608.0f)++r->clipped;c->window[c->used++]=data[i];++r->samples;
  if(c->used==512){if(!scott_pcm_analyse_linear(c->window,512,r->rate,&c->work,&c->last)){r->state=MIC_FAILED;r->error=MIC_IO;return false;}
   for(unsigned k=0;k<SCOTT_PCM_BINS;++k){if(!isfinite(c->last.spectrum_power[k])||c->last.spectrum_power[k]<0){r->state=MIC_FAILED;r->error=MIC_IO;return false;}c->power[k]+=c->last.spectrum_power[k];}
   ++r->windows;r->spectral_samples+=512;c->used=0;
  }
 }
 return true;
}
bool scott_capture_finish(scott_capture_t *c,bool interrupted){scott_capture_result_t *r=&c->result;
 if(interrupted&&r->state!=MIC_FAILED){r->state=MIC_FAILED;r->error=MIC_INTERRUPTED;}
 if(r->state==MIC_FAILED)return false;
 r->state=MIC_PROCESSING;if(r->samples!=r->expected||!r->windows){r->state=MIC_FAILED;r->error=MIC_INCOMPLETE;return false;}
 r->tail=c->used;r->dc=(float)(c->sum/r->samples);r->rms=(float)sqrt(c->squares/r->samples);double ac=c->squares/r->samples-(double)r->dc*r->dc;r->ac_rms=(float)sqrt(ac>0?ac:0);r->rms_dbfs=level(r->rms);r->peak_dbfs=level(r->peak);r->ac_dbfs=level(r->ac_rms);
 for(unsigned k=0;k<SCOTT_PCM_BINS;++k){double mean=c->power[k]/r->windows;if(!isfinite(mean)||mean<0){r->state=MIC_FAILED;r->error=MIC_IO;return false;}r->spectrum_dbfs[k]=mean>0?(float)(10*log10(mean)):-INFINITY;}
 r->state=MIC_COMPLETE;return true;
}
uint32_t scott_capture_hash(const uint8_t *p,size_t n){uint32_t h=2166136261u;for(size_t i=0;i<n;++i){h^=p[i];h*=16777619u;}return h;}
static void db16(uint8_t *p,float db){int value=-32768;if(isfinite(db)){double scaled=round(db*100);if(scaled>32767)scaled=32767;if(scaled< -32767)scaled= -32767;value=(int)scaled;}p[0]=(uint8_t)((uint16_t)value>>8);p[1]=(uint8_t)value;}
void scott_capture_levels(const scott_capture_result_t *r,uint8_t p[514]){for(unsigned k=0;k<SCOTT_PCM_BINS;++k)db16(p+k*2,r->spectrum_dbfs[k]);}
bool scott_capture_chunk(const scott_capture_result_t *r,unsigned chunk,uint8_t p[MIC_CHUNK_BYTES]){
 memset(p,0,MIC_CHUNK_BYTES);p[0]=1;p[1]=(uint8_t)r->state;p[2]=(uint8_t)chunk;u32(p+4,r->id);u32(p+8,r->id);
 if(r->state!=MIC_COMPLETE||chunk>=MIC_CHUNKS)return false;
 unsigned start=chunk*32,count=SCOTT_PCM_BINS-start;if(count>32)count=32;p[3]=(uint8_t)count;p[12]=(uint8_t)(start>>8);p[13]=(uint8_t)start;p[14]=MIC_CHUNKS;
 for(unsigned k=0;k<count;++k){db16(p+16+k*2,r->spectrum_dbfs[start+k]);}
 u32(p+80,scott_capture_hash(p,80));return true;
}
int scott_capture_request(uint32_t current,unsigned state,uint32_t id){if(!id)return -1;if(id==current)return 0;if(id<current||state==MIC_CAPTURING||state==MIC_PROCESSING)return -1;return 1;}
