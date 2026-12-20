#include "scott_names.h"
#include "scott_summary.h"
#include <string.h>
void scott_names_reset(scott_names_t *n,uint32_t generation){memset(n,0,sizeof(*n));n->generation=generation;}
static bool name_element(void *context,const char *tag,const char *parent,unsigned depth,const scott_xml_attribute_t *a,unsigned count,bool closing){
 (void)tag;(void)parent;if(closing||depth!=1)return true;char *name=context;
 for(unsigned i=0;i<count;++i)if(!strcmp(a[i].key,"FN")){
  const char *base=a[i].value;for(const char *p=base;*p;++p)if(*p=='/'||*p=='\\')base=p+1;
  if(*base&&strlen(base)<128){strcpy(name,base);}
  return true;
 }return true;
}
bool scott_names_begin(scott_names_t *n,uint32_t token,uint8_t reported,uint64_t now){
 if(!n||!n->generation||!token||reported<1||reported>10||n->phase==NAMES_READING||n->phase==NAMES_BRACKETING)return false;
 uint32_t gen=n->generation;scott_names_reset(n,gen);n->token=token;n->reported=reported;n->deadline=now+1250000;n->phase=NAMES_READING;
 return scott_config_start_indexed(&n->reader,gen,now,1);
}
bool scott_names_record(scott_names_t *n,const uint8_t hash[32],uint64_t now){
 if(n->phase!=NAMES_READING||n->index>=10||now>=n->deadline||n->reader.phase!=CONFIG_DISPLAY||n->reader.index!=n->index||n->reader.generation!=n->generation||!hash)return false;
 char name[128]={0};if(!scott_profile_visit(n->reader.xml,n->reader.xml_bytes,name_element,name))return false;
 memcpy(n->names[n->index],name,128);n->known[n->index]=name[0]?1:2;memcpy(n->hash[n->index],hash,32);++n->completed;++n->index;
 if(n->index==10){n->phase=NAMES_BRACKETING;return true;}
 scott_config_reset(&n->reader);return scott_config_start_indexed(&n->reader,n->generation,now,(uint8_t)(n->index+1));
}

// Metadata only: existing captured preview + first bounded chunk, bracketed by the owner.
// The header is not a verified XML identity and cannot authorise an EQ control.
static bool header_start(scott_names_t *n,uint64_t now){
 scott_config_reset(&n->reader);if(!scott_config_start_indexed(&n->reader,n->generation,now,(uint8_t)(n->index+1)))return false;
 scott_config_t *c=&n->reader;c->phase=CONFIG_BLOCK;c->index=(uint8_t)n->index;c->identity_slot=n->reported;c->candidate_slot=(uint8_t)(n->index+1);
 uint8_t q[12]={0x42,8,0xf7,1,0x1e,0,0,5,2,(uint8_t)n->index,0,0};for(unsigned i=4;i<11;++i)q[11]=(uint8_t)(q[11]+q[i]);memcpy(c->request,q,12);return true;
}
bool scott_names_begin_headers(scott_names_t *n,uint32_t token,uint8_t reported,uint64_t now){
 if(!scott_names_begin(n,token,reported,now))return false;
 n->header_only=true;n->deadline=now+120000;return header_start(n,now);
}
bool scott_names_record_header(scott_names_t *n,uint64_t now){
 scott_config_t *c=&n->reader;
 if(!n->header_only||n->phase!=NAMES_READING||n->index>=10||now>=n->deadline||c->generation!=n->generation||c->index!=n->index||c->waiting||c->phase!=CONFIG_BLOCK||c->block_bytes<24)return false;
 unsigned len=0;bool valid=true;for(unsigned i=0;i<16;++i){uint8_t ch=c->block[2+i];if(!ch)break;if(ch<32||ch>126){valid=false;break;}n->names[n->index][len++]=(char)ch;}
 while(len&&n->names[n->index][len-1]==' ')--len;
 n->names[n->index][len]=0;if(!valid){len=0;n->names[n->index][0]=0;}
 n->known[n->index]=len?4:2;++n->completed;++n->index;
 if(n->index==10){n->phase=NAMES_BRACKETING;return true;}
 return header_start(n,now);
}
