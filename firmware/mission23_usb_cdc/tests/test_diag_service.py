"""Actual diagnostic adapter with fake platform/RTC; no USB or radio I/O."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
PROJECT=Path(__file__).resolve().parents[1]
class DiagnosticService(unittest.TestCase):
    def test_actual_adapter(self):
        source=(PROJECT/'main/scott_diag.c').read_text()
        for forbidden in ('nvs_set','esp_restart','cdc_acm_','scott_manual_command','scott_gain_begin'):
            self.assertNotIn(forbidden,source)
        source=re.sub(r'^#include "[^"\n]+"\n','',source,flags=re.M)
        prefix=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include "scott_journal.h"
#include "scott_eq_catalog.h"
#define CONFIG_SCOTT_DIAGNOSTICS 1
#define RTC_NOINIT_ATTR
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_DMA 4
#define MALLOC_CAP_SPIRAM 8
typedef int portMUX_TYPE;
static uint32_t epoch=1,now=1000,heap=20000,dma=5000;static bool connected=true,mic_active;
static bool scott_mic_busy(void){return mic_active;}
static int64_t esp_timer_get_time(void){return (int64_t)now*1000;}
static unsigned esp_reset_reason(void){return 3;}
static unsigned scott_ble_epoch(void){return epoch;}
static bool scott_ble_connected(void){return connected;}
static unsigned uxTaskGetStackHighWaterMark(void *p){(void)p;return 3000;}
static unsigned heap_caps_get_free_size(unsigned c){return c==10?4000000:heap;}
static unsigned heap_caps_get_minimum_free_size(unsigned c){(void)c;return 10000;}
static unsigned heap_caps_get_largest_free_block(unsigned c){(void)c;return dma;}
typedef struct {char version[32];} desc_t;static desc_t desc={"0.19.0-m38"};
static const desc_t *esp_app_get_description(void){return &desc;}
'''
        cases=r'''
int main(void){scott_diag_init();for(unsigned i=0;i<90;++i)scott_diag_event(4,2,J_DSP_FAULT,1,i,9,0,0);assert(retained.checksum==scott_journal_checksum((uint8_t *)&retained,sizeof(retained)-4));uint8_t request[8]={1,1,0,0,0,0,0,7},p[DIAG_PACKET];assert(scott_diag_select(request,8));scott_diag_page(p);assert(p[0]==1&&p[13]==64&&p[11]==12&&g32(p+4)==7);assert(g32(p+28)==scott_journal_checksum(p+32,192));request[1]=2;request[3]=1;assert(scott_diag_select(request,8));scott_diag_page(p);assert(p[2]==6&&g32(p+32)==28);request[7]=8;assert(!scott_diag_select(request,8));request[7]=7;epoch++;assert(!scott_diag_select(request,8));scott_diag_init();assert(g32(metadata+72)>0);retained.last[0]^=1;scott_diag_init();assert(!g32(metadata+72));
scott_manual_t m;scott_manual_init(&m,true);m.generation=1;m.allocated=m.healthy=m.connected=true;m.slots[0].member[0].target=(manual_target_t){true,scott_eq_stage[0][0],1000,1,0,20,20000};scott_live_t live={.state=LIVE_DONE,.completed=180,.generation=1};assert(scott_manual_coefficients(1000,1,0,live.words[0][0]));scott_diag_owner(&m,&live,6,2);assert(metadata[108]==1);mic_active=true;dma=960;for(unsigned i=0;i<6;++i){now+=1000;scott_diag_owner(&m,&live,6,0);}assert(scott_diag_optional_allowed());mic_active=false;for(unsigned i=0;i<3;++i){now+=1000;scott_diag_owner(&m,&live,6,0);}assert(!scott_diag_optional_allowed());dma=5000;for(unsigned i=0;i<5;++i){now+=1000;scott_diag_owner(&m,&live,6,0);}assert(scott_diag_optional_allowed());mic_active=true;m.slots[0].member[0].target.original_gain=1.5;assert(scott_manual_coefficients(1000,1,1.5,live.words[0][0]));++m.verified_revision;live.verified_revision=m.verified_revision;now+=1000;scott_diag_owner(&m,&live,6,0);assert(metadata[108]==1);live.words[0][0][0]^=1;++m.verified_revision;live.verified_revision=m.verified_revision;now+=1000;scott_diag_owner(&m,&live,6,0);assert(metadata[108]==0&&metadata[172]==3);live.words[0][0][0]^=1;++m.verified_revision;live.verified_revision=m.verified_revision;heap=7000;for(unsigned i=0;i<3;++i){now+=1000;scott_diag_owner(&m,&live,6,2);}assert(!scott_diag_optional_allowed());heap=20000;for(unsigned i=0;i<5;++i){now+=1000;scott_diag_owner(&m,&live,6,0);}assert(scott_diag_optional_allowed());connected=false;assert(!scott_diag_select(request,8));puts("Diagnostic adapter: snapshot framing/wrap/checksum, stale token/epoch, RTC reset retention/corruption, exact baseline and heap hysteresis passed; zero flash/DSP/reset APIs");}
'''
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);unit=root/'test.c';unit.write_text(prefix+source+cases);exe=root/'test.exe';cc=os.environ.get('CC','cc')
            files=[str(PROJECT/'core'/f) for f in ('scott_journal.c','scott_manual.c','scott_link.c')]
            if Path(cc).name.lower() in ('cl','cl.exe'):
                args=[cc,'/nologo','/std:c11','/I'+str(PROJECT/'core'),str(unit),*files,'/Fe:'+str(exe),'/Fo:'+str(root)+os.sep]
            else:
                args=[cc,'-std=c11','-Wall','-Wextra','-Werror','-I',str(PROJECT/'core'),str(unit),*files,'-lm','-o',str(exe)]
            subprocess.run(args,check=True);subprocess.run([str(exe)],check=True)
if __name__=='__main__':unittest.main()
