#include "scott_journal.h"
#include "scott_eq_catalog.h"
#include <string.h>
static void p32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
void scott_journal_begin(scott_journal_t *j){memset(j,0,sizeof(*j));j->next=1;}
void scott_journal_add(scott_journal_t *j,uint32_t ms,uint8_t severity,uint8_t sub,uint16_t code,uint32_t gen,uint32_t token,uint32_t a,uint32_t b,uint32_t c){uint8_t *p=j->records[(j->next-1)%JOURNAL_CAPACITY];p32(p,j->next++);p32(p+4,ms);p[8]=(uint8_t)(code>>8);p[9]=(uint8_t)code;p[10]=severity;p[11]=sub;p32(p+12,gen);p32(p+16,token);p32(p+20,a);p32(p+24,b);p32(p+28,c);if(j->count<JOURNAL_CAPACITY)++j->count;}
unsigned scott_journal_copy(const scott_journal_t *j,uint8_t out[JOURNAL_CAPACITY][JOURNAL_RECORD]){for(unsigned i=0;i<j->count;++i)memcpy(out[i],j->records[(j->next-1-j->count+i)%JOURNAL_CAPACITY],JOURNAL_RECORD);return j->count;}
uint32_t scott_journal_checksum(const uint8_t *p,size_t n){uint32_t h=2166136261u;for(size_t i=0;i<n;++i)h=(h^p[i])*16777619u;return h;}
unsigned scott_baseline_check(const scott_manual_t *m,const scott_live_t *live,uint8_t *control,uint16_t *address){
 *control=255;*address=0;
 if(!m||!live||!m->allocated||m->fault||!m->healthy||!m->connected||m->active||m->resetting||live->state!=LIVE_DONE||live->completed!=180||live->generation!=m->generation||live->verified_revision!=m->verified_revision)return 1;
 unsigned matched=0;for(unsigned i=0;i<30;++i){if(m->slots[i].pending)return 1;for(unsigned member=0;member<2;++member){const manual_member_t *v=&m->slots[i].member[member];if(!v->target.verified)continue;*control=(uint8_t)(i*2+member);*address=v->target.address;unsigned out=i/10*2+member,k;for(k=0;k<30;++k)if(scott_eq_stage[out][k]==v->target.address)break;if(k==30)return 2;uint8_t encoded[20];const uint8_t *expected=v->last;if(!v->baseline){if(!scott_manual_coefficients(v->target.frequency,v->target.q,v->target.original_gain,encoded))return 4;expected=encoded;}if(memcmp(expected,live->words[out][k],20))return 3;++matched;}}
 return matched?0:5;
}
bool scott_baseline_matches(const scott_manual_t *m,const scott_live_t *live){uint8_t control;uint16_t address;return scott_baseline_check(m,live,&control,&address)==0;}
bool scott_health_sample(scott_health_t *h,bool bad){bool before=h->shed;if(bad){h->good=0;if(h->bad<3)++h->bad;if(h->bad==3)h->shed=true;}else{h->bad=0;if(h->good<5)++h->good;if(h->good==5)h->shed=false;}return before!=h->shed;}
