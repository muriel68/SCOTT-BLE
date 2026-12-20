#include "scott_report.h"
#include "scott_summary.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static bool append(char *out,size_t capacity,const char *format,...)
{
    size_t used=strlen(out); if (used>=capacity) return false;
    va_list args; va_start(args,format); int n=vsnprintf(out+used,capacity-used,format,args); va_end(args);
    return n>=0 && (size_t)n<capacity-used;
}
bool scott_report_meaningful(const scott_response_output_t *o) { return o && o->assigned_cn>0; }
bool scott_report_output(const scott_response_output_t *o,char *line,size_t capacity)
{
    if (!o || !line || !capacity || o->filter_count>SCOTT_RESPONSE_FILTERS) return false;
    line[0]=0;
    char crosses[512]="",gain[32]="UNKNOWN"; unsigned eq=0; bool uncertain_eq=o->eq_bypass<0;
    if (o->gain_present && isfinite(o->gain_linear) && o->gain_linear>=0) {
        if (o->gain_linear==0) strcpy(gain,"-inf");
        else snprintf(gain,sizeof(gain),"%.2f",20*log10(o->gain_linear));
    }
    for (unsigned i=0;i<o->filter_count;++i) {
        const scott_response_filter_t *f=&o->filters[i];
        if (!(f->present&RESPONSE_HAS_TYPE)) continue;
        if (f->type==17 && o->eq_bypass==0 && (f->present&RESPONSE_HAS_G) && f->gain_or_slope!=0) {
            if (f->bypass==0) ++eq;
            else if (f->bypass<0) uncertain_eq=true;
        }
        if (f->type>=9 && f->type<=16) {
            const char *family=f->type<=10?"Butterworth":f->type<=12?"Bessel":f->type<=14?"Chebyshev":"Linkwitz";
            char hz[32]="?",slope[32]="?";
            if ((f->present&RESPONSE_HAS_F) && (size_t)snprintf(hz,sizeof(hz),"%.2f",f->frequency_hz)>=sizeof(hz)) return false;
            if ((f->present&RESPONSE_HAS_G) && (size_t)snprintf(slope,sizeof(slope),"%.2f",f->gain_or_slope)>=sizeof(slope)) return false;
            bool off=(f->present&RESPONSE_HAS_G) && f->gain_or_slope==0;
            const char *state=off?"OFF":f->bypass==1?"BYPASSED":f->bypass==0?"ON":"UNKNOWN";
            if (!append(crosses,sizeof(crosses),"%s%s:%s(T%d)@%sHz/%sdB/oct/%s",
                *crosses?";":"",f->type%2?"LPF":"HPF",family,f->type,hz,slope,state)) return false;
        }
    }
    return append(line,capacity,"SAVED_OUTPUT name=\"%s\" ON=%u CN=%d gain_dB=%s EQ_active_saved=%u%s xover=[%s] complete_model=%s unknown_active=%u flags=%u EQ_model=%s EQ_flags=%u physical=UNKNOWN",
        scott_saved_channel_name(true,o->assigned_cn),o->xml_index,o->assigned_cn,gain,eq,uncertain_eq?"+UNKNOWN":"",
        *crosses?crosses:"none_recorded",!o->computed?"PENDING":o->computable?"THEORETICAL":"UNCOMPUTABLE",o->unknown_active,o->flags,!o->computed?"PENDING":o->eq_computable?"THEORETICAL":"UNRESOLVED",o->eq_flags);
}
