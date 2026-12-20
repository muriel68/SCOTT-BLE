#include "scott_summary.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DEPTH=32, ATTRS=128, NAME=32, VALUE=256, LINE=512, LINES=1024 };
typedef scott_xml_attribute_t attribute_t;
static struct {
    attribute_t a[ATTRS]; unsigned count,depth,nodes,lines;
    char stack[DEPTH][NAME],tag[NAME];
    unsigned inputs,outputs,routes,ordinal,flat,unused,unknown;
    bool prefix,in_channel,output,gain_seen,delay_seen,seen[2][256];
    scott_summary_line_t emit; void *context;
    scott_profile_element_t visit; void *visit_context;
} w;
static bool space(char c) { return c==' ' || c=='\r' || c=='\n' || c=='\t'; }
static bool namechar(char c) { return (c>='a'&&c<='z') || (c>='A'&&c<='Z') || (c>='0'&&c<='9') || c=='_' || c=='-' || c=='.'; }
static void skip(const char **p,const char *end) { while (*p<end && space(**p)) ++*p; }
static bool name(const char **p,const char *end,char out[NAME])
{
    size_t n=0;
    if (*p==end || !(isalpha((unsigned char)**p) || **p=='_')) return false;
    while (*p<end && namechar(**p)) { if (n==NAME-1) return false; out[n++]=*(*p)++; }
    out[n]=0; return n!=0;
}
static bool value(const char **p,const char *end,char out[VALUE])
{
    if (*p==end || (**p!='\'' && **p!='"')) return false;
    char quote=*(*p)++; size_t n=0;
    while (*p<end && **p!=quote) {
        unsigned char ch=(unsigned char)*(*p)++;
        if (ch=='<' || n>=VALUE-5) return false;
        if (ch=='&') {
            const char *start=*p; while (*p<end && **p!=';' && *p-start<12) ++*p;
            if (*p==end || **p!=';') return false;
            size_t count=(size_t)(*p-start); ++*p;
            unsigned long cp=0;
            if (count==3 && !memcmp(start,"amp",3)) cp='&';
            else if (count==2 && !memcmp(start,"lt",2)) cp='<';
            else if (count==2 && !memcmp(start,"gt",2)) cp='>';
            else if (count==4 && !memcmp(start,"quot",4)) cp='"';
            else if (count==4 && !memcmp(start,"apos",4)) cp='\'';
            else if (count>1 && *start=='#') {
                char number[13],*tail; memcpy(number,start+1,count-1); number[count-1]=0;
                bool hex=number[0]=='x';
                const char *digits=number+(hex?1:0);
                if (!*digits) return false;
                for (const char *d=digits;*d;++d) if (!(hex?isxdigit((unsigned char)*d):isdigit((unsigned char)*d))) return false;
                cp=strtoul(digits,&tail,hex?16:10); if (*tail) return false;
            } else return false;
            if (!cp || cp>0x10ffff || (cp>=0xd800&&cp<=0xdfff) || cp==0xfffe || cp==0xffff || (cp<32&&cp!=9&&cp!=10&&cp!=13)) return false;
            if (cp<128) ch=(unsigned char)cp;
            else {
                if (cp<0x800) out[n++]=(char)(0xc0|(cp>>6));
                else if (cp<0x10000) { out[n++]=(char)(0xe0|(cp>>12)); out[n++]=(char)(0x80|((cp>>6)&63)); }
                else { out[n++]=(char)(0xf0|(cp>>18)); out[n++]=(char)(0x80|((cp>>12)&63)); out[n++]=(char)(0x80|((cp>>6)&63)); }
                out[n++]=(char)(0x80|(cp&63)); continue;
            }
        }
        // Keep operator-controlled strings on a single terminal line.
        if (ch<32 || ch==127 || ch=='"') ch=' ';
        out[n++]=(char)ch;
    }
    if (*p==end) return false;
    ++*p; out[n]=0; return true;
}
static const char *get(const char *key)
{ for (unsigned i=0;i<w.count;++i) if (!strcmp(key,w.a[i].key)) return w.a[i].value; return NULL; }
static const char *raw(const char *key) { const char *s=get(key); return s?s:"UNKNOWN"; }
static bool number(const char *key,double *v)
{
    const char *s=get(key); char *end;
    if (!s || !*s) return false;
    *v=strtod(s,&end); return !*end && isfinite(*v);
}
static const char *flag(const char *key) { const char *s=get(key); return !s?"UNKNOWN":!strcmp(s,"0")?"no":!strcmp(s,"1")?"yes":"INVALID"; }
static bool numeric_fields(void)
{
    const char *keys=NULL;
    if (!strcmp(w.tag,"Fil")) keys="F G Q T I";
    else if (!strcmp(w.tag,"OC")) keys="ON CN";
    else if (!strcmp(w.tag,"IC")) keys="IN CN";
    else if (!strcmp(w.tag,"Vol")) keys="L";
    else if (!strcmp(w.tag,"T")) keys="T";
    if (keys) {
        for (const char *p=keys;*p;) {
            char key[8]; unsigned i=0; while (*p && *p!=' ') key[i++]=*p++; key[i]=0; if (*p) ++p;
            double v=0; if (get(key) && !number(key,&v)) return false;
            if ((!strcmp(key,"ON") || !strcmp(key,"IN") || !strcmp(key,"CN") || !strcmp(key,"T")) && get(key) && strcmp(w.tag,"T")!=0 && (v<0 || floor(v)!=v)) return false;
            if (!strcmp(w.tag,"Vol") && get(key) && v<0) return false;
        }
    }
    const char *flags[]={"CE","EqBy","CINV","FilBy"};
    for (unsigned i=0;i<4;++i) if (!strcmp(flag(flags[i]),"INVALID")) return false;
    return true;
}
static bool say(const char *format,...)
{
    if (++w.lines>LINES) return false;
    char line[LINE]; va_list args; va_start(args,format); int n=vsnprintf(line,sizeof(line),format,args); va_end(args);
    if (n<0 || (size_t)n>=sizeof(line)) return false;
    return !w.emit || w.emit(w.context,line);
}
static const char *speaker(bool output,const char *cn)
{
    if (!cn) return "UNKNOWN";
    const char *ids[]={"0","1","2","13","14","25","26","37","38"};
    const char *names[]={"Not assigned","Front L Full","Front R Full","Rear L Full","Rear R Full","Subwoofer 1","Subwoofer 2","Subwoofer L","Subwoofer R"};
    for (unsigned i=0;i<9;++i) if (!strcmp(cn,ids[i]) && (output || i<3)) return names[i];
    if (!output && !strcmp(cn,"38")) return "Digital In L";
    if (!output && !strcmp(cn,"39")) return "Digital In R";
    return "UNKNOWN";
}
const char *scott_saved_channel_name(bool output,int assigned_cn)
{
    char cn[16]; snprintf(cn,sizeof(cn),"%d",assigned_cn);
    return speaker(output,assigned_cn<0?NULL:cn);
}
static bool opened(void)
{
    const char *parent=w.depth>1?w.stack[w.depth-2]:"";
    if (w.depth==1) {
        if (strcmp(w.tag,"ATF")) return false;
        const char *fn=get("FN"),*base=fn;
        if (fn) for (const char *p=fn;*p;++p) if (*p=='/' || *p=='\\') base=p+1;
        if (!say("PROFILE saved_FN=%s metadata_Dev=%s format_version=%s",base?base:"UNKNOWN",raw("Dev"),raw("V"))) return false;
    } else if (w.depth==2 && (!strcmp(w.tag,"OC") || !strcmp(w.tag,"IC"))) {
        w.output=!strcmp(w.tag,"OC"); if (w.output) ++w.outputs; else ++w.inputs;
        w.in_channel=true; w.ordinal=w.flat=w.unused=0; w.prefix=true; w.gain_seen=w.delay_seen=false;
        double index;
        if (!number(w.output?"ON":"IN",&index) || index>255 || w.seen[w.output][(unsigned)index]) return false;
        w.seen[w.output][(unsigned)index]=true;
        if (!say("%s xml_index=%s assigned_CN=%s name=%s enabled=%s EQ_bypass=%s polarity_inverted=%s physical_port=UNKNOWN",
            w.output?"OUTPUT":"INPUT",raw(w.output?"ON":"IN"),raw("CN"),speaker(w.output,get("CN")),flag("CE"),flag("EqBy"),flag("CINV"))) return false;
    } else if (w.depth==3 && w.in_channel && (!strcmp(parent,"OC") || !strcmp(parent,"IC"))) {
        if (!strcmp(w.tag,"Vol")) {
            if (w.gain_seen) return false;
            w.gain_seen=true;
            double level;
            if (number("L",&level)) {
                if (level==0) { if (!say("  GAIN linear=0 dB=-inf")) return false; }
                else if (!say("  GAIN linear=%s derived_dB=%.3f",raw("L"),20*log10(level))) return false;
            } else if (!say("  GAIN UNKNOWN")) return false;
        } else if (!strcmp(w.tag,"T")) {
            if (w.delay_seen) return false;
            w.delay_seen=true;
            if (!say("  DELAY raw_T=%s units=UNKNOWN raw_PM=%s raw_P=%s",raw("T"),raw("PM"),raw("P"))) return false;
        } else if (!strcmp(w.tag,"Fil")) {
            double type=-1,gain=0; bool has_type=number("T",&type),has_gain=number("G",&gain);
            ++w.ordinal;
            bool eq=has_type&&(type==1 || type==17);
            if (!eq) w.prefix=false;
            if (type==1) { ++w.unused; return true; }
            if (type==17 && has_gain && gain==0 && !strcmp(flag("FilBy"),"no")) { ++w.flat; return true; }
            const char *kind=type==17?"peaking":(type==10||type==12||type==14||type==16)?"high-pass":(type==9||type==11||type==13||type==15)?"low-pass":"UNKNOWN";
            const char *characteristic=(type==9||type==10)?"Butterworth":(type==11||type==12)?"Bessel":
                (type==13||type==14)?"Chebyshev":(type==15||type==16)?"Linkwitz":type==17?"not_applicable":"UNKNOWN";
            char band[16]="UNKNOWN";
            if (w.prefix) snprintf(band,sizeof(band),"%u",w.ordinal);
            if (!say("  FILTER ordinal=%u EQ_band_candidate=%s type=%s(T=%s) F_Hz=%s %s=%s Q=%s bypass=%s characteristic=%s",
                w.ordinal,band,kind,raw("T"),raw("F"),eq?"gain_dB":strcmp(kind,"UNKNOWN")?"slope_dB_per_oct":"raw_G",raw("G"),raw("Q"),flag("FilBy"),characteristic)) return false;
        } else ++w.unknown;
    } else if (w.depth==3 && !strcmp(parent,"Route") && !strcmp(w.tag,"R")) {
        if (!say("ROUTING row=%u raw_OFFS=%s source_destination_mapping=UNKNOWN",w.routes++,raw("OFFS"))) return false;
        char row[LINE]=""; unsigned pairs=0;
        for (unsigned i=0;i<w.count;++i) if (w.a[i].key[0]=='G' && isdigit((unsigned char)w.a[i].key[1])) {
            double v; if (!number(w.a[i].key,&v)) return false;
            if (v!=0) {
                size_t used=strlen(row),needed=strlen(w.a[i].key)+strlen(w.a[i].value)+3;
                if (pairs==8 || used+needed>=sizeof(row)-24) {
                    if (!say("  ROUTING_RAW %s",row)) return false;
                    row[0]=0; pairs=0; used=0;
                }
                snprintf(row+used,sizeof(row)-used,"%sraw_%s=%s",used?" ":"",w.a[i].key,w.a[i].value); ++pairs;
            }
        }
        if (pairs && !say("  ROUTING_RAW %s",row)) return false;
    } else if (w.depth==2 && strcmp(w.tag,"Route")) ++w.unknown;
    return true;
}
static bool visited(bool closing)
{
    return !w.visit || w.visit(w.visit_context,w.tag,w.depth>1?w.stack[w.depth-2]:"",w.depth,
        closing?NULL:w.a,closing?0:w.count,closing);
}
static bool closed(void)
{
    if (!visited(true)) return false;
    if (w.depth==2 && (!strcmp(w.tag,"OC") || !strcmp(w.tag,"IC"))) {
        w.in_channel=false;
        if (!w.gain_seen && !say("  GAIN UNKNOWN (no saved Vol.L)")) return false;
        if (!w.delay_seen && !say("  DELAY UNKNOWN (no saved T.T)")) return false;
        return say("  FILTER_COUNTS total=%u flat_peaking_omitted=%u unused_T1=%u (not free-band ownership)",w.ordinal,w.flat,w.unused);
    }
    return true;
}
static const char *find(const char *p,const char *end,const char *term)
{
    size_t n=strlen(term);
    while ((size_t)(end-p)>=n) { if (!memcmp(p,term,n)) return p; ++p; }
    return NULL;
}
static bool parse(const char *xml,size_t bytes,scott_summary_line_t emit,void *context,scott_profile_element_t visit,void *visit_context)
{
    memset(&w,0,sizeof(w)); w.emit=emit; w.context=context; w.visit=visit; w.visit_context=visit_context;
    const char *p=xml,*end=xml+bytes; bool root=false,done=false;
    if (bytes>=3 && !memcmp(p,"\xef\xbb\xbf",3)) p+=3;
    skip(&p,end);
    if (end-p>=5 && !memcmp(p,"<?xml",5)) {
        const char *stop=find(p,end,"?>"); if (!stop || stop>=end) return false; p=stop+2;
    }
    while (p<end) {
        skip(&p,end); if (p==end) break;
        if (*p++!='<' || p==end) return false; // Supported saved schema has attribute-only content.
        if (end-p>=3 && !memcmp(p,"!--",3)) { const char *stop=find(p+3,end,"-->"); if (!stop || stop>=end) return false; p=stop+3; continue; }
        bool close=*p=='/'; if (close) ++p;
        if (!name(&p,end,w.tag)) return false; // No DTD, entities, namespaces or processing instructions.
        if (++w.nodes>10000) return false;
        if (close) {
            skip(&p,end); if (p==end || *p++!='>' || !w.depth || strcmp(w.tag,w.stack[w.depth-1])) return false;
            if (!closed()) return false;
            if (!--w.depth) done=true;
            continue;
        }
        if (done || w.depth==DEPTH || (!w.depth && root)) return false;
        w.count=0; bool empty=false;
        for (;;) {
            const char *before=p; skip(&p,end); if (p==end) return false;
            if (*p=='>') { ++p; break; }
            if (*p=='/' && end-p>=2 && p[1]=='>') { p+=2; empty=true; break; }
            if (p==before || w.count==ATTRS) return false;
            attribute_t *a=&w.a[w.count];
            if (!name(&p,end,a->key)) return false;
            for (unsigned i=0;i<w.count;++i) if (!strcmp(a->key,w.a[i].key)) return false;
            skip(&p,end); if (p==end || *p++!='=') return false; skip(&p,end);
            if (!value(&p,end,a->value)) return false;
            ++w.count;
        }
        strcpy(w.stack[w.depth++],w.tag); root=true;
        if (!numeric_fields() || !opened() || !visited(false)) return false;
        if (empty) { if (!closed()) return false; if (!--w.depth) done=true; }
    }
    return root && done && !w.depth && say("OVERVIEW saved_input_records=%u saved_output_records=%u routing_rows=%u unknown_setting_groups=%u; counts are XML records, not physical ports",w.inputs,w.outputs,w.routes,w.unknown);
}
bool scott_summary(const char *xml,size_t bytes,scott_summary_line_t emit,void *context)
{
    if (!xml || !bytes || bytes>65536 || !emit || memchr(xml,0,bytes)) return false;
    // Retrieval owns a NUL-terminated validated UTF8 buffer. Copy-free scanner uses bounded terminators.
    if (!parse(xml,bytes,NULL,NULL,NULL,NULL)) return false;
    return parse(xml,bytes,emit,context,NULL,NULL);
}

bool scott_profile_visit(const char *xml,size_t bytes,scott_profile_element_t visit,void *context)
{
    if (!xml || !bytes || bytes>65536 || !visit || memchr(xml,0,bytes)) return false;
    if (!parse(xml,bytes,NULL,NULL,NULL,NULL)) return false;
    return parse(xml,bytes,NULL,NULL,visit,context);
}
