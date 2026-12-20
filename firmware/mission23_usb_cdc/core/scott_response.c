#include "scott_response.h"
#include "scott_summary.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(scott_response_model_t)<=65536,"Bound response-model static RAM");
_Static_assert(DBL_MANT_DIG==53 && FLT_MANT_DIG==24,"Requires binary64 calculations/binary32 curves");
static bool known(int type) { return type==1 || type==17 || (type>=9 && type<=16); }
scott_response_kind_t scott_response_filter_db(const scott_response_filter_t *f,double hz,double *db)
{
    if (!db) return RESPONSE_INVALID;
    *db=NAN;
    if (!f || !isfinite(hz) || hz<=0 || hz>200000) return RESPONSE_INVALID;
    bool typed=(f->present&RESPONSE_HAS_TYPE)!=0;
    bool crossover=typed && f->type>=9 && f->type<=16;
    if (f->bypass==1 || (typed && f->type==1) ||
        (crossover && (f->present&RESPONSE_HAS_G) && f->gain_or_slope==0)) {
        *db=0; return RESPONSE_INACTIVE;
    }
    if (!typed || !known(f->type) || f->bypass!=0) return RESPONSE_UNSUPPORTED;
    if ((f->present&(RESPONSE_HAS_F|RESPONSE_HAS_G))!=(RESPONSE_HAS_F|RESPONSE_HAS_G) ||
        !isfinite(f->frequency_hz) || f->frequency_hz<1 || f->frequency_hz>200000 || !isfinite(f->gain_or_slope)) return RESPONSE_INVALID;
    if (f->type==17) {
        if (!(f->present&RESPONSE_HAS_Q) || !isfinite(f->q) || f->q<0.001 || f->q>1000 || fabs(f->gain_or_slope)>120) return RESPONSE_INVALID;
        if (f->gain_or_slope==0) { *db=0; return RESPONSE_INACTIVE; }
        // W3C/RBJ analogue peaking prototype, s=j*f/f0; no BLT or assumed Fs.
        double r=hz/f->frequency_hz,real=1-r*r,a=pow(10,f->gain_or_slope/40);
        *db=20*(log10(hypot(real,a*r/f->q))-log10(hypot(real,r/(a*f->q))));
    } else {
        if ((f->present&RESPONSE_HAS_Q) && (!isfinite(f->q) || f->q<=0)) return RESPONSE_INVALID;
        double order=-f->gain_or_slope/6;
        if (order<1 || order>8 || floor(order)!=order) return RESPONSE_INVALID;
        bool butter=f->type==9 || f->type==10,lr=f->type==15 || f->type==16;
        if (!butter && !lr) return RESPONSE_UNSUPPORTED; // Bessel normalisation/Chebyshev ripple unknown.
        if (lr && ((unsigned)order%2)) return RESPONSE_UNSUPPORTED;
        double ratio=f->type%2?hz/f->frequency_hz:f->frequency_hz/hz;
        // Canonical prototype; stored crossover Q is retained but not used for pole design.
        *db=butter?-10*log1p(pow(ratio,2*order))/log(10.0):-20*log1p(pow(ratio,order))/log(10.0);
    }
    return isfinite(*db)?RESPONSE_SUPPORTED:RESPONSE_INVALID;
}
void scott_response_invalidate(scott_response_model_t *m) { if (m) memset(m,0,sizeof(*m)); }
static const char *attr(const scott_xml_attribute_t *a,unsigned n,const char *key)
{ for (unsigned i=0;i<n;++i) if (!strcmp(a[i].key,key)) return a[i].value; return NULL; }
static bool numeric(const char *s,double *value)
{ if (!s || !*s) return false; char *end; *value=strtod(s,&end); return !*end && isfinite(*value); }
static int8_t boolean(const char *s) { return !s?-1:!strcmp(s,"0")?0:!strcmp(s,"1")?1:-1; }
static bool element(void *context,const char *tag,const char *parent,unsigned depth,
                    const scott_xml_attribute_t *a,unsigned n,bool closing)
{
    scott_response_model_t *m=context;
    if (closing) { if (depth==2 && !strcmp(tag,"OC")) m->parsing_output=-1; return true; }
    if (depth==1) {
        const char *fn=attr(a,n,"FN"),*base=fn;
        if (fn) for (const char *p=fn;*p;++p) if (*p=='/' || *p=='\\') base=p+1;
        if (!base) base="UNKNOWN";
        if (strlen(base)>=sizeof(m->profile)) return false;
        strcpy(m->profile,base);
    } else if (depth==2 && !strcmp(tag,"OC")) {
        if (m->output_count==SCOTT_RESPONSE_OUTPUTS) return false;
        scott_response_output_t *o=&m->outputs[m->output_count]; double value;
        m->parsing_output=(int)m->output_count++;
        if (!numeric(attr(a,n,"ON"),&value) || value<0 || value>255 || floor(value)!=value) return false;
        o->xml_index=(unsigned)value; o->assigned_cn=-1;
        if (numeric(attr(a,n,"CN"),&value) && value>=0 && value<=65535) o->assigned_cn=(int)value;
        o->enabled=boolean(attr(a,n,"CE")); o->eq_bypass=boolean(attr(a,n,"EqBy"));
    } else if (m->parsing_output>=0 && depth==3 && !strcmp(parent,"OC")) {
        scott_response_output_t *o=&m->outputs[m->parsing_output];
        if (!strcmp(tag,"Fil")) {
            if (o->filter_count==SCOTT_RESPONSE_FILTERS) return false;
            scott_response_filter_t *f=&o->filters[o->filter_count++]; double type;
            f->type=-1; f->bypass=boolean(attr(a,n,"FilBy"));
            if (numeric(attr(a,n,"T"),&type) && type>=0 && type<=65535 && floor(type)==type) { f->type=(int)type; f->present|=RESPONSE_HAS_TYPE; }
            if (numeric(attr(a,n,"F"),&f->frequency_hz)) f->present|=RESPONSE_HAS_F;
            if (numeric(attr(a,n,"G"),&f->gain_or_slope)) f->present|=RESPONSE_HAS_G;
            if (numeric(attr(a,n,"Q"),&f->q)) f->present|=RESPONSE_HAS_Q;
        } else if (!strcmp(tag,"Vol")) o->gain_present=numeric(attr(a,n,"L"),&o->gain_linear);
        else if (strcmp(tag,"T") && strcmp(tag,"CHS")) o->extra_processing=true;
    } else if (m->parsing_output>=0 && depth>3) m->outputs[m->parsing_output].extra_processing=true;
    return true;
}
bool scott_response_load(scott_response_model_t *m,const char *xml,size_t bytes,uint32_t generation,const uint8_t hash[32])
{
    if (!m) return false;
    scott_response_invalidate(m); m->parsing_output=-1;
    if (!generation || !hash || !scott_profile_visit(xml,bytes,element,m) || !m->output_count) {
        scott_response_invalidate(m); return false;
    }
    m->source_xml=xml; m->source_xml_bytes=bytes; m->generation=generation;
    memcpy(m->source_xml_sha256,hash,32);
    for (unsigned i=0;i<SCOTT_RESPONSE_POINTS;++i) m->frequency_hz[i]=20*exp(log(1000.0)*i/(SCOTT_RESPONSE_POINTS-1));
    m->frequency_hz[0]=20; m->frequency_hz[SCOTT_RESPONSE_POINTS-1]=20000;
    m->assumptions=RESPONSE_ANALOG_PROTOTYPE|RESPONSE_SAMPLE_RATE_UNVERIFIED|RESPONSE_PHYSICAL_MAPPING_UNVERIFIED|
        RESPONSE_FIL_VOL_SCOPE_ONLY|RESPONSE_CANONICAL_CROSSOVER_POLES;
    m->loaded=true; return true;
}
bool scott_response_guard(scott_response_model_t *m,uint32_t generation,const uint8_t hash[32],bool healthy)
{
    if (!m || !m->loaded) return false;
    if (!healthy || !hash || m->generation!=generation || memcmp(m->source_xml_sha256,hash,32)) {
        scott_response_invalidate(m); return false;
    }
    return true;
}
bool scott_response_output_db(const scott_response_output_t *o,double hz,double *db)
{
    if (!db) return false;
    *db=NAN;
    if (!o || !o->computed || !o->computable || !isfinite(hz) || hz<=0 || hz>200000) return false;
    double sum=o->gain_linear==0?-INFINITY:20*log10(o->gain_linear);
    for (unsigned i=0;i<o->filter_count;++i) {
        double value; scott_response_kind_t kind=scott_response_filter_db(&o->filters[i],hz,&value);
        if (kind==RESPONSE_INVALID || kind==RESPONSE_UNSUPPORTED) return false;
        sum+=value;
    }
    *db=sum; return true;
}
static bool crossover(const scott_response_filter_t *f)
{ return (f->present&RESPONSE_HAS_TYPE) && f->type>=9 && f->type<=16; }
bool scott_response_eq_db(const scott_response_output_t *o,double hz,double *db)
{
    if (!db) return false;
    *db=NAN;
    if (!o || !o->computed || !o->eq_computable || !isfinite(hz) || hz<=0 || hz>200000) return false;
    double sum=0;
    for (unsigned i=0;i<o->filter_count;++i) {
        const scott_response_filter_t *f=&o->filters[i];
        if (crossover(f)) continue; // Recognised family, not a guessed substitute response.
        double value; scott_response_kind_t kind=scott_response_filter_db(f,hz,&value);
        if (kind==RESPONSE_INVALID || kind==RESPONSE_UNSUPPORTED) return false;
        sum+=value;
    }
    *db=sum; return true;
}
bool scott_response_step(scott_response_model_t *m)
{
    if (!m || !m->loaded || m->ready || m->next_output>=m->output_count) return false;
    scott_response_output_t *o=&m->outputs[m->next_output++];
    if (o->enabled!=1) o->flags|=RESPONSE_DISABLED;
    // Scope of channel EqBy across crossover stages is not independently established.
    if (o->eq_bypass!=0) o->flags|=RESPONSE_EQ_BYPASS_UNRESOLVED;
    if (!o->gain_present || !isfinite(o->gain_linear) || o->gain_linear<0) o->flags|=RESPONSE_GAIN_UNKNOWN;
    if (o->extra_processing) o->flags|=RESPONSE_EXTRA_PROCESSING;
    if (o->eq_bypass!=0) o->eq_flags|=RESPONSE_EQ_BYPASS_UNRESOLVED;
    if (o->extra_processing) o->eq_flags|=RESPONSE_EXTRA_PROCESSING;
    for (unsigned i=0;i<o->filter_count;++i) {
        const scott_response_filter_t *f=&o->filters[i]; double value;
        if ((f->present&RESPONSE_HAS_TYPE) && known(f->type)) ++o->known_definitions; else ++o->unknown_definitions;
        scott_response_kind_t kind=scott_response_filter_db(f,1000,&value);
        if (!crossover(f)) {
            if (kind==RESPONSE_UNSUPPORTED) o->eq_flags|=RESPONSE_UNKNOWN_ACTIVE;
            if (kind==RESPONSE_INVALID) o->eq_flags|=RESPONSE_INVALID_FILTER;
        }
        switch (kind) {
        case RESPONSE_INACTIVE: ++o->inactive; break;
        case RESPONSE_SUPPORTED: ++o->active_supported; break;
        case RESPONSE_UNSUPPORTED: ++o->unknown_active; o->flags|=RESPONSE_UNKNOWN_ACTIVE; break;
        case RESPONSE_INVALID: ++o->invalid; o->flags|=RESPONSE_INVALID_FILTER; break;
        }
    }
    o->computed=true; o->computable=o->flags==0; o->eq_computable=o->eq_flags==0;
    for (unsigned i=0;i<SCOTT_RESPONSE_POINTS;++i) {
        double db;
        if (!o->eq_computable) o->eq_magnitude_db[i]=NAN;
        else if (!scott_response_eq_db(o,m->frequency_hz[i],&db) || !isfinite(db)) {
            o->eq_flags|=RESPONSE_INVALID_FILTER; o->eq_computable=false;
        } else o->eq_magnitude_db[i]=(float)db;
        if (!o->computable) o->magnitude_db[i]=NAN;
        else if (!scott_response_output_db(o,m->frequency_hz[i],&db) || isnan(db)) {
            o->flags|=RESPONSE_INVALID_FILTER; o->computable=false;
        } else o->magnitude_db[i]=(float)db;
    }
    if (!o->computable) for (unsigned i=0;i<SCOTT_RESPONSE_POINTS;++i) o->magnitude_db[i]=NAN;
    if (!o->eq_computable) for (unsigned i=0;i<SCOTT_RESPONSE_POINTS;++i) o->eq_magnitude_db[i]=NAN;
    m->ready=m->next_output==m->output_count; return true;
}
bool scott_response_recalculate(scott_response_model_t *m)
{
    if (!m || !m->loaded) return false;
    m->next_output=0; m->ready=false;
    for (unsigned i=0;i<m->output_count;++i) {
        scott_response_output_t *o=&m->outputs[i]; o->computed=o->computable=o->eq_computable=false; o->eq_flags=0;
        o->known_definitions=o->unknown_definitions=o->inactive=o->active_supported=o->unknown_active=o->invalid=o->flags=0;
        for (unsigned j=0;j<SCOTT_RESPONSE_POINTS;++j) { o->magnitude_db[j]=NAN; o->eq_magnitude_db[j]=NAN; }
    }
    return true;
}
