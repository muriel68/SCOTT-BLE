#include "scott_ble.h"
#include "sdkconfig.h"
#include "scott_curve.h"
#include "scott_mic_ble.h"
#include "scott_spectrum_service.h"
#include "scott_research_ble.h"
#include "scott_slot_ble.h"
#include "scott_mini_ble.h"
#include "scott_diag.h"
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
// a5c03000-7be1-4d9b-92ae-53434f545400, ...01 command, ...02 state, ...03 telemetry
#define UUID(last) BLE_UUID128_INIT(last,0x54,0x54,0x4f,0x43,0x53,0xae,0x92,0x9b,0x4d,0xe1,0x7b,0x00,0x30,0xc0,0xa5)
static const ble_uuid128_t service=UUID(0),command_uuid=UUID(1),state_uuid=UUID(2),telemetry_uuid=UUID(3),mapping_uuid[]={UUID(4),UUID(5),UUID(6)},curve_uuid=UUID(7),curve_info_uuid=UUID(8),mic_state_uuid=UUID(9),mic_result_uuid=UUID(10),research_state_uuid=UUID(11),research_result_uuid=UUID(12),slot_uuid=UUID(13),slot_page_uuid=UUID(14),mini_uuid=UUID(15),names_uuid=UUID(16),eq_view_uuid=UUID(17),spectrum_uuid=UUID(18),diag_uuid=UUID(19);
static uint16_t state_handle,telemetry_handle,mapping_handle[3],curve_handle,curve_info_handle,mic_state_handle,mic_result_handle,research_state_handle,research_result_handle,slot_handle,slot_page_handle,mini_handle,names_handle,eq_view_handle,spectrum_handle,diag_handle,connection_handle=BLE_HS_CONN_HANDLE_NONE;
static uint8_t addr_type,state_cache[20],telemetry_cache[56],mapping_cache[3][MANUAL_MAPPING_BYTES];
static uint8_t curve_cache[SCOTT_CURVE_PACKET],curve_info_cache[SCOTT_CURVE_INFO],curve_group,curve_page,curve_mask;
static bool curve_pending;
static uint32_t curve_serial,curve_token,curve_calc_us;
static uint32_t epoch;
static bool connected;
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
typedef struct { manual_command_t command; uint32_t epoch; uint64_t received_ms; } queued_t;
static QueueHandle_t commands;
static void client_access(uint16_t conn,uint16_t attr,unsigned op);
static int access_cb(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg)
{
 (void)arg;client_access(conn,attr,ctx->op);
 if(attr==diag_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[8];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=8||ble_hs_mbuf_to_flat(ctx->om,p,8,&n)||!scott_diag_select(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[DIAG_PACKET];scott_diag_page(p);return os_mbuf_append(ctx->om,p,sizeof(p))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==spectrum_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[6];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=6||ble_hs_mbuf_to_flat(ctx->om,p,6,&n)||!scott_spectrum_request(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[SPECTRUM_BYTES];scott_spectrum_status(p);return os_mbuf_append(ctx->om,p,sizeof(p))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==eq_view_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[16];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=16||ble_hs_mbuf_to_flat(ctx->om,p,16,&n)||!scott_mini_eq_request(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[EQ_VIEW_BYTES];scott_mini_eq_result(p);return os_mbuf_append(ctx->om,p,sizeof(p))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==mini_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[16];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=16||ble_hs_mbuf_to_flat(ctx->om,p,16,&n)||!scott_mini_request(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[64];scott_mini_status(p);return os_mbuf_append(ctx->om,p,64)?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==names_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[12];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=12||ble_hs_mbuf_to_flat(ctx->om,p,12,&n)||!scott_mini_select(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[176];scott_mini_page(p);return os_mbuf_append(ctx->om,p,176)?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==slot_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[16];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=16||ble_hs_mbuf_to_flat(ctx->om,p,16,&n)||!scott_slot_request(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[SLOT_STATUS_BYTES];scott_slot_status(p);return os_mbuf_append(ctx->om,p,sizeof(p))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==slot_page_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[12];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=12||ble_hs_mbuf_to_flat(ctx->om,p,12,&n)||!scott_slot_select(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[SLOT_PAGE_BYTES];scott_slot_page(p);return os_mbuf_append(ctx->om,p,sizeof(p))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==research_state_handle||attr==research_result_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[8];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=8||ble_hs_mbuf_to_flat(ctx->om,p,8,&n))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;bool ok=attr==research_state_handle?scott_research_request(p,n):scott_research_select(p,n);return ok?0:BLE_ATT_ERR_UNLIKELY;}
  uint8_t p[RESEARCH_PACKET];size_t n=attr==research_state_handle?RESEARCH_STATUS:RESEARCH_PACKET;if(attr==research_state_handle)scott_research_status(p);else scott_research_chunk(p);return os_mbuf_append(ctx->om,p,n)?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==mic_state_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[7];uint16_t n=0;unsigned size=OS_MBUF_PKTLEN(ctx->om);if((size!=6&&size!=7)||ble_hs_mbuf_to_flat(ctx->om,p,7,&n)||!scott_mic_ble_request(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[MIC_STATUS_BYTES];scott_mic_ble_status(p);return os_mbuf_append(ctx->om,p,sizeof(p))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==mic_result_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t p[6];uint16_t n=0;if(OS_MBUF_PKTLEN(ctx->om)!=6||ble_hs_mbuf_to_flat(ctx->om,p,6,&n)||!scott_mic_ble_select(p,n))return BLE_ATT_ERR_UNLIKELY;return 0;}
  uint8_t p[MIC_CHUNK_BYTES];scott_mic_ble_chunk(p);return os_mbuf_append(ctx->om,p,sizeof(p))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
 }
 if(attr==curve_handle){
  if(ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR){uint8_t request[8]={0};uint16_t n=0;
   unsigned size=OS_MBUF_PKTLEN(ctx->om);if((size!=3&&size!=8)||ble_hs_mbuf_to_flat(ctx->om,request,sizeof(request),&n)||request[1]>=3)return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
   bool compact=size==8&&request[0]==3;unsigned mask=compact?request[3]:0;
   if((!compact&&(size!=3||request[0]!=2))||mask>3||request[2]>=(mask==0?16:mask==3?8:4))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
   uint32_t token=compact?((uint32_t)request[4]<<24|(uint32_t)request[5]<<16|(uint32_t)request[6]<<8|request[7]):0;
   if(compact&&!token)return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
   portENTER_CRITICAL(&mux);curve_group=request[1];curve_page=request[2];curve_mask=(uint8_t)mask;curve_token=token;curve_pending=true;++curve_serial;
   memset(curve_cache,0,sizeof(curve_cache));curve_cache[0]=compact?3:2;portEXIT_CRITICAL(&mux);return 0;
  }
  uint8_t data[SCOTT_CURVE_PACKET];portENTER_CRITICAL(&mux);memcpy(data,curve_cache,sizeof(data));portEXIT_CRITICAL(&mux);
  return os_mbuf_append(ctx->om,data,sizeof(data))==0?0:BLE_ATT_ERR_INSUFFICIENT_RES;
 }
 if(attr==curve_info_handle){uint8_t data[SCOTT_CURVE_INFO];portENTER_CRITICAL(&mux);memcpy(data,curve_info_cache,sizeof(data));portEXIT_CRITICAL(&mux);
  return os_mbuf_append(ctx->om,data,sizeof(data))==0?0:BLE_ATT_ERR_INSUFFICIENT_RES;
 }
 if (ctx->op==BLE_GATT_ACCESS_OP_WRITE_CHR) {
  uint8_t bytes[16]; queued_t q; uint16_t n=0;
  if (OS_MBUF_PKTLEN(ctx->om)!=sizeof(bytes)||ble_hs_mbuf_to_flat(ctx->om,bytes,sizeof(bytes),&n)||
   !scott_manual_decode(bytes,n,&q.command)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
#if CONFIG_SCOTT_TEN_BAND_BENCH_WRITES
  if(bytes[0]!=2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN; // Old client must not hide partial-output coverage.
#endif
  q.received_ms=(uint64_t)esp_timer_get_time()/1000;portENTER_CRITICAL(&mux); q.epoch=epoch; bool valid=connected; portEXIT_CRITICAL(&mux);
  if (!valid||xQueueSend(commands,&q,0)!=pdTRUE) return BLE_ATT_ERR_INSUFFICIENT_RES;
  return 0;
 }
 for(unsigned g=0;g<3;++g) if(attr==mapping_handle[g]) {
  uint8_t data[MANUAL_MAPPING_BYTES];portENTER_CRITICAL(&mux);memcpy(data,mapping_cache[g],sizeof(data));portEXIT_CRITICAL(&mux);
  return os_mbuf_append(ctx->om,data,sizeof(data))==0?0:BLE_ATT_ERR_INSUFFICIENT_RES;
 }
 uint8_t data[56];size_t n=attr==state_handle?20:56;portENTER_CRITICAL(&mux);
 memcpy(data,attr==state_handle?state_cache:telemetry_cache,n); portEXIT_CRITICAL(&mux);
 return os_mbuf_append(ctx->om,data,n)==0?0:BLE_ATT_ERR_INSUFFICIENT_RES;
}
static const struct ble_gatt_svc_def services[]={
 {.type=BLE_GATT_SVC_TYPE_PRIMARY,.uuid=&service.u,.characteristics=(struct ble_gatt_chr_def[]){
  {.uuid=&command_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_WRITE},
  {.uuid=&state_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_NOTIFY,.val_handle=&state_handle},
  {.uuid=&telemetry_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_NOTIFY,.val_handle=&telemetry_handle},
  {.uuid=&mapping_uuid[0].u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ,.val_handle=&mapping_handle[0]},
  {.uuid=&mapping_uuid[1].u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ,.val_handle=&mapping_handle[1]},
  {.uuid=&mapping_uuid[2].u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ,.val_handle=&mapping_handle[2]},
  {.uuid=&curve_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&curve_handle},
  {.uuid=&curve_info_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ,.val_handle=&curve_info_handle},
  {.uuid=&mic_state_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_NOTIFY,.val_handle=&mic_state_handle},
  {.uuid=&mic_result_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&mic_result_handle},
  {.uuid=&research_state_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&research_state_handle},
  {.uuid=&research_result_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&research_result_handle},
  {.uuid=&slot_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&slot_handle},
  {.uuid=&spectrum_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_NOTIFY,.val_handle=&spectrum_handle},
  {.uuid=&eq_view_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&eq_view_handle},
  {.uuid=&mini_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&mini_handle},
  {.uuid=&names_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&names_handle},
  {.uuid=&slot_page_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&slot_page_handle},
  {.uuid=&diag_uuid.u,.access_cb=access_cb,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE,.val_handle=&diag_handle},{0}}},{0}};
// BLE-only recovery runs on the NimBLE host event queue, never the USB owner.
#define BLE_BOOTSTRAP_MS 20000u
static struct ble_npl_callout radio_recovery;
static bool client_seen;
static unsigned advertising_retries;
static uint64_t bootstrap_deadline,radio_due;
static void advertise(void);
static uint64_t radio_now(void){return (uint64_t)esp_timer_get_time()/1000;}
static void radio_schedule(uint32_t ms)
{
 radio_due=radio_now()+ms;
 int rc=ble_npl_callout_reset(&radio_recovery,ble_npl_time_ms_to_ticks32(ms));
 if(rc){ESP_LOGE("SCOTT_BLE","RECOVERY_TIMER_FAILED status=%d",rc);}
}
static void retry_advertising(void)
{
 static const uint32_t delays[]={250,1000,3000};
 if(connected||ble_gap_adv_active())return;
 if(advertising_retries<3){radio_schedule(delays[advertising_retries++]);}
 else{ESP_LOGE("SCOTT_BLE","ADVERTISE_GIVE_UP retries=3; no hardware reset");}
}
static void radio_recover(struct ble_npl_event *event)
{
 (void)event;
 if((connected&&client_seen)||(!connected&&ble_gap_adv_active()))return;
 uint64_t due_now=radio_now();
 if(due_now<radio_due){radio_schedule((uint32_t)(radio_due-due_now));return;}
 if(connected){
  if(client_seen)return;
  uint64_t now=radio_now();
  if(now<bootstrap_deadline){radio_schedule((uint32_t)(bootstrap_deadline-now));return;}
  ESP_LOGW("SCOTT_BLE","BOOTSTRAP_TIMEOUT handle=%u epoch=%lu no_SCOTT_GATT_access_ms=%u; BLE disconnect only",connection_handle,(unsigned long)epoch,BLE_BOOTSTRAP_MS);
  int rc=ble_gap_terminate(connection_handle,BLE_ERR_REM_USER_CONN_TERM);
  if(rc){ESP_LOGE("SCOTT_BLE","BLE_TERMINATE_FAILED status=%d; no USB or hardware reset",rc);}
 }else if(!ble_gap_adv_active()){advertise();}
}
static void client_access(uint16_t conn,uint16_t attr,unsigned op)
{
 portENTER_CRITICAL(&mux);bool first=connected&&conn==connection_handle&&!client_seen;
 if(first){client_seen=true;}portEXIT_CRITICAL(&mux);
 if(first){
  ble_npl_callout_stop(&radio_recovery);
  ESP_LOGI("SCOTT_BLE","FIRST_GATT_ACCESS handle=%u attr=%u op=%u epoch=%lu; idle link retained",conn,attr,op,(unsigned long)epoch);
 }
}
static int gap_event(struct ble_gap_event *e,void *arg)
{
 (void)arg;
#if CONFIG_SCOTT_LIVE_SPECTRUM
 if(e->type==BLE_GAP_EVENT_SUBSCRIBE&&e->subscribe.attr_handle==spectrum_handle){scott_spectrum_subscribed(e->subscribe.cur_notify);return 0;}
 if(e->type==BLE_GAP_EVENT_DISCONNECT)scott_spectrum_subscribed(false);
#endif
 switch(e->type){
 case BLE_GAP_EVENT_CONNECT:
  if(!e->connect.status){
   portENTER_CRITICAL(&mux);connected=true;connection_handle=e->connect.conn_handle;client_seen=false;++epoch;portEXIT_CRITICAL(&mux);
#if CONFIG_SCOTT_DIAGNOSTICS
   scott_diag_event(2,0,J_BLE_CONNECT,0,epoch,connection_handle,0,0);
#endif
   advertising_retries=0;bootstrap_deadline=radio_now()+BLE_BOOTSTRAP_MS;radio_schedule(BLE_BOOTSTRAP_MS);
   ESP_LOGI("SCOTT_BLE","CONNECTED handle=%u epoch=%lu bootstrap_ms=%u bench_unauthenticated=1; DSP session unchanged",connection_handle,(unsigned long)epoch,BLE_BOOTSTRAP_MS);
  }else{
#if CONFIG_SCOTT_DIAGNOSTICS
   scott_diag_event(2,1,J_BLE_ERROR,0,epoch,e->connect.status,1,0);
#endif
   ESP_LOGW("SCOTT_BLE","CONNECT_FAILED status=%d",e->connect.status);
   advertising_retries=0;advertise();
  }
  break;
 case BLE_GAP_EVENT_DISCONNECT:
  ble_npl_callout_stop(&radio_recovery);
  portENTER_CRITICAL(&mux);connected=false;client_seen=false;connection_handle=BLE_HS_CONN_HANDLE_NONE;++epoch;portEXIT_CRITICAL(&mux);
  ESP_LOGI("SCOTT_BLE","DISCONNECTED reason=%d: discard queued controls; no automatic DSP restoration",e->disconnect.reason);
#if CONFIG_SCOTT_DIAGNOSTICS
  scott_diag_event(2,1,J_BLE_DISCONNECT,0,epoch,e->disconnect.reason,0,0);
#endif
  advertising_retries=0;advertise();break;
 case BLE_GAP_EVENT_ADV_COMPLETE:
  ESP_LOGW("SCOTT_BLE","ADV_COMPLETE reason=%d",e->adv_complete.reason);retry_advertising();break;
 default:break;
 }
 return 0;
}
static void advertise(void)
{
 if(connected||ble_gap_adv_active())return;
 struct ble_hs_adv_fields f={0};f.flags=BLE_HS_ADV_F_DISC_GEN|BLE_HS_ADV_F_BREDR_UNSUP;
 f.uuids128=(ble_uuid128_t *)&service;f.num_uuids128=1;f.uuids128_is_complete=1;
 struct ble_hs_adv_fields scan={0};scan.name=(const uint8_t *)"SCOTT-M30";scan.name_len=9;scan.name_is_complete=1;
 struct ble_gap_adv_params params={.conn_mode=BLE_GAP_CONN_MODE_UND,.disc_mode=BLE_GAP_DISC_MODE_GEN};
 int rc=ble_gap_adv_set_fields(&f);
 if(!rc)rc=ble_gap_adv_rsp_set_fields(&scan);
 if(!rc)rc=ble_gap_adv_start(addr_type,NULL,BLE_HS_FOREVER,&params,gap_event,NULL);
 if(rc){
#if CONFIG_SCOTT_DIAGNOSTICS
 scott_diag_event(2,1,J_BLE_ERROR,0,epoch,(uint32_t)rc,2,advertising_retries);
#endif
 ESP_LOGE("SCOTT_BLE","ADVERTISE_FAILED status=%d retry=%u",rc,advertising_retries);retry_advertising();}
 else{ESP_LOGI("SCOTT_BLE","ADVERTISING name=SCOTT-M30 epoch=%lu",(unsigned long)epoch);}
}
static void sync_host(void)
{
 advertising_retries=0;
 if(!ble_hs_util_ensure_addr(0)&&!ble_hs_id_infer_auto(0,&addr_type)){advertise();}
 else{ESP_LOGE("SCOTT_BLE","ADDRESS_FAILED");}
}
static void reset_host(int reason)
{
 ble_npl_callout_stop(&radio_recovery);
 portENTER_CRITICAL(&mux);connected=false;client_seen=false;connection_handle=BLE_HS_CONN_HANDLE_NONE;++epoch;portEXIT_CRITICAL(&mux);
#if CONFIG_SCOTT_DIAGNOSTICS
 scott_diag_event(2,2,J_BLE_ERROR,0,epoch,(uint32_t)reason,0,0);
#endif
 ESP_LOGE("SCOTT_BLE","HOST_RESET reason=%d; no USB reset",reason);
}
static void host_task(void *unused) { (void)unused; nimble_port_run(); nimble_port_freertos_deinit(); }
bool scott_ble_start(void)
{
 commands=xQueueCreate(16,sizeof(queued_t)); if (!commands) return false;
 // SDK radio calibration storage only; no profile, EQ state, preferences or BLE bonds persisted.
 if (nvs_flash_init()!=ESP_OK||nimble_port_init()!=ESP_OK) return false;
 if(ble_npl_callout_init(&radio_recovery,nimble_port_get_dflt_eventq(),radio_recover,NULL)){ESP_LOGE("SCOTT_BLE","RECOVERY_INIT_FAILED");return false;}
 ble_hs_cfg.sync_cb=sync_host; ble_hs_cfg.reset_cb=reset_host;
 ble_hs_cfg.sm_io_cap=BLE_HS_IO_NO_INPUT_OUTPUT; ble_hs_cfg.sm_bonding=0; ble_hs_cfg.sm_mitm=0;
 // No security initiation or authenticated/encrypted GATT requirement. No stored bonds.
 ESP_LOGW("SCOTT_BLE","BENCH_ONLY: unauthenticated BLE; not for unrestricted vehicle control");
 ble_svc_gap_init(); ble_svc_gatt_init();
 if (ble_svc_gap_device_name_set("SCOTT-M30")||ble_gatts_count_cfg(services)||ble_gatts_add_svcs(services)) return false;
 if(!scott_mini_init())ESP_LOGW("SCOTT_BLE","MINI_UNAVAILABLE: PSRAM allocation failed; engineering console retained");
 if(!scott_slot_service_init())ESP_LOGW("SCOTT_BLE","SLOT_INSPECTION_UNAVAILABLE: PSRAM allocation failed; existing features remain");
 if(!scott_mic_ble_init())ESP_LOGE("SCOTT_BLE","MIC_CONTROL_INIT_FAILED: microphone unavailable; EQ/USB startup continues");
 nimble_port_freertos_init(host_task); return true;
}
uint32_t scott_ble_epoch(void)
{ portENTER_CRITICAL(&mux); uint32_t value=epoch; portEXIT_CRITICAL(&mux); return value; }
bool scott_ble_connected(void)
{ portENTER_CRITICAL(&mux); bool c=connected; portEXIT_CRITICAL(&mux); return c; }
bool scott_ble_take(manual_command_t *out,uint64_t *received_ms)
{
 queued_t q;
 // Bounded work even under a flooding peer.
 for (unsigned i=0;i<16&&xQueueReceive(commands,&q,0)==pdTRUE;++i) {
  portENTER_CRITICAL(&mux); bool valid=connected&&q.epoch==epoch; portEXIT_CRITICAL(&mux);
  if (valid) { *out=q.command;*received_ms=q.received_ms; return true; }
 }
 return false;
}
static void notify(uint16_t characteristic,const uint8_t *data,size_t n)
{
 portENTER_CRITICAL(&mux); uint16_t handle=connection_handle; portEXIT_CRITICAL(&mux);
 if (handle!=BLE_HS_CONN_HANDLE_NONE) {
  struct os_mbuf *om=ble_hs_mbuf_from_flat(data,n);
  if (om) (void)ble_gatts_notify_custom(handle,characteristic,om); // NimBLE consumes om even on error
 }
}
void scott_ble_value(const scott_manual_t *m,unsigned g,unsigned b)
{
 uint8_t data[56]; scott_manual_timing(m,g,b,data);
 portENTER_CRITICAL(&mux); bool changed=memcmp(data,telemetry_cache,sizeof(data))!=0; memcpy(telemetry_cache,data,sizeof(data)); portEXIT_CRITICAL(&mux);
 if (changed) notify(telemetry_handle,data,sizeof(data));
}
void scott_ble_publish(const scott_manual_t *m,unsigned usb_state,bool ready)
{
 for(unsigned g=0;g<3;++g) {
  uint8_t map[MANUAL_MAPPING_BYTES];scott_manual_mapping(m,g,map);
  portENTER_CRITICAL(&mux);memcpy(mapping_cache[g],map,sizeof(map));portEXIT_CRITICAL(&mux);
 }
 uint8_t data[20]={2,(uint8_t)scott_ble_connected(),(uint8_t)usb_state,(uint8_t)ready};
 data[4]=(uint8_t)(m->generation>>24); data[5]=(uint8_t)(m->generation>>16); data[6]=(uint8_t)(m->generation>>8); data[7]=(uint8_t)m->generation;
 for (unsigned g=0;g<3;++g) { uint16_t mask=scott_manual_available(m,g); data[8+2*g]=(uint8_t)(mask>>8); data[9+2*g]=(uint8_t)mask; }
 data[14]=m->enabled; data[15]=m->fault; data[16]=m->active; data[17]=(uint8_t)m->coalesced;
 data[18]=(uint8_t)m->rejected; data[19]=(uint8_t)m->transactions;
 portENTER_CRITICAL(&mux); bool changed=memcmp(data,state_cache,20)!=0; memcpy(state_cache,data,20); portEXIT_CRITICAL(&mux);
 if (changed) notify(state_handle,data,sizeof(data));
}

void scott_ble_curves(const scott_response_model_t *model,const scott_manual_t *manual,const scott_live_t *live,unsigned slot,unsigned index)
{
 scott_research_context(model,manual,live);
 uint8_t info[SCOTT_CURVE_INFO];scott_curve_info(model,live,manual,slot,index,info);
 portENTER_CRITICAL(&mux);memcpy(curve_info_cache,info,sizeof(info));
 for(unsigned i=0;i<4;++i)curve_info_cache[236+i]=(uint8_t)(curve_calc_us>>(24-i*8));
 bool pending=curve_pending;uint8_t group=curve_group,page=curve_page,mask=curve_mask;uint32_t serial=curve_serial,token=curve_token;portEXIT_CRITICAL(&mux);
 if(!pending)return;
 uint8_t data[SCOTT_CURVE_PACKET];int64_t started=esp_timer_get_time();if(token)(void)scott_curve_update(model,manual,live,slot,index,group,page,mask,token,data);else (void)scott_curve_page(model,manual,live,slot,index,group,page,data);curve_calc_us+=(uint32_t)(esp_timer_get_time()-started);
 portENTER_CRITICAL(&mux);if(serial==curve_serial){memcpy(curve_cache,data,sizeof(data));curve_pending=false;}for(unsigned i=0;i<4;++i)curve_info_cache[236+i]=(uint8_t)(curve_calc_us>>(24-i*8));portEXIT_CRITICAL(&mux);
}

void scott_ble_mic_notify(const uint8_t *data,size_t n){if(mic_state_handle)notify(mic_state_handle,data,n);}

void scott_ble_invalidate_curves(void){portENTER_CRITICAL(&mux);curve_info_cache[1]=0;curve_info_cache[79]=1;curve_cache[1]=0;curve_pending=false;portEXIT_CRITICAL(&mux);}

// Best-effort telemetry yields to queued/active DSP control. No retry queue.
bool scott_ble_spectrum_notify(const uint8_t *p,size_t n){
 portENTER_CRITICAL(&mux);uint16_t handle=connection_handle;bool busy=state_cache[16]!=0||curve_pending||!state_cache[3];portEXIT_CRITICAL(&mux);
 uint8_t mini[64];scott_mini_status(mini);
 if(handle==BLE_HS_CONN_HANDLE_NONE||busy||mini[15]||mini[29]||mini[36]==1||uxQueueMessagesWaiting(commands))return false;
 struct os_mbuf *om=ble_hs_mbuf_from_flat(p,n);return om&&ble_gatts_notify_custom(handle,spectrum_handle,om)==0;
}
