"""Actual UART command service, fake RTOS/UART and existing-worker admissions."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

PROJECT = Path(__file__).resolve().parents[1]


class Console(unittest.TestCase):
    def test_context_lease_and_worker_routing(self):
        source = (PROJECT / 'main/scott_console_service.c').read_text()
        self.assertNotIn('cdc_acm_', source)
        self.assertNotIn('scott_manual_next', source)
        source = re.sub(r'^#include .*$', '', source, flags=re.M)
        prefix = r'''
#include "scott_console_service.h"
#include "scott_names.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define CONFIG_SCOTT_SCREEN_CONTROL 1
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define UART_NUM_1 1
static uint32_t now_ms=100;static bool ble,proof=true;static scott_names_t names;
static unsigned mini_calls,slot_calls;static uint32_t requested_token;static unsigned requested_op;
static uint8_t transmitted[CONSOLE_STATE_BYTES];
static uint64_t esp_timer_get_time(void){return (uint64_t)now_ms*1000;}
static bool scott_ble_connected(void){return ble;}
static uint32_t scott_ble_epoch(void){return 11;}
static bool ble_command_pending;
static bool scott_ble_take(manual_command_t *c,uint64_t *at){
 if(!ble||!ble_command_pending)return false;
 ble_command_pending=false;
 *c=(manual_command_t){1,0,4,-25,42,2};*at=now_ms;return true;
}
static scott_names_t *scott_mini_names(void){return &names;}
static void scott_mini_status(uint8_t p[64]){memset(p,0,64);p[18]=3;p[19]=132;p[28]=1;}
static uint16_t scott_manual_available(const scott_manual_t *m,unsigned group){(void)m;(void)group;return 1023;}
static bool scott_slot_busy(const scott_slot_t *s){return s->phase==SLOT_QUERY_WAIT;}
static bool scott_uart_status_baseline(void){return proof;}
static uint32_t read32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static bool scott_mini_request_for(const uint8_t *p,size_t n,uint32_t epoch){assert(n==16);if(epoch!=scott_control_epoch())return false;mini_calls++;requested_token=read32(p+4);requested_op=p[1];return true;}
static bool scott_slot_request_for(const uint8_t *p,size_t n,uint32_t epoch){assert(n==16);if(epoch!=scott_control_epoch())return false;slot_calls++;requested_token=read32(p+4);requested_op=p[1];return true;}
static int uart_read_bytes(int u,void *p,unsigned n,unsigned wait){(void)u;(void)p;(void)n;(void)wait;return 0;}
static int uart_write_bytes(int u,const void *p,unsigned n){assert(u==1&&n==sizeof(transmitted));memcpy(transmitted,p,n);return (int)n;}
'''
        cases = r'''
static scott_console_command_t request(unsigned op,uint32_t seq){
 scott_console_command_t c={.boot=7,.client=99,.sequence=seq,.operation=(uint8_t)op,.generation=state.generation,.revision=state.revision,.slot=state.slot,.snapshot=state.snapshot,.sample_sequence=wire_sequence};
 memcpy(c.xml,state.xml,32);memcpy(c.live,state.live,32);return c;
}
int main(void){
 scott_console_tick(7,1,now_ms);assert(!scott_control_connected());
 /* Cold start with no UART peer: waiting and polling must never gate BLE.
  * Exercise the real screen-enabled ownership adapter and its BLE delegation. */
 manual_command_t ble_command;uint64_t ble_received;
 for(uint32_t i=2;i<=12;++i){now_ms+=500;scott_console_tick(7,i,now_ms);}
 assert(!lease&&!pending&&!scott_control_connected());
 assert(!scott_control_take(&ble_command,&ble_received));
 ble=true;ble_command_pending=true;
 scott_console_tick(7,13,now_ms);
 assert(scott_control_connected()&&scott_control_epoch()==11);
 assert(scott_control_take(&ble_command,&ble_received));
 assert(ble_command.sequence==42&&ble_command.gain==-25&&ble_received==now_ms);
 assert(!scott_control_take(&ble_command,&ble_received)&&!lease);
 ble=false;assert(!scott_control_connected());
 ble=true;now_ms+=5000;scott_console_tick(7,14,now_ms);
 assert(scott_control_connected()&&scott_control_epoch()==11&&!lease);
 ble=false;
 scott_console_command_t c=request(CONSOLE_HELLO,1);command(&c,now_ms);assert(scott_control_connected());assert(scott_control_epoch()&0x80000000u);
 scott_manual_t m={.healthy=true,.connected=true,.allocated=true,.generation=2,.verified_revision=3,.last_sequence=400};
 scott_overlay_t o={0};scott_gain_t g={.generation=2,.slot=1,.token=500,.verified_binding={true,true,true},.relative_known={true,true,true}};
 scott_slot_t slot={.query_valid=true,.reported=1,.eq_token=4,.bracketed=true,.phase=SLOT_EQ_DONE,.token=600};scott_live_t live={0};uint8_t xml[32];memset(xml,1,32);memset(live.sha256,2,32);names.known[0]=names.known[1]=1;
 for(unsigned i=0;i<30;++i)m.slots[i].member[0].target.verified=m.slots[i].member[1].target.verified=true;
 scott_console_snapshot(&m,&o,&g,&slot,&live,xml);assert(state.eq_known==0x3fffffffu&&state.gain_known==7);
 g.slot=2;scott_console_snapshot(&m,&o,&g,&slot,&live,xml);assert(!state.gain_known);g.slot=1;scott_console_snapshot(&m,&o,&g,&slot,&live,xml);
 c=request(CONSOLE_EQ,2);c.value=25;command(&c,now_ms);assert(!pending);
 c=request(CONSOLE_INSPECT,3);command(&c,now_ms);assert(slot_calls==1&&requested_op==4);
 slot.token=worker_token;slot.phase=SLOT_QUERY_DONE;scott_console_snapshot(&m,&o,&g,&slot,&live,xml);assert(inspected&&result==CONSOLE_CONFIRMED);

 c=request(CONSOLE_EQ,4);c.value=25;command(&c,now_ms);assert(pending&&result==CONSOLE_PENDING&&worker_token>900);
 manual_command_t eq;uint64_t received;assert(scott_control_take(&eq,&received));assert(eq.gain==25&&eq.sequence==worker_token&&eq.generation==2);
 m.slots[0].value=(manual_value_t){.sequence=worker_token,.status=MANUAL_CONFIRMED,.confirmed_known=true,.verified_mask=3,.confirmed=25};
 scott_console_snapshot(&m,&o,&g,&slot,&live,xml);assert(result==CONSOLE_CONFIRMED&&state.eq[0]==25);
 command(&c,now_ms);assert(!pending);c=request(CONSOLE_EQ,5);c.sample_sequence=wire_sequence-4;command(&c,now_ms);assert(!pending);c=request(CONSOLE_EQ,5);c.revision--;command(&c,now_ms);assert(!pending);
 c=request(CONSOLE_EQ,6);c.xml[0]^=1;command(&c,now_ms);assert(!pending);
 c=request(CONSOLE_EQ,7);c.live[0]^=1;command(&c,now_ms);assert(!pending);
 c=request(CONSOLE_GAIN_READ,8);command(&c,now_ms);assert(mini_calls==1&&requested_op==4&&requested_token==worker_token);
 g.token=worker_token;g.state=GAIN_INSPECTED;scott_console_snapshot(&m,&o,&g,&slot,&live,xml);assert(result==CONSOLE_CONFIRMED);
 /* Changed originals prevent destructive fresh-configuration reload. */
 m.slots[0].member[0].baseline=true;m.slots[0].member[0].last[0]=1;scott_console_snapshot(&m,&o,&g,&slot,&live,xml);
 c=request(CONSOLE_INSPECT,9);command(&c,now_ms);assert(slot_calls==1&&result==CONSOLE_CONFIRMED);
 m.slots[0].member[0].last[0]=0;scott_console_snapshot(&m,&o,&g,&slot,&live,xml);
 c=request(CONSOLE_PRESET,10);c.target=2;command(&c,now_ms);assert(slot_calls==2&&requested_op==1);
 slot.token=worker_token;slot.phase=SLOT_QUERY_DONE;scott_console_snapshot(&m,&o,&g,&slot,&live,xml);assert(slot_calls==3&&requested_op==3&&requested_token==worker_token+1);
 /* Mini takeover aborts pending UART intents and retains the original BLE path. */
 ble=true;assert(scott_control_epoch()==11);assert(!scott_control_take(&eq,&received));assert(!lease&&result==CONSOLE_UNCERTAIN);
 ble=false;assert(!scott_control_connected());c=request(CONSOLE_HELLO,11);command(&c,now_ms);assert(scott_control_connected());
 c.client=100;c.sequence=12;command(&c,now_ms);assert(client==99);
 now_ms+=2100;assert(!scott_control_connected());c=request(CONSOLE_HELLO,11);command(&c,now_ms);assert(!scott_control_connected());c=request(CONSOLE_EQ,13);command(&c,now_ms);assert(!pending);
 puts("Console service: exact context, worker-token separation, verified completion, stale/replay rejection, owned-original protection, fresh preset preflight and Mini takeover passed (offline)");
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            unit = root / 'test.c'
            unit.write_text(prefix + source + cases)
            exe = root / 'test.exe'
            cc = os.environ.get('CC', 'cc')
            shared = PROJECT.parent / 'shared'
            files = [str(unit), str(shared / 'scott_console_wire.c'), str(shared / 'scott_status_wire.c')]
            includes = [PROJECT / 'core', PROJECT / 'main', shared]
            if Path(cc).name.lower() in ('cl', 'cl.exe'):
                args = [cc, '/nologo', '/std:c11', *['/I' + str(p) for p in includes], *files,
                        '/Fe:' + str(exe), '/Fo:' + str(root) + os.sep]
            else:
                args = [cc, '-std=c11', '-Wall', '-Wextra', '-Werror', *[v for p in includes for v in ('-I', str(p))], *files, '-o', str(exe)]
            subprocess.run(args, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
