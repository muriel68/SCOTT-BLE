"""Real NimBLE lifecycle code with deterministic host fakes; no radio or DSP."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

PROJECT = Path(__file__).resolve().parents[1]

class BleRecovery(unittest.TestCase):
    def test_actual_host_lifecycle(self):
        source = (PROJECT / 'main/scott_ble.c').read_text()
        lifecycle = source[source.index('// BLE-only recovery'):source.index('static void host_task(')]
        for forbidden in ('cdc_acm_', 'scott_manual_command', 'esp_restart', 'scott_parameter_request'):
            self.assertNotIn(forbidden, lifecycle)
        self.assertIn('client_access(conn,attr,ctx->op)', source)
        prefix = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
static unsigned first_logs;
static void log_line(const char *format,...){if(!strncmp(format,"FIRST_GATT_ACCESS",17))++first_logs;}
#define ESP_LOGI(tag,...) log_line(__VA_ARGS__)
#define ESP_LOGW(tag,...) log_line(__VA_ARGS__)
#define ESP_LOGE(tag,...) log_line(__VA_ARGS__)
#define portENTER_CRITICAL(p) (void)(p)
#define portEXIT_CRITICAL(p) (void)(p)
#define BLE_HS_CONN_HANDLE_NONE 65535u
#define BLE_ERR_REM_USER_CONN_TERM 19u
#define BLE_HS_ADV_F_DISC_GEN 1
#define BLE_HS_ADV_F_BREDR_UNSUP 2
#define BLE_GAP_CONN_MODE_UND 1
#define BLE_GAP_DISC_MODE_GEN 1
#define BLE_HS_FOREVER (-1)
#define BLE_GAP_EVENT_CONNECT 1
#define BLE_GAP_EVENT_DISCONNECT 2
#define BLE_GAP_EVENT_ADV_COMPLETE 3
struct ble_npl_event{int unused;};
struct ble_npl_callout{bool active;uint32_t delay;};
struct ble_gap_event{int type;struct {int status;uint16_t conn_handle;} connect;struct {int reason;} disconnect;struct {int reason;} adv_complete;};
typedef struct {int unused;} ble_uuid128_t;
struct ble_hs_adv_fields{int flags;ble_uuid128_t *uuids128;int num_uuids128,uuids128_is_complete;const uint8_t *name;int name_len,name_is_complete;};
struct ble_gap_adv_params{int conn_mode,disc_mode;};
static bool connected,adv_active;
static uint16_t connection_handle=BLE_HS_CONN_HANDLE_NONE,terminated_handle;
static uint8_t addr_type;
static uint32_t epoch;
static int mux,adv_failures,timer_error,terminate_error;
static unsigned starts,terminations;
static int64_t now_us;
static const ble_uuid128_t service={0};
static int64_t esp_timer_get_time(void){return now_us;}
static uint32_t ble_npl_time_ms_to_ticks32(uint32_t ms){return ms;}
static int ble_npl_callout_reset(struct ble_npl_callout *c,uint32_t t){if(timer_error)return timer_error;c->active=true;c->delay=t;return 0;}
static void ble_npl_callout_stop(struct ble_npl_callout *c){c->active=false;}
static int ble_gap_adv_active(void){return adv_active;}
static int ble_gap_adv_set_fields(const struct ble_hs_adv_fields *f){assert(f->num_uuids128==1);return 0;}
static int ble_gap_adv_rsp_set_fields(const struct ble_hs_adv_fields *f){assert(f->name_len==9);return 0;}
static int ble_gap_adv_start(uint8_t a,void *d,int duration,const struct ble_gap_adv_params *p,int (*cb)(struct ble_gap_event *,void *),void *arg){(void)a;(void)d;(void)p;(void)cb;(void)arg;assert(duration==BLE_HS_FOREVER);++starts;if(adv_failures){--adv_failures;return 7;}adv_active=true;return 0;}
static int ble_gap_terminate(uint16_t handle,uint8_t reason){assert(reason==BLE_ERR_REM_USER_CONN_TERM);++terminations;terminated_handle=handle;return terminate_error;}
static int ble_hs_util_ensure_addr(int a){(void)a;return 0;}
static int ble_hs_id_infer_auto(int a,uint8_t *out){(void)a;*out=0;return 0;}
'''
        cases = r'''
static void connect_peer(uint16_t handle){adv_active=false;struct ble_gap_event e={.type=BLE_GAP_EVENT_CONNECT};e.connect.conn_handle=handle;gap_event(&e,NULL);}
static void detach(void){struct ble_gap_event e={.type=BLE_GAP_EVENT_DISCONNECT};e.disconnect.reason=19;gap_event(&e,NULL);}
static void fire(void){if(!connected&&!adv_active)now_us=(int64_t)radio_due*1000;radio_recovery.active=false;radio_recover(NULL);}
int main(void){
 sync_host();assert(adv_active&&starts==1);advertise();assert(starts==1);
 connect_peer(1);assert(connected&&radio_recovery.active&&radio_recovery.delay==20000);advertise();assert(starts==1);
 now_us=10000000;fire();assert(terminations==0&&radio_recovery.delay==10000); // Old queued event cannot expire a new deadline.
 now_us=20000000;fire();assert(terminations==1&&terminated_handle==1&&connected); // Await actual GAP disconnect.
 detach();assert(!connected&&adv_active&&epoch==2);
 connect_peer(2);client_access(1,20,0);assert(!client_seen&&radio_recovery.active);client_access(2,20,0);assert(client_seen&&!radio_recovery.active&&first_logs==1);client_access(2,20,0);assert(first_logs==1);
 now_us=1000000000;fire();assert(terminations==1&&connected); // Established idle peer is never expired.
 detach();connect_peer(3);terminate_error=7;now_us+=20000000;fire();assert(terminations==2&&connected); // Failed termination is not silently treated as disconnection.
 adv_active=false;reset_host(3);assert(!connected&&!radio_recovery.active);terminate_error=0;
 starts=0;adv_failures=4;sync_host();assert(starts==1&&radio_recovery.delay==250);radio_recover(NULL);assert(starts==1&&radio_recovery.delay==250);fire();assert(starts==2&&radio_recovery.delay==1000);fire();assert(starts==3&&radio_recovery.delay==3000);fire();assert(starts==4&&!radio_recovery.active&&!adv_active); // Initial attempt plus exactly three retries.
 sync_host();assert(adv_active&&starts==5);adv_active=false;struct ble_gap_event e={.type=BLE_GAP_EVENT_ADV_COMPLETE};e.adv_complete.reason=7;gap_event(&e,NULL);assert(radio_recovery.active&&radio_recovery.delay==250);fire();assert(adv_active);
 adv_active=false;timer_error=1;adv_failures=1;sync_host();assert(!radio_recovery.active); // Explicit timer failure, no uncontrolled loop.
 puts("BLE lifecycle: bootstrap-only termination, first GATT, idle retention, stale handle/deadline, confirmed GAP cleanup and bounded advertising retries passed");return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix='scott-ble-recovery-') as tmp:
            root = Path(tmp)
            unit, exe = root / 'test.c', root / 'test.exe'
            unit.write_text(prefix + lifecycle + cases)
            cc = os.environ.get('CC', 'cc')
            if Path(cc).name.lower() in ('cl', 'cl.exe'):
                args = [cc, '/nologo', '/std:c11', str(unit), '/Fe:' + str(exe), '/Fo:' + str(root) + os.sep]
            else:
                args = [cc, '-std=c11', '-Wall', '-Wextra', '-Werror', str(unit), '-o', str(exe)]
            subprocess.run(args, check=True)
            subprocess.run([str(exe)], check=True)

if __name__ == '__main__':
    unittest.main()
