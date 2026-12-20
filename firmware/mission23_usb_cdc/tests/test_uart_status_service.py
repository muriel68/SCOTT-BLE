"""Exercise the actual optional sender with fake UART/RTOS; no hardware I/O."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

PROJECT = Path(__file__).resolve().parents[1]
SHARED = PROJECT.parent / 'shared'


class StatusService(unittest.TestCase):
    def test_actual_sender(self):
        source = (PROJECT / 'main/scott_uart_status.c').read_text()
        self.assertNotIn('uart_read', source)
        self.assertNotIn('scott_manual_', source)
        self.assertNotIn('cdc_acm_', source)
        source = re.sub(r'^#include .*$', '', source, flags=re.M)
        prefix = r'''
#include "scott_status_wire.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#define CONFIG_SCOTT_UART_STATUS 1
#define CONFIG_SCOTT_UART_STATUS_TX test_pin
#define UART_NUM_1 1
#define UART_PIN_NO_CHANGE -1
#define UART_DATA_8_BITS 8
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 1
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_SCLK_DEFAULT 0
#define GPIO_IS_VALID_OUTPUT_GPIO(p) ((p)>=0&&(p)<=48)
#define ESP_OK 0
#define ESP_LOGE(...) ((void)0)
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define pdMS_TO_TICKS(ms) (ms)
#define pdPASS 1
typedef struct {int baud_rate,data_bits,parity,stop_bits,flow_ctrl,source_clk;} uart_config_t;
static int test_pin=8,installed,deleted,created,writes,task_ok=1,fail_param;
static uint32_t time_ms=100;
static uint8_t sent[64];static jmp_buf tick;
static int uart_param_config(int u,const uart_config_t *c){assert(u==1&&c->baud_rate==115200);return fail_param;}
static int uart_set_pin(int u,int tx,int rx,int rts,int cts){assert(u==1&&tx==test_pin&&rx==-1&&rts==-1&&cts==-1);return 0;}
static int uart_driver_install(int u,int rx,int tx,int events,void *q,int f){assert(u==1&&rx==256&&!tx&&!events&&!q&&!f);installed++;return 0;}
static int uart_driver_delete(int u){assert(u==1);deleted++;return 0;}
static int uart_tx_chars(int u,const char *p,unsigned n){assert(u==1&&n==64);memcpy(sent,p,n);writes++;return 0;}
static int xTaskCreate(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned priority,void *handle){(void)fn;assert(!strcmp(name,"status_uart")&&stack==2048&&!arg&&priority==1&&!handle);created++;return task_ok;}
static void vTaskDelay(unsigned ms){assert(ms==500);longjmp(tick,1);}
static uint64_t esp_timer_get_time(void){return (uint64_t)time_ms*1000;}
static uint32_t esp_random(void){return 42;}
typedef struct {char version[32];} desc_t;
static const desc_t *esp_app_get_description(void){static desc_t d={"0.19.2-m38"};return &d;}
'''
        cases = r'''
int main(void){
 test_pin=19;scott_uart_status_init();assert(!installed&&!created);
 test_pin=7;scott_uart_status_init();assert(!installed&&!created);
 test_pin=8;fail_param=1;scott_uart_status_init();assert(!installed);fail_param=0;
 task_ok=0;scott_uart_status_init();assert(installed==1&&deleted==1);task_ok=1;
 scott_uart_status_init();assert(installed==2&&created==2);
 if(!setjmp(tick))sender(NULL);assert(!writes);
 scott_status_t s={.generation=8,.revision=9,.slot=1,.flags=STATUS_HEALTHY,.baseline_reason=3,.baseline_control=0,.baseline_address=0x1252};
 scott_uart_status_publish(&s);s.slot=9;time_ms=600;
 if(!setjmp(tick))sender(NULL);assert(writes==1);
 scott_status_t parsed;assert(scott_status_decode(sent,&parsed));
 assert(parsed.boot==42&&parsed.sequence==1&&parsed.slot==1&&parsed.source_age_ms==500&&parsed.baseline_address==0x1252);
 /* uart_tx_chars reported no FIFO space; exactly one disposable send, no retry. */
 time_ms=3100;if(!setjmp(tick))sender(NULL);assert(writes==2);
 assert(scott_status_decode(sent,&parsed)&&parsed.source_age_ms==3000);
 puts("UART adapter: pin guard, init failure containment, copied cache, age, framing, nonblocking loss/no retry passed (offline)");
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            unit = root / 'test.c'
            unit.write_text(prefix + source + cases)
            exe = root / 'test.exe'
            cc = os.environ.get('CC', 'cc')
            wire = str(SHARED / 'scott_status_wire.c')
            if Path(cc).name.lower() in ('cl', 'cl.exe'):
                args = [cc, '/nologo', '/std:c11', '/I' + str(SHARED), str(unit), wire,
                        '/Fe:' + str(exe), '/Fo:' + str(root) + os.sep]
            else:
                args = [cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(SHARED),
                        str(unit), wire, '-o', str(exe)]
            subprocess.run(args, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
