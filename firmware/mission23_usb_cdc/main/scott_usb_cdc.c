#include "scott_diag.h"
// Descriptor diagnostics adapted from the unchanged, hardware-tested Mission 21 inspector.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"
#include "scott_link.h"
#include "scott_startup.h"
#include "scott_config.h"
#include "scott_summary.h"
#include "scott_response.h"
#include "scott_manual.h"
#include "scott_live.h"
#include "scott_ble.h"
#include "scott_research_ble.h"
#include "scott_slot_ble.h"
#include "scott_mini_ble.h"
#include "scott_report.h"
#ifndef CONFIG_SCOTT_GAIN_SUB_BENCH
#define CONFIG_SCOTT_GAIN_SUB_BENCH 0
#endif
#ifndef CONFIG_SCOTT_GAIN_FRONT_VERIFIED
#define CONFIG_SCOTT_GAIN_FRONT_VERIFIED 0
#endif
#ifndef CONFIG_SCOTT_GAIN_REAR_VERIFIED
#define CONFIG_SCOTT_GAIN_REAR_VERIFIED 0
#endif
#ifndef CONFIG_SCOTT_COMPLETION_READS
#define CONFIG_SCOTT_COMPLETION_READS 0
#endif
#ifndef CONFIG_SCOTT_VERBOSE_DIAGNOSTICS
#define CONFIG_SCOTT_VERBOSE_DIAGNOSTICS 0
#endif
#ifndef CONFIG_SCOTT_DETAILED_PROFILE
#define CONFIG_SCOTT_DETAILED_PROFILE 0
#endif
#define PROFILE_DETAILS (CONFIG_SCOTT_DETAILED_PROFILE || CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)
#include "mbedtls/sha256.h"
#include "scott_console_service.h"
#if CONFIG_SCOTT_SCREEN_CONTROL
#define scott_ble_connected scott_control_connected
#define scott_ble_epoch scott_control_epoch
#define scott_ble_take scott_control_take
#endif

#ifndef CONFIG_SCOTT_TEN_BAND_BENCH_WRITES
#define CONFIG_SCOTT_TEN_BAND_BENCH_WRITES 0
#endif
#ifndef CONFIG_SCOTT_MANUAL_WRITES
#define CONFIG_SCOTT_MANUAL_WRITES 0
#endif
static const char *TAG="SCOTT_M30";
static scott_manual_t manual;
static scott_gain_t group_gain;
static scott_overlay_t overlay;
static scott_live_t live_eq;
static unsigned telemetry_cursor;
static bool slot_invalidated;
static unsigned slot_refresh_stage;
static uint8_t slot_refresh_target;
static uint64_t slot_refresh_deadline;
static uint32_t slot_refresh_revision;
static uint64_t last_manual_telemetry;
static uint32_t manual_remote_epoch;
enum { CONFIG_BYTES_LIMIT=4096, TASK_STACK_BYTES=6144 };
static struct {
    usb_host_client_handle_t client;
    usb_device_handle_t device;
    uint8_t pending_address, active_address;
    uint64_t pending_enumerated_ms;
    bool gone;
} inspector;
static scott_link_t link_state;
static scott_startup_t startup;
static scott_config_t configuration;
static scott_response_model_t response_model;
static uint8_t session_xml_sha256[32];
static bool response_attempted;
static bool config_reported;
static uint64_t idle_baseline_ms;
static uint32_t startup_attempts;
static uint64_t attachment_ms, last_wait_log_ms, last_idle_log_ms;
static bool idle_60_reported;
static cdc_acm_dev_hdl_t cdc;
static atomic_bool callback_fault, callback_gone, host_failed;
static atomic_uint active_generation;
typedef struct { size_t length; uint64_t ms; uint32_t generation; uint8_t bytes[SCOTT_RX_LIMIT]; } rx_chunk_t;
static QueueHandle_t rx_queue;
static bool stopped, cleanup_failed, detaching;
static bool names_waiting(void){scott_names_t *n=scott_mini_names();return n&&n->phase==NAMES_READING&&n->reader.waiting;}
static uint64_t now_ms(void) { return (uint64_t)esp_timer_get_time()/1000; }
static bool check(esp_err_t e, const char *operation)
{
    if (e==ESP_OK) return true;
    ESP_LOGE(TAG,"%s failed: %s (0x%x)",operation,esp_err_to_name(e),(unsigned)e);
    return false;
}
static uint16_t le16(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
}

static bool print_configuration(const usb_config_desc_t *config)
{
    const uint8_t *bytes = (const uint8_t *)config;
    const size_t total = config->wTotalLength;
    if (config->bLength < 9 || total < config->bLength || total > CONFIG_BYTES_LIMIT) {
        ESP_LOGE(TAG, "Invalid/unsupported configuration length %u (limit %u)", (unsigned)total, CONFIG_BYTES_LIMIT);
        return false;
    }
    ESP_LOGI(TAG, "CONFIG value=%u interfaces=%u attributes=0x%02x max_power=%u mA total=%u",
             config->bConfigurationValue, config->bNumInterfaces, config->bmAttributes,
             (unsigned)config->bMaxPower * 2, (unsigned)total);
    if (CONFIG_SCOTT_VERBOSE_DIAGNOSTICS) ESP_LOG_BUFFER_HEX_LEVEL(TAG, bytes, total, ESP_LOG_INFO);
    int interface = -1, alternate = -1;
    for (size_t offset = 0; offset < total;) {
        if (total - offset < 2) {
            ESP_LOGE(TAG, "Truncated descriptor header at offset %u", (unsigned)offset);
            return false;
        }
        const uint8_t *d = bytes + offset;
        const size_t length = d[0];
        if (length < 2 || length > total - offset) {
            ESP_LOGE(TAG, "Invalid descriptor length %u at offset %u", (unsigned)length, (unsigned)offset);
            return false;
        }
        ESP_LOGI(TAG, "DESCRIPTOR offset=%u type=0x%02x length=%u", (unsigned)offset, d[1], (unsigned)length);
        if (d[1] == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
            if (length < 9) return check(ESP_ERR_INVALID_SIZE, "interface descriptor");
            interface = d[2]; alternate = d[3];
            ESP_LOGI(TAG, "INTERFACE number=%d alternate=%d endpoints=%u class=%02x subclass=%02x protocol=%02x",
                     interface, alternate, d[4], d[5], d[6], d[7]);
        } else if (d[1] == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
            if (length < 7 || interface < 0) return check(ESP_ERR_INVALID_SIZE, "endpoint descriptor");
            static const char *const types[] = { "control", "isochronous", "bulk", "interrupt" };
            ESP_LOGI(TAG, "ENDPOINT interface=%d alternate=%d address=0x%02x direction=%s type=%s max_packet=%u raw_mps=0x%04x interval=%u",
                     interface, alternate, d[2], (d[2] & 0x80) ? "IN" : "OUT", types[d[3] & 3],
                     (unsigned)(le16(d + 4) & 0x7ff), le16(d + 4), d[6]);
        }
        offset += length;
    }
    return true;
}

static void print_device(void)
{
    const usb_device_desc_t *descriptor = NULL;
    const usb_config_desc_t *configuration = NULL;
    usb_device_info_t info;
    if (!check(usb_host_get_device_descriptor(inspector.device, &descriptor), "get cached device descriptor")) return;
    if (descriptor->bLength != 18 || descriptor->bDescriptorType != USB_B_DESCRIPTOR_TYPE_DEVICE) {
        ESP_LOGE(TAG, "Invalid device descriptor");
        return;
    }
    ESP_LOGI(TAG, "DEVICE address=%u VID=%04x PID=%04x USB=%04x release=%04x class=%02x subclass=%02x protocol=%02x EP0=%u configurations=%u",
             inspector.active_address, descriptor->idVendor, descriptor->idProduct, descriptor->bcdUSB,
             descriptor->bcdDevice, descriptor->bDeviceClass, descriptor->bDeviceSubClass,
             descriptor->bDeviceProtocol, descriptor->bMaxPacketSize0, descriptor->bNumConfigurations);
    if (CONFIG_SCOTT_VERBOSE_DIAGNOSTICS) ESP_LOG_BUFFER_HEX_LEVEL(TAG, descriptor, 18, ESP_LOG_INFO);
    bool complete = check(usb_host_device_info(inspector.device, &info), "get cached device info");
    if (complete) {
        ESP_LOGI(TAG, "DEVICE speed_enum=%u configured_value=%u", (unsigned)info.speed, info.bConfigurationValue);
        if (info.str_desc_manufacturer) { ESP_LOGI(TAG, "MANUFACTURER:"); usb_print_string_descriptor(info.str_desc_manufacturer); }
        if (info.str_desc_product) { ESP_LOGI(TAG, "PRODUCT:"); usb_print_string_descriptor(info.str_desc_product); }
        if (info.str_desc_serial_num) { ESP_LOGI(TAG, "SERIAL:"); usb_print_string_descriptor(info.str_desc_serial_num); }
    }
    if (check(usb_host_get_active_config_descriptor(inspector.device, &configuration), "get cached configuration descriptor"))
        complete = print_configuration(configuration) && complete;
    else complete = false;
    if (complete) ESP_LOGI(TAG, "INSPECTION_COMPLETE: no interfaces claimed; no application transfers submitted");
    else ESP_LOGE(TAG, "INSPECTION_INCOMPLETE: see errors above; no application transfers submitted");
}


static void log_bytes(const char *direction, const uint8_t *bytes, size_t n)
{
    if (!CONFIG_SCOTT_VERBOSE_DIAGNOSTICS) return;
    ESP_LOGI(TAG,"%s t_us=%" PRIi64 " bytes=%u",direction,esp_timer_get_time(),(unsigned)n);
    ESP_LOG_BUFFER_HEX_LEVEL(TAG,bytes,n,ESP_LOG_INFO);
}
static void log_slot_packet(const char *label,const uint8_t *p,size_t n)
{
    if(n>14)return;
    char hex[29];for(size_t i=0;i<n;++i)snprintf(hex+i*2,3,"%02X",p[i]);hex[n*2]=0;
    ESP_LOGI(TAG,"%s hex=%s",label,hex);
}
// Driver callbacks only copy bounded data/signal state. The owner task alone opens,
// configures, transmits and closes. No USB calls or unbounded waits in callbacks.
static bool on_rx(const uint8_t *data, size_t n, void *arg)
{
    uint32_t generation=(uint32_t)(uintptr_t)arg;
    if (!generation || generation!=atomic_load(&active_generation)) {
        ESP_LOGE(TAG,"STALE_CALLBACK RX generation=%" PRIu32,generation);
        atomic_store(&host_failed,true); return true;
    }
    if (!n) return true;
    if (n>SCOTT_RX_LIMIT) { atomic_store(&callback_fault,true); return true; }
    rx_chunk_t chunk={.length=n,.ms=now_ms(),.generation=generation};
    memcpy(chunk.bytes,data,n);
    if (xQueueSend(rx_queue,&chunk,0)!=pdTRUE) atomic_store(&callback_fault,true);
    return true;
}
static void on_cdc_event(const cdc_acm_host_dev_event_data_t *event, void *arg)
{
    uint32_t generation=(uint32_t)(uintptr_t)arg;
    if (!generation || generation!=atomic_load(&active_generation)) {
        ESP_LOGE(TAG,"STALE_CALLBACK event generation=%" PRIu32,generation);
        atomic_store(&host_failed,true); return;
    }
    if (event->type==CDC_ACM_HOST_DEVICE_DISCONNECTED) atomic_store(&callback_gone,true);
    else if (event->type==CDC_ACM_HOST_ERROR) {
        ESP_LOGE(TAG,"CDC_TRANSFER_ERROR code=%d",event->data.error);
        atomic_store(&callback_fault,true);
    } else if (event->type==CDC_ACM_HOST_SERIAL_STATE) {
        ESP_LOGI(TAG,"CDC_SERIAL_STATE raw=%04x",(unsigned)event->data.serial_state.val);
    } else ESP_LOGI(TAG,"CDC_EVENT type=%u",(unsigned)event->type);
}
static void client_event(const usb_host_client_event_msg_t *event, void *arg)
{
    (void)arg;
    if (event->event==USB_HOST_CLIENT_EVENT_NEW_DEV) {
        ESP_LOGI(TAG,"ATTACH_ENUMERATED address=%u",event->new_dev.address);
        inspector.pending_address=event->new_dev.address;
        inspector.pending_enumerated_ms=now_ms();
    } else if (event->event==USB_HOST_CLIENT_EVENT_DEV_GONE && event->dev_gone.dev_hdl==inspector.device) {
        ESP_LOGI(TAG,"DETACH address=%u",inspector.active_address);
        inspector.gone=true;
    }
}
static bool close_cdc(void)
{
    if (!cdc) return true;
    bool ok=check(cdc_acm_host_close(cdc),"CDC close/release");
    ESP_LOGI(TAG,"CDC_CLEANUP_%s",ok?"COMPLETE":"FAILED");
    if (!ok) { stopped=true; cleanup_failed=true; return false; } // Unknown cleanup => no new session or close retry.
    cdc=NULL;
    atomic_store(&active_generation,0); // Driver close guarantees callbacks have stopped.
    return true;
}
static void drain_rx(const char *label, bool parse)
{
    rx_chunk_t chunk;
    for (unsigned handled=0; handled<4 && xQueueReceive(rx_queue,&chunk,0)==pdTRUE; ++handled) {
        if (CONFIG_SCOTT_VERBOSE_DIAGNOSTICS) ESP_LOGI(TAG,"RX_CAPTURE generation=%" PRIu32 " callback_ms=%" PRIu64,chunk.generation,chunk.ms);
        log_bytes(label,chunk.bytes,chunk.length);
        if (parse) {
            if ((startup.phase==STARTUP_READY && !scott_config_active(&configuration) && !manual.waiting && !live_eq.waiting && !scott_slot_waiting(scott_slot_owner()) && !names_waiting() && !group_gain.waiting) || link_state.state==SCOTT_IDENTITY_SILENT)
                ESP_LOGE(TAG,"UNEXPECTED_BULK_TRAFFIC phase=%s bytes=%u",scott_startup_name(startup.phase),(unsigned)chunk.length);
            if (chunk.generation!=link_state.generation) scott_fail(&link_state,"stale RX generation");
            else if(group_gain.waiting){
                if(!scott_gain_receive(&group_gain,chunk.bytes,chunk.length,chunk.generation,group_gain.slot,chunk.ms))scott_fail(&link_state,"scalar probe invalid response");
            }
            else if(names_waiting()){
                scott_names_t *n=scott_mini_names();if(!scott_config_receive(&n->reader,chunk.bytes,chunk.length,chunk.generation,chunk.ms))scott_fail(&link_state,"name scan invalid response");
            }
            else if (scott_slot_waiting(scott_slot_owner())) {
                ESP_LOGI(TAG,"SLOT_RX generation=%" PRIu32 " callback_ms=%" PRIu64 " bytes=%u",chunk.generation,chunk.ms,(unsigned)chunk.length);
                if(!scott_slot_receive(scott_slot_owner(),chunk.bytes,chunk.length,chunk.generation,chunk.ms))scott_fail(&link_state,"slot inspection invalid response");
            } else if (live_eq.waiting) {
                if(!scott_live_receive(&live_eq,chunk.bytes,chunk.length,chunk.generation,chunk.ms))scott_fail(&link_state,"live EQ snapshot invalid response");
            } else if (manual.waiting) {
                if(CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)ESP_LOGI(TAG,"MANUAL_RX callback_ms=%" PRIu64 " bytes=%u",chunk.ms,(unsigned)chunk.length);
                if(CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)ESP_LOG_BUFFER_HEX_LEVEL(TAG,chunk.bytes,chunk.length,ESP_LOG_INFO);
                if (!scott_manual_receive(&manual,chunk.bytes,chunk.length,chunk.ms)) scott_fail(&link_state,"manual EQ invalid response");
            } else if (scott_config_active(&configuration)) {
                if (!scott_config_receive(&configuration,chunk.bytes,chunk.length,chunk.generation,chunk.ms))
                    scott_fail(&link_state,configuration.reason);
            } else (void)scott_receive(&link_state,chunk.bytes,chunk.length,chunk.ms);
        }
    }
    if (uxQueueMessagesWaiting(rx_queue)) {
        ESP_LOGE(TAG,"RX_WORK_BUDGET_EXCEEDED: bounded drain; raw evidence may be incomplete");
        atomic_store(&callback_fault,true);
        scott_fail(&link_state,"RX processing budget exceeded");
    }
}
static bool before_tx(void)
{
    if (uxQueueMessagesWaiting(rx_queue) || atomic_load(&callback_gone) ||
        atomic_load(&callback_fault) || atomic_load(&host_failed)) {
        scott_fail(&link_state,"pre-TX data/error/detach"); return false;
    }
    return true;
}
static void open_transport(void)
{
    if (!scott_open_once(&link_state)) { scott_fail(&link_state,"duplicate CDC open denied"); return; }
    atomic_store(&active_generation,link_state.generation);
    const cdc_acm_host_open_config_t config={
        .vid=0x2e4f,.pid=0x201d,.interface_idx=0,.dev_addr=inspector.active_address,
        .connection_timeout_ms=500,.out_buffer_size=64,.in_buffer_size=64,
        .event_cb=on_cdc_event,.data_cb=on_rx,.user_arg=(void *)(uintptr_t)link_state.generation
    };
    if (!check(cdc_acm_host_open(&config,&cdc),"CDC open")) {
        atomic_store(&active_generation,0);
        scott_fail(&link_state,"CDC open failed"); return;
    }
    ESP_LOGI(TAG,"CDC_OPEN: control=0 data=1 notification=83 RX=81 TX=02 RX_transfer_bytes=64");
    const cdc_acm_line_coding_t coding={.dwDTERate=9600,.bCharFormat=0,.bParityType=0,.bDataBits=8};
    ESP_LOGI(TAG,"CDC_CONTROL SET_LINE_CODING 9600/8N1 then SET_CONTROL_LINE_STATE DTR=0 RTS=0 interface=0");
    if (!check(cdc_acm_host_line_coding_set(cdc,&coding),"CDC line coding") ||
        !check(cdc_acm_host_set_control_line_state(cdc,false,false),"CDC line state") ||
        atomic_load(&callback_gone) || atomic_load(&callback_fault) || atomic_load(&host_failed)) {
        scott_fail(&link_state,"CDC configuration/detach/error"); return;
    }
    ESP_LOGI(TAG,"TRANSPORT_READY t_ms=%" PRIu64 "; application responsiveness unproven",now_ms());
}
static void send_identity(void)
{
    if (!before_tx()) return;
    if (!scott_begin_identity(&link_state,now_ms())) { scott_fail(&link_state,"duplicate identity denied"); return; }
    ESP_LOGI(TAG,"IDENTITY_ATTEMPT n=%u max=3 elapsed_since_enumeration_ms=%" PRIu64
             " configured_settle_ms=%" PRIu32 " startup_deadline_ms=%" PRIu64,
             link_state.identity_attempts,now_ms()-startup.enumerated_ms,startup.settle_ms,startup.deadline_ms);
    log_bytes("TX_IDENTITY_ATTEMPT",scott_identity_request,sizeof(scott_identity_request));
    if (!check(cdc_acm_host_data_tx_blocking(cdc,scott_identity_request,sizeof(scott_identity_request),500),"identity bulk OUT"))
        scott_fail(&link_state,"identity TX failed/uncertain; no retry");
    else if (!scott_confirm_identity_tx(&link_state)) scott_fail(&link_state,"identity TX confirmation state invalid");
    else ESP_LOGI(TAG,"TX_COMPLETE bytes=7 confirmed=1; absolute response window=2000ms from pre-submit");
}
static void read_parameter(void)
{
    if (!before_tx()) return;
    if (!scott_begin_parameter_read(&link_state,now_ms())) { scott_fail(&link_state,"duplicate read denied"); return; }
    log_bytes("TX_READ_147D_ATTEMPT",scott_parameter_request,sizeof(scott_parameter_request));
    if (!check(cdc_acm_host_data_tx_blocking(cdc,scott_parameter_request,sizeof(scott_parameter_request),500),"parameter read bulk OUT"))
        scott_fail(&link_state,"parameter request TX failed/uncertain; no retry");
    else ESP_LOGI(TAG,"TX_COMPLETE bytes=29; absolute response window=2000ms from pre-submit");
}
static void finish_startup(void)
{
    // Retain CDC; snapshot completion, open transport, and ongoing liveness are distinct.
    drain_rx("RX_AT_READY",true);
    bool healthy=cdc && !atomic_load(&callback_fault) && !atomic_load(&callback_gone) &&
        !atomic_load(&host_failed) && !inspector.gone && !detaching &&
        atomic_load(&active_generation)==link_state.generation;
    if (scott_startup_finish(&startup,&link_state,healthy,now_ms())) {
        last_idle_log_ms=now_ms(); idle_baseline_ms=now_ms(); idle_60_reported=false;
        ESP_LOGI(TAG,"SCOTT_READY generation=%" PRIu32 " t_ms=%" PRIu64 " attachment_elapsed_ms=%" PRIu64
                 " CDC=open snapshot=validated_147D indefinite_liveness=unproven adaptation=Bypass",
                 link_state.generation,now_ms(),now_ms()-attachment_ms);
    } else {
        ESP_LOGE(TAG,"SCOTT_STARTUP_FAILED phase=SESSION_VALIDATING reason=%s",
                 startup.failure?startup.failure:"unknown");
        (void)close_cdc(); drain_rx("RX_AT_FAILURE",false);
    }
}
static void run_startup(void)
{
    scott_startup_phase_t before=startup.phase;
    scott_startup_action_t action=scott_startup_next(&startup,&link_state,now_ms());
    if (before!=startup.phase) {
        ESP_LOGI(TAG,"STARTUP_STATE from=%s to=%s generation=%" PRIu32 " t_ms=%" PRIu64,
                 scott_startup_name(before),scott_startup_name(startup.phase),link_state.generation,now_ms());
        if (startup.phase==STARTUP_IDENTITY_BACKOFF)
            ESP_LOGW(TAG,"IDENTITY_SILENT_BACKOFF completed_attempts=%u retry_eligible_ms=%" PRIu64
                     " condition=confirmed_TX_zero_RX",startup.identity_dispatches,startup.eligible_ms);
    }
    switch (action) {
    case STARTUP_OPEN_CDC:
        ++startup_attempts;
        ESP_LOGI(TAG,"STARTUP_ATTEMPT count=%" PRIu32 " generation=%" PRIu32 " t_ms=%" PRIu64,
                 startup_attempts,link_state.generation,now_ms());
        open_transport(); break;
    case STARTUP_SEND_IDENTITY: send_identity(); break;
    case STARTUP_READ_147D: read_parameter(); break;
    case STARTUP_FINISH: finish_startup(); break;
    case STARTUP_ABORT:
        ESP_LOGE(TAG,"SCOTT_STARTUP_FAILED stage=%s generation=%" PRIu32 " reason=%s; no further queries",
                 scott_startup_name(before),link_state.generation,startup.failure?startup.failure:"unknown");
        (void)close_cdc(); drain_rx("RX_AT_FAILURE",false); break;
    case STARTUP_REPORT_ENUMERATION_TIMEOUT:
        ESP_LOGE(TAG,"SCOTT_STARTUP_FAILED stage=WAIT_DSP reason=ENUMERATION_NOT_OBSERVED t_ms=%" PRIu64
                 " listener=armed; no USB reset/wake",now_ms()); break;
    case STARTUP_NO_ACTION: break;
    }
}
static const char *config_stage(scott_config_phase_t p)
{
    switch (p) {
    case CONFIG_OFF: return "OFF";
    case CONFIG_ID_BEFORE: return "SLOT_IDENTITY_BEFORE";
    case CONFIG_BLOCK: return "BLOCK05";
    case CONFIG_ID_AFTER: return "SLOT_IDENTITY_AFTER";
    case CONFIG_DECODE: return "DECODE";
    case CONFIG_DISPLAY: return "DISPLAY";
    case CONFIG_DONE: return "DONE";
    case CONFIG_UNSUPPORTED: return "UNSUPPORTED";
    case CONFIG_FAILED: return "FAILED";
    default: return "UNKNOWN";
    }
}
static bool log_digest(const char *name,const uint8_t *bytes,size_t length,uint8_t *copy)
{
    uint8_t digest[32]; char hex[65];
    if (mbedtls_sha256(bytes,length,digest,0)!=0) return false;
    for (unsigned i=0;i<32;++i) snprintf(hex+2*i,3,"%02x",digest[i]);
    if (copy) memcpy(copy,digest,32);
    ESP_LOGI(TAG,"%s bytes=%u sha256=%s",name,(unsigned)length,hex); return true;
}
static void report_config_result(void)
{
    if (config_reported || !configuration.used || scott_config_active(&configuration)) return;
    config_reported=true; idle_baseline_ms=now_ms(); last_idle_log_ms=now_ms(); idle_60_reported=false;
    char index_text[8]="UNKNOWN", slot_text[8]="UNKNOWN", raw_slot_text[8]="UNKNOWN";
    if (configuration.candidate_seen) snprintf(raw_slot_text,sizeof(raw_slot_text),"%u",configuration.candidate_slot);
    if (configuration.candidate_seen && configuration.candidate_slot>=1 && configuration.candidate_slot<=10) {
        snprintf(index_text,sizeof(index_text),"%u",configuration.index);
        snprintf(slot_text,sizeof(slot_text),"%u",configuration.candidate_slot);
    }
    ESP_LOGI(TAG,"CONFIG_RESULT status=%s candidate_slot=%s validated_identity_byte9=%s index=%s reported_container_bytes=%u accepted_container_bytes=%u"
             " block_bytes=%u xml_bytes=%u requests=%u elapsed_ms=%llu reason=%s confirmed_active_slot=UNKNOWN active_processing=UNKNOWN unsaved_RAM=UNKNOWN baseline_eligible=0",
             config_stage(configuration.phase),slot_text,raw_slot_text,index_text,configuration.reported_bytes,
             configuration.container_bytes,(unsigned)configuration.block_bytes,(unsigned)configuration.xml_bytes,
             configuration.requests,(unsigned long long)(now_ms()-(configuration.sequence_deadline_ms-SCOTT_CONFIG_SEQUENCE_MS)),configuration.reason?configuration.reason:"complete stored document only");
    uint64_t start=configuration.sequence_deadline_ms-SCOTT_CONFIG_SEQUENCE_MS;
    ESP_LOGI(TAG,"CONFIG_TIMING read_sequence_complete=%u read_sequence_ms=%llu total_ms=%llu chunks=%u chunk_latency_min_ms=%llu chunk_latency_max_ms=%llu",
        configuration.retrieval_finished_ms!=0,
        (unsigned long long)(configuration.retrieval_finished_ms?configuration.retrieval_finished_ms-start:0),
        (unsigned long long)(now_ms()-start),configuration.chunks,
        (unsigned long long)configuration.chunk_min_ms,(unsigned long long)configuration.chunk_max_ms);
}
static void display_xml_chunk(void)
{
    size_t off=configuration.display_offset, n=configuration.xml_bytes-off;
    if (n>160) n=160;
    // Keep UTF8 characters whole; emit one bounded, escaped log record per owner pass.
    while (off+n<configuration.xml_bytes && ((uint8_t)configuration.xml[off+n]&0xc0)==0x80) --n;
    char escaped[641]; size_t out=0;
    for (size_t i=0;i<n;++i) {
        uint8_t v=(uint8_t)configuration.xml[off+i];
        if (v=='\n' || v=='\r' || v=='\t' || v=='\\' || v=='"') {
            escaped[out++]='\\';
            escaped[out++]=v=='\n'?'n':v=='\r'?'r':v=='\t'?'t':(char)v;
        } else if (v<32 || v==127) {
            snprintf(escaped+out,5,"\\x%02X",v); out+=4;
        } else escaped[out++]=(char)v;
    }
    escaped[out]=0;
    ESP_LOGI(TAG,"CONFIG_XML offset=%u bytes=%u text=\"%s\"",(unsigned)off,(unsigned)n,escaped);
    configuration.display_offset+=n;
    if (configuration.display_offset==configuration.xml_bytes) {
        configuration.phase=CONFIG_DONE;
        ESP_LOGI(TAG,"CONFIG_XML_END bytes=%u encoding=UTF8 syntax_schema_validation=not_performed",(unsigned)configuration.xml_bytes);
    }
}
static bool summary_line(void *context,const char *line)
{
    (void)context;
    if (atomic_load(&callback_gone) || atomic_load(&callback_fault) || atomic_load(&host_failed) ||
        atomic_load(&active_generation)!=configuration.generation || now_ms()>=configuration.sequence_deadline_ms) return false;
    if (PROFILE_DETAILS) ESP_LOGI(TAG,"%s",line);
    return true;
}
static void run_config(void)
{
    if (startup.phase!=STARTUP_READY) {
        if (scott_config_active(&configuration)) scott_config_fail(&configuration,"startup/session invalidated");
        report_config_result(); return;
    }
    if (!configuration.used) {
        if (!scott_config_start(&configuration,link_state.generation,now_ms())) return;
        ESP_LOGI(TAG,"CONFIG_BEGIN generation=%" PRIu32 " policy=bounded_preview_completion_driven budget_ms=120000 response_timeout_ms=2000 identity_windows=unchanged no_retries=1",
                 link_state.generation); return;
    }
    scott_config_phase_t before=configuration.phase;
    unsigned accepted_before=configuration.block_responses;
    bool preview=configuration.phase==CONFIG_BLOCK && configuration.step==0;
    bool healthy=!atomic_load(&callback_gone) && !atomic_load(&callback_fault) && !atomic_load(&host_failed) &&
        !inspector.gone && !detaching && atomic_load(&active_generation)==configuration.generation;
    scott_config_poll(&configuration,link_state.generation,now_ms(),uxQueueMessagesWaiting(rx_queue)==0,healthy);
    if (PROFILE_DETAILS && configuration.block_responses!=accepted_before)
        ESP_LOGI(TAG,"BLOCK05_RESPONSE request=%u kind=%s offset=%u payload_bytes=%u response_latency_ms=%llu accepted_early=%u",
            configuration.requests,preview?"preview":"chunk",configuration.last_offset,configuration.last_count,
            (unsigned long long)configuration.last_latency_ms,(unsigned)configuration.last_accepted_early);
    if (before==CONFIG_ID_BEFORE && configuration.candidate_seen && configuration.phase!=CONFIG_ID_BEFORE) {
        if (configuration.candidate_slot>=1 && configuration.candidate_slot<=10)
            ESP_LOGI(TAG,"CANDIDATE_SLOT raw_identity_byte9=%u memory_index=%u mapping=observed_candidate confirmed_active_slot=UNKNOWN active_processing=UNKNOWN",
                     configuration.identity_slot,configuration.index);
        else ESP_LOGW(TAG,"CANDIDATE_SLOT raw_identity_byte9=%u memory_index=UNKNOWN",configuration.candidate_slot);
    }
    if (PROFILE_DETAILS && before==CONFIG_BLOCK && configuration.phase==CONFIG_ID_AFTER)
        ESP_LOGI(TAG,"CONFIG_BLOCK_ASSEMBLED bytes=%u; checking candidate slot remains unchanged",(unsigned)configuration.block_bytes);
    if (configuration.phase==CONFIG_DECODE) {
        if (scott_config_decode(&configuration)) {
            char label[17];
            for (unsigned i=0;i<16;++i) { uint8_t v=configuration.block[2+i]; label[i]=v>=32 && v<=126?(char)v:'.'; }
            label[16]=0;
            ESP_LOGI(TAG,"CONFIG_STORED_HEADER label_ascii_lossy=\"%s\" selected_candidate_unchanged=1",label);
            log_bytes("CONFIG_WRAPPER_RAW",configuration.block,18);
            if (!log_digest("CONFIG_CONTAINER",configuration.block+18,configuration.container_bytes,NULL) ||
                !log_digest("CONFIG_DECODED_XML",(const uint8_t *)configuration.xml,configuration.xml_bytes,session_xml_sha256))
                scott_config_fail(&configuration,"SHA256 computation failed");
            else if (CONFIG_SCOTT_VERBOSE_DIAGNOSTICS) ESP_LOGI(TAG,"CONFIG_XML_BEGIN bytes=%u encoding=UTF8 source=stored_Block05 typed_fields_and_physical_mappings=UNKNOWN",
                          (unsigned)configuration.xml_bytes);
        }
    }
    if (configuration.phase==CONFIG_DISPLAY) {
        if (CONFIG_SCOTT_VERBOSE_DIAGNOSTICS) display_xml_chunk();
        else {
            if (PROFILE_DETAILS) ESP_LOGI(TAG,"PROFILE_SUMMARY source=stored_Block05 slot_evidence=identity_byte9_candidate; active_slot_confirmation=external_only unsaved_RAM=UNKNOWN physical_ports=UNKNOWN");
            bool ok=scott_summary(configuration.xml,configuration.xml_bytes,summary_line,NULL);
            if (atomic_load(&callback_gone) || atomic_load(&callback_fault) || atomic_load(&host_failed) ||
                atomic_load(&active_generation)!=configuration.generation || now_ms()>=configuration.sequence_deadline_ms)
                scott_config_fail(&configuration,"summary interrupted by session failure/deadline");
            else {
                ESP_LOGI(TAG,"SUMMARY_RESULT status=%s details=opt_in raw_XML_and_hex=opt_in",ok?"DONE":"UNSUPPORTED_XML_OR_LIMIT");
                configuration.phase=CONFIG_DONE;
            }
        }
    }
    else {
        size_t length; const uint8_t *q=scott_config_request(&configuration,&length);
        if (q) {
            if (!before_tx() || !scott_config_begin_request(&configuration,link_state.generation,now_ms()))
                scott_config_fail(&configuration,"configuration pre-TX/state/budget failed");
            else {
                if (PROFILE_DETAILS) ESP_LOGI(TAG,"CONFIG_REQUEST stage=%s n=%u index=%u step=%u response_window_ms=2000",
                         config_stage(configuration.phase),configuration.requests,configuration.index,configuration.step);
                log_bytes("TX_CONFIG_ATTEMPT",q,length);
                if (!check(cdc_acm_host_data_tx_blocking(cdc,q,length,500),"configuration bulk OUT"))
                    scott_config_fail(&configuration,"configuration TX failed/uncertain; no retry");
                else if (!scott_config_confirm_tx(&configuration)) scott_config_fail(&configuration,"configuration TX confirmation state invalid");
                else if (PROFILE_DETAILS) ESP_LOGI(TAG,"CONFIG_TX_COMPLETE bytes=%u",(unsigned)length);
            }
        }
    }
    if (configuration.phase==CONFIG_FAILED) {
        scott_fail(&link_state,configuration.reason); run_startup();
    }
    report_config_result();
}
static void invalidate_response(const char *reason)
{
    scott_gain_session(&group_gain,0,0);
    scott_research_invalidate(); // RAM-only preview invalidation; no USB action.
    scott_slot_service_invalidate();
    memset(&live_eq,0,sizeof(live_eq));
    if (!response_model.loaded) return;
    ESP_LOGW(TAG,"RESPONSE_MODEL_INVALIDATED reason=%s generation=%" PRIu32,reason,response_model.generation);
    scott_response_invalidate(&response_model);
}
static bool response_session_healthy(void)
{
    // A completed snapshot expects no unsolicited RX; do not publish ahead of the owner drain.
    return startup.phase==STARTUP_READY && configuration.phase==CONFIG_DONE && cdc && (manual.waiting || live_eq.waiting || scott_slot_waiting(scott_slot_owner()) || names_waiting() || group_gain.waiting || uxQueueMessagesWaiting(rx_queue)==0) &&
        link_state.state!=SCOTT_FAULT && atomic_load(&active_generation)==link_state.generation &&
        !atomic_load(&callback_gone) && !atomic_load(&callback_fault) && !atomic_load(&host_failed) && !inspector.gone && !detaching;
}
static void run_response_model(void)
{
    if(slot_refresh_stage&&configuration.phase!=CONFIG_DONE)return;
    if (!response_session_healthy()) { invalidate_response("session/snapshot invalid"); return; }
    if (!response_attempted) {
        response_attempted=true;
        if (!scott_response_load(&response_model,configuration.xml,configuration.xml_bytes,link_state.generation,session_xml_sha256)) {
            ESP_LOGW(TAG,"RESPONSE_MODEL_UNAVAILABLE reason=unsupported_XML_or_capacity adaptation=Bypass baseline_eligible=0"); return;
        }
        if (!scott_response_guard(&response_model,link_state.generation,session_xml_sha256,response_session_healthy())) {
            ESP_LOGW(TAG,"RESPONSE_MODEL_INVALIDATED reason=session_changed_during_parse"); return;
        }
        char hash[65]; for (unsigned i=0;i<32;++i) snprintf(hash+2*i,3,"%02x",response_model.source_xml_sha256[i]);
        ESP_LOGI(TAG,"RESPONSE_MODEL profile=%s candidate_slot=%u index=%u generation=%" PRIu32 " source_xml_sha256=%s outputs=%u RAM_bytes=%u layers=saved_definitions/EQ_only/full_chain baseline_eligible=0 adaptation=Bypass",
            response_model.profile,configuration.candidate_slot,configuration.index,response_model.generation,hash,response_model.output_count,(unsigned)sizeof(response_model));
        ESP_LOGW(TAG,"RESPONSE_ASSUMPTIONS analog_prototype_v1 digital_Fs=UNVERIFIED physical_ports=UNVERIFIED Fil_Vol_only=1 crossover_poles=canonical stored_crossover_Q=retained_not_used precision=binary64_math/binary32_grid points=256 Hz=20..20000; routing/input/global/delay_phase/speaker/cabin excluded");
        return; // Yield to USB event/drain owner before calculating any output.
    }
    if (!response_model.loaded) return;
    if (!scott_response_guard(&response_model,link_state.generation,session_xml_sha256,response_session_healthy())) {
        ESP_LOGW(TAG,"RESPONSE_MODEL_INVALIDATED reason=generation_hash_or_session_mismatch"); return;
    }
    if (response_model.ready) return;
    unsigned ordinal=response_model.next_output;
    if (!scott_response_step(&response_model)) { invalidate_response("calculation state invalid"); return; }
    if (!scott_response_guard(&response_model,link_state.generation,session_xml_sha256,response_session_healthy())) {
        ESP_LOGW(TAG,"RESPONSE_MODEL_INVALIDATED reason=session_changed_during_calculation"); return;
    }
    const scott_response_output_t *o=&response_model.outputs[ordinal];
    if (PROFILE_DETAILS) ESP_LOGI(TAG,"RESPONSE_OUTPUT xml_ON=%u assigned_CN=%d state=%s filters=%u known=%u unknown_types=%u inactive=%u supported_active=%u unknown_active=%u invalid=%u flags=%u enabled=%d EqBy=%d gain_known=%u EQ_model=%s EQ_flags=%u physical_port=UNKNOWN",
        o->xml_index,o->assigned_cn,o->computable?"COMPUTABLE_ANALOG":"UNCOMPUTABLE",o->filter_count,o->known_definitions,o->unknown_definitions,
        o->inactive,o->active_supported,o->unknown_active,o->invalid,o->flags,o->enabled,o->eq_bypass,(unsigned)o->gain_present,o->eq_computable?"THEORETICAL":"UNRESOLVED",o->eq_flags);
    if (o->computable) {
        const double hz[]={20,100,1000,10000,20000}; double db[5]; bool ok=true;
        for (unsigned i=0;i<5;++i) if (!scott_response_output_db(o,hz[i],&db[i])) ok=false;
        if (!ok) { invalidate_response("representative frequency calculation failed"); return; }
        if (PROFILE_DETAILS) ESP_LOGI(TAG,"RESPONSE_DB xml_ON=%u Hz20=%.2f Hz100=%.2f Hz1000=%.2f Hz10000=%.2f Hz20000=%.2f source=stored_analog_prediction",
            o->xml_index,db[0],db[1],db[2],db[3],db[4]);
    }
    if (o->eq_computable) {
        const double hz[]={20,100,1000,10000,20000}; double db[5]; bool ok=true;
        for (unsigned i=0;i<5;++i) if (!scott_response_eq_db(o,hz[i],&db[i])) ok=false;
        if (!ok) { invalidate_response("EQ-only representative calculation failed"); return; }
        if (PROFILE_DETAILS) ESP_LOGI(TAG,"RESPONSE_EQ_DB xml_ON=%u Hz20=%.2f Hz100=%.2f Hz1000=%.2f Hz10000=%.2f Hz20000=%.2f excludes=crossovers_and_gain source=stored_analog_prediction",
            o->xml_index,db[0],db[1],db[2],db[3],db[4]);
    }
    if (!PROFILE_DETAILS && scott_report_meaningful(o)) {
        char row[1024];
        if (scott_report_output(o,row,sizeof(row))) ESP_LOGI(TAG,"%s",row);
        else ESP_LOGW(TAG,"SAVED_OUTPUT_SUMMARY_UNAVAILABLE ON=%u reason=bounded_row_limit; use_detailed_profile",o->xml_index);
    }
    if (response_model.ready) {
        unsigned computable=0,eq_computable=0,unassigned=0,unknown_assignment=0,unknown_names=0,unknown_active=0;
        for (unsigned i=0;i<response_model.output_count;++i) {
            const scott_response_output_t *item=&response_model.outputs[i];
            if (item->computable) ++computable;
            if (item->eq_computable) ++eq_computable;
            if (item->assigned_cn==0) ++unassigned;
            if (item->assigned_cn<0) ++unknown_assignment;
            if (item->assigned_cn>0 && !strcmp(scott_saved_channel_name(true,item->assigned_cn),"UNKNOWN")) ++unknown_names;
            unknown_active+=item->unknown_active;
        }
        ESP_LOGI(TAG,"RESPONSE_MODEL_READY generation=%" PRIu32 " computable=%u/%u uncomputable=%u unassigned=%u unknown_assignment=%u unknown_names=%u hidden_default=%u EQ_computable=%u validity=stored_prediction_only baseline_eligible=0 adaptation=Bypass",
            response_model.generation,computable,response_model.output_count,response_model.output_count-computable,
            unassigned,unknown_assignment,unknown_names,unassigned+unknown_assignment,eq_computable);
        if (unknown_active) ESP_LOGW(TAG,"RESPONSE_UNKNOWN_ACTIVE total=%u; affected complete curves uncomputable; detailed_profile=opt_in",unknown_active);
    }
}
static void run_slot_inspection(void)
{
    scott_slot_t *s=scott_slot_owner();if(!s)return;
    if(s->generation!=link_state.generation){scott_slot_session(s,link_state.generation);slot_invalidated=false;slot_refresh_stage=0;}
    bool transport=startup.phase==STARTUP_READY&&(configuration.phase==CONFIG_DONE||slot_refresh_stage)&&cdc&&link_state.state!=SCOTT_FAULT&&!atomic_load(&callback_gone)&&!atomic_load(&callback_fault)&&!atomic_load(&host_failed);
    unsigned op;uint32_t token;uint8_t expected;
    bool send_selection=false;
    if(scott_slot_take(&op,&token,&expected,link_state.generation)){
        bool idle=group_gain.state!=GAIN_BUSY&&!manual.active&&!manual.waiting&&!live_eq.waiting&&!scott_config_active(&configuration);
        for(unsigned i=0;i<30;++i)if(manual.slots[i].pending)idle=false;
        if(transport&&idle&&(slot_invalidated||live_eq.state==LIVE_DONE)){
            if(!s->seeded&&live_eq.state==LIVE_DONE){memcpy(&s->eq,&live_eq,sizeof(live_eq));s->seeded=true;s->snapshot_slot=0;(void)log_digest("SLOT_STARTUP_REFERENCE",(const uint8_t *)s->eq.words,sizeof(s->eq.words),s->eq.sha256);}
            if(scott_slot_begin(s,op,token,expected,true,now_ms())){
                scott_ble_invalidate_curves();scott_research_invalidate();
                ESP_LOGI(TAG,"SLOT_PRETEST model=201D-UP6DSPMK2 stored_profile=%s saved_candidate=%u active_slot=UNKNOWN",response_model.profile,configuration.candidate_slot);
                ESP_LOGI(TAG,"SLOT_OPERATOR_REQUEST token=%" PRIu32 " op=%u expected=%u generation=%" PRIu32 " candidate=%u qualification=UNVERIFIED_ACTIVE_SLOT",token,op,expected,s->generation,configuration.candidate_slot);
                if(op==1||op==4){log_slot_packet("SLOT_TX_CANDIDATE",scott_slot_query,7);if(!before_tx()||!check(cdc_acm_host_data_tx_blocking(cdc,scott_slot_query,7,500),"slot candidate bulk OUT"))scott_slot_fail(s,SLOT_UNCERTAIN);}
                if(op==3)send_selection=true;
            }else{s->token=token;s->operation=(uint8_t)op;s->expected=expected;s->error=SLOT_BUSY;ESP_LOGW(TAG,"SLOT_REQUEST_REJECTED: fresh query, allowed target and one-attempt budget required; no TX");}
        }else{s->token=token;s->operation=(uint8_t)op;s->expected=expected;s->error=SLOT_BUSY;ESP_LOGW(TAG,"SLOT_REQUEST_REJECTED: DSP not idle/ready; no TX");}
    }
    if(slot_refresh_stage&&(!transport||now_ms()>=slot_refresh_deadline||configuration.phase==CONFIG_FAILED||configuration.phase==CONFIG_UNSUPPORTED)){scott_slot_fail(s,SLOT_UNCERTAIN);slot_refresh_stage=0;}
    if(slot_refresh_stage==1&&configuration.phase==CONFIG_DONE&&response_model.ready){
        s->snapshot_slot=slot_refresh_target;s->eq_token=s->token;s->bracketed=false;s->changed=0;memset(s->changed_output,0,6);
        scott_live_start(&s->eq,link_state.generation,now_ms());s->phase=SLOT_EQ_READING;slot_refresh_stage=2;
    }
    unsigned before=s->phase;
    scott_slot_poll(s,link_state.generation,transport,uxQueueMessagesWaiting(rx_queue)==0,now_ms());
    if(s->phase==SLOT_SELECT_QUERY_PENDING){
        log_slot_packet("SLOT_SELECT_ACK",s->selection_rx,13);
        s->used=0;memset(s->rx,0,8);s->phase=SLOT_QUERY_WAIT;s->deadline=now_ms()+2000;
        log_slot_packet("SLOT_POST_SELECT_QUERY_TX",scott_slot_query,7);
        if(!before_tx()||!check(cdc_acm_host_data_tx_blocking(cdc,scott_slot_query,7,500),"post-selection query bulk OUT"))scott_slot_fail(s,SLOT_UNCERTAIN);
    }
    if(before==SLOT_QUERY_WAIT&&s->phase==SLOT_QUERY_DONE){
        log_slot_packet("SLOT_QUERY_RX",s->rx,8);
        scott_diag_event(4,s->error?1:0,J_SLOT,s->generation,s->token,s->reported,s->phase,s->error);
        if(s->reported!=configuration.candidate_slot)s->hold=true;
        ESP_LOGI(TAG,"SLOT_QUERY_DONE reported=%u previous=%u expected=%u matched=%u bracketed=%u status=PROVISIONAL",s->reported,s->previous_reported,s->expected,s->expected&&s->reported==s->expected,s->bracketed);
        if(slot_refresh_stage==3){
            if(s->reported!=slot_refresh_target||configuration.index!=slot_refresh_target-1||configuration.generation!=link_state.generation||!response_model.ready||response_model.generation!=link_state.generation||memcmp(response_model.source_xml_sha256,session_xml_sha256,32)||s->eq.state!=LIVE_DONE||s->eq.generation!=link_state.generation){scott_slot_fail(s,SLOT_UNCERTAIN);}
            else{
                memcpy(&live_eq,&s->eq,sizeof(live_eq));bool enabled=manual.enabled;scott_manual_init(&manual,enabled);scott_overlay_reset(&overlay,link_state.generation);manual.generation=link_state.generation;
                manual.verified_revision=++slot_refresh_revision;for(unsigned i=0;i<6;++i)manual.output_revision[i]=slot_refresh_revision;
                s->hold=false;s->bracketed=true;slot_invalidated=false;idle_baseline_ms=now_ms();idle_60_reported=false;
                scott_names_t *names=scott_mini_names();if(names&&names->generation==link_state.generation&&strlen(response_model.profile)<128){unsigned i=s->reported-1;strcpy(names->names[i],response_model.profile);memcpy(names->hash[i],session_xml_sha256,32);names->known[i]=strcmp(response_model.profile,"UNKNOWN")?1:2;}

                ESP_LOGI(TAG,"SLOT_REFRESH_DONE reported=%u index=%u live_stages=180 revision=%" PRIu32 " baseline_eligible=0 stored_vs_live=distinct",s->reported,configuration.index,slot_refresh_revision);
            }
            slot_refresh_stage=0;
        }else if(s->operation==3||s->operation==4){
            // New indexed read is pinned to GET28/40, never to the possibly stale identity byte9.
            slot_refresh_target=s->reported;s->expected=s->reported;
            if(manual.verified_revision>slot_refresh_revision)slot_refresh_revision=manual.verified_revision;
            s->hold=true;slot_refresh_stage=1;slot_refresh_deadline=now_ms()+200000;s->phase=SLOT_REFRESH;
            scott_config_reset(&configuration);config_reported=false;response_attempted=false;
            scott_response_invalidate(&response_model);scott_ble_invalidate_curves();scott_research_invalidate();memset(&live_eq,0,sizeof(live_eq));memset(session_xml_sha256,0,32);
            if(!scott_config_start_indexed(&configuration,link_state.generation,now_ms(),slot_refresh_target)){scott_slot_fail(s,SLOT_UNCERTAIN);slot_refresh_stage=0;}
            ESP_LOGI(TAG,"SLOT_REFRESH_BEGIN reported=%u index=%u ceiling_ms=200000 no_retries=1",slot_refresh_target,slot_refresh_target-1);
        }
    }
    if(before==SLOT_EQ_READING&&s->phase==SLOT_EQ_DONE){
        if(!log_digest("SLOT_EQ_RAW",(const uint8_t *)s->eq.words,sizeof(s->eq.words),s->eq.sha256))scott_slot_fail(s,SLOT_UNCERTAIN);
        if(live_eq.state==LIVE_DONE&&memcmp(s->eq.words,live_eq.words,sizeof(live_eq.words)))s->hold=true;
        ESP_LOGI(TAG,"SLOT_EQ_DONE stages=180 changed=%u snapshot_slot=%u prior_slot=%u generation=%" PRIu32 " bracketing=RECHECK_REQUIRED",s->changed,s->snapshot_slot,s->previous_slot,s->generation);
        if(slot_refresh_stage==2&&s->phase!=SLOT_FAILED){
            slot_refresh_stage=3;s->used=0;memset(s->rx,0,8);s->phase=SLOT_QUERY_WAIT;s->deadline=now_ms()+2000;
            log_slot_packet("SLOT_REFRESH_FINAL_QUERY_TX",scott_slot_query,7);
            if(!before_tx()||!check(cdc_acm_host_data_tx_blocking(cdc,scott_slot_query,7,500),"refresh final query bulk OUT"))scott_slot_fail(s,SLOT_UNCERTAIN);
        }
    }
    if(s->phase==SLOT_EQ_READING){uint8_t request[29];size_t n=scott_live_next(&s->eq,now_ms(),request);if(n){if(CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)log_bytes("SLOT_EQ_TX",request,n);if(!before_tx()||!check(cdc_acm_host_data_tx_blocking(cdc,request,n,500),"slot EQ read bulk OUT"))scott_slot_fail(s,SLOT_UNCERTAIN);}}
    if(s->hold&&!slot_invalidated){
        slot_invalidated=true;bool enabled=manual.enabled;scott_manual_init(&manual,enabled);scott_overlay_reset(&overlay,link_state.generation);manual.generation=link_state.generation;manual.inspection_busy=true;
        scott_response_invalidate(&response_model);scott_research_invalidate();scott_ble_invalidate_curves();
        ESP_LOGW(TAG,"SLOT_BASELINES_INVALIDATED: mappings/originals/curves withheld; refresh required; old originals discarded; no restore/write");
    }
    // Invalidate restoration authority before the single captured selection is transmitted.
    if(send_selection&&s->phase==SLOT_SELECT_WAIT){log_slot_packet("SLOT_SELECT_TX_ONCE",s->selection_tx,14);if(!before_tx()||!check(cdc_acm_host_data_tx_blocking(cdc,s->selection_tx,14,500),"slot selection bulk OUT"))scott_slot_fail(s,SLOT_UNCERTAIN);}
    if(s->phase==SLOT_FAILED&&link_state.state!=SCOTT_FAULT)scott_fail(&link_state,"slot inspection failed; no retry/recovery");
    scott_slot_publish(configuration.identity_slot,response_model.profile,session_xml_sha256,configuration.received==179?configuration.response:NULL);
}
static void run_mini(void)
{
    scott_names_t *n=scott_mini_names();scott_slot_t *s=scott_slot_owner();if(!n||!s)return;
    if(n->generation!=link_state.generation)scott_names_reset(n,link_state.generation);
    if(overlay.generation!=manual.generation)scott_overlay_reset(&overlay,manual.generation);
    unsigned action;uint32_t token;
    if(scott_mini_take(&action,&token,link_state.generation)){
        bool idle=group_gain.state!=GAIN_BUSY&&!scott_slot_busy(s)&&!manual.active&&!manual.waiting&&!manual.resetting;
        for(unsigned i=0;i<30;++i)if(manual.slots[i].pending)idle=false;
        bool ok=false;
        if(idle&&response_session_healthy()&&response_model.ready&&s->query_valid&&!s->hold){
            if(action==1&&now_ms()-s->queried_ms<30000){
                ok=scott_names_begin_headers(n,token,s->reported,now_ms());
                if(ok){s->phase=SLOT_REFRESH;s->operation=5;s->expected=s->reported;ESP_LOGI(TAG,"MINI_NAMES_BEGIN slots=10 read_only=1");}
            }else if(action>=4&&action<=6){
                scott_gain_session(&group_gain,link_state.generation,s->reported);group_gain.verified_binding[0]=CONFIG_SCOTT_GAIN_FRONT_VERIFIED;group_gain.verified_binding[1]=CONFIG_SCOTT_GAIN_REAR_VERIFIED;group_gain.verified_binding[2]=CONFIG_SCOTT_GAIN_SUB_BENCH;unsigned group=scott_mini_gain_group();
                ok=scott_gain_begin(&group_gain,group,action-3,action==5?scott_mini_gain_value():0,link_state.generation,s->reported,now_ms());if(ok){group_gain.token=token;ESP_LOGI(TAG,"GAIN_PROBE_BEGIN group=%u token=%" PRIu32 " operation=%u read_only=%u",group,token,action-3,action==4);}
            }else if((action==2||action==3)&&s->reported>=1&&s->reported<=10&&n->known[s->reported-1]==1&&!memcmp(n->hash[s->reported-1],session_xml_sha256,32)){manual_command_t c={(uint8_t)(action+2),0,0,0,token,link_state.generation};ok=scott_overlay_command(&overlay,&manual,c,now_ms());}
        }
        scott_mini_result(token,ok?0:1);
    }
    if(n->phase==NAMES_READING){
        bool healthy=response_session_healthy()&&n->generation==link_state.generation&&now_ms()<n->deadline;
        scott_config_poll(&n->reader,link_state.generation,now_ms(),uxQueueMessagesWaiting(rx_queue)==0,healthy);
        if(n->header_only&&n->reader.block_bytes>=24&&!n->reader.waiting&&n->reader.phase==CONFIG_BLOCK&&!scott_names_record_header(n,now_ms()))n->phase=NAMES_FAILED;
        if(n->reader.phase==CONFIG_DECODE&&!scott_config_decode(&n->reader))n->phase=NAMES_FAILED;
        if(n->reader.phase==CONFIG_DISPLAY){uint8_t hash[32];
            if(mbedtls_sha256((const unsigned char *)n->reader.xml,n->reader.xml_bytes,hash,0)||!scott_names_record(n,hash,now_ms()))n->phase=NAMES_FAILED;
        }
        if(n->reader.phase==CONFIG_FAILED||n->reader.phase==CONFIG_UNSUPPORTED||!healthy)n->phase=NAMES_FAILED;
        if(n->phase==NAMES_READING){size_t size;const uint8_t *q=scott_config_request(&n->reader,&size);if(q){
            if(!before_tx()||!scott_config_begin_request(&n->reader,link_state.generation,now_ms())||!check(cdc_acm_host_data_tx_blocking(cdc,q,size,500),"name scan bulk OUT")||!scott_config_confirm_tx(&n->reader))n->phase=NAMES_FAILED;
        }}else if(n->phase==NAMES_BRACKETING){
            s->used=0;memset(s->rx,0,8);s->phase=SLOT_QUERY_WAIT;s->deadline=now_ms()+2000;s->token=n->token;
            log_slot_packet("MINI_NAMES_FINAL_QUERY",scott_slot_query,7);
            if(!before_tx()||!check(cdc_acm_host_data_tx_blocking(cdc,scott_slot_query,7,500),"name scan final query"))n->phase=NAMES_FAILED;
        }
    }else if(n->phase==NAMES_BRACKETING){
        if(s->phase==SLOT_QUERY_DONE&&s->query_valid){n->phase=s->reported==n->reported&&!s->hold?NAMES_DONE:NAMES_FAILED;ESP_LOGI(TAG,"MINI_NAMES_END phase=%u completed=%u",n->phase,n->completed);}
        else if(s->phase==SLOT_FAILED||now_ms()>=n->deadline)n->phase=NAMES_FAILED;
    }
    if(n->phase==NAMES_FAILED&&link_state.state!=SCOTT_FAULT){if(n->index<10)n->known[n->index]=3;scott_slot_fail(s,SLOT_UNCERTAIN);scott_fail(&link_state,"name scan failed; no retries");}
    // Refresh the selected name from its newly decoded document; this cache never authorises writes.
    if(response_model.ready&&s->query_valid&&!s->hold&&s->reported>=1&&s->reported<=10&&configuration.index==s->reported-1){unsigned i=s->reported-1;
        size_t length=strlen(response_model.profile);if(n->known[i]!=1&&n->phase!=NAMES_READING&&n->phase!=NAMES_BRACKETING&&length<128&&strcmp(response_model.profile,"UNKNOWN")){memcpy(n->names[i],response_model.profile,length+1);memcpy(n->hash[i],session_xml_sha256,32);n->known[i]=1;}
    }
}
static void run_live_eq(void)
{
    scott_slot_t *slot=scott_slot_owner();if(slot&&(slot->hold||scott_slot_busy(slot)))return;
    if(!response_model.ready||!response_session_healthy())return;
    if(live_eq.state==LIVE_OFF){scott_live_start(&live_eq,link_state.generation,now_ms());ESP_LOGI(TAG,"LIVE_EQ_BEGIN generation=%" PRIu32 " reads=180 stages_per_output=30 no_retries=1 timeout_ms=2000 total_ceiling_ms=60000; mapped_EQ_only Fs_assumption=48000",live_eq.generation);}
    scott_live_tick(&live_eq,now_ms());
    if(live_eq.waiting&&uxQueueMessagesWaiting(rx_queue)==0){
        if(scott_live_accept(&live_eq,link_state.generation,response_session_healthy(),now_ms())){
            if(live_eq.completed%30==0)ESP_LOGI(TAG,"LIVE_EQ_PROGRESS completed=%u/180 elapsed_ms=%" PRIu64,live_eq.completed,now_ms()-live_eq.started);
            if(live_eq.state==LIVE_DONE){
                if(!log_digest("LIVE_EQ_RAW",(const uint8_t *)live_eq.words,sizeof(live_eq.words),live_eq.sha256))live_eq.state=LIVE_FAILED;
                ESP_LOGI(TAG,"LIVE_EQ_SNAPSHOT state=%s elapsed_ms=%" PRIu64 "; saved_crossovers_gain_bypass_not_independently_read live_processing_baseline=UNVERIFIED",live_eq.state==LIVE_DONE?"DONE":"FAILED",now_ms()-live_eq.started);
                idle_baseline_ms=now_ms();idle_60_reported=false;
            }
        }
    }
    if(live_eq.state==LIVE_FAILED){scott_fail(&link_state,"live EQ snapshot failed; no retry");return;}
    uint8_t request[29];size_t n=scott_live_next(&live_eq,now_ms(),request);
    if(n){
        if(CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)ESP_LOGI(TAG,"LIVE_EQ_TX request=%u/180 address=0x%02X%02X generation=%" PRIu32,live_eq.completed+1,request[6],request[7],live_eq.generation);
        if(!before_tx()||!cdc||!check(cdc_acm_host_data_tx_blocking(cdc,request,n,500),"live EQ snapshot bulk OUT")){live_eq.state=LIVE_FAILED;scott_fail(&link_state,"live EQ TX uncertain; no retry");}
    }
}
static void run_gain_probe(void){
 if(group_gain.state!=GAIN_BUSY)return;
 scott_slot_t *s=scott_slot_owner();bool healthy=response_session_healthy()&&s&&s->query_valid&&!s->hold&&s->reported==group_gain.slot;
 unsigned before=group_gain.state;
 if(group_gain.waiting){unsigned phase=group_gain.phase,member=group_gain.member;if(scott_gain_accept(&group_gain,link_state.generation,s?s->reported:0,healthy,uxQueueMessagesWaiting(rx_queue)==0,now_ms()))scott_diag_event(4,0,J_GAIN_PROGRESS,group_gain.generation,group_gain.token,group_gain.group*2+member,phase,group_gain.mask|(uint32_t)group_gain.read_mask<<8);}
 uint8_t request[14];size_t size=scott_gain_next(&group_gain,now_ms(),request);
 if(size){ // Every scalar binding defaults off; enabled groups require explicit bench configuration.
  if((group_gain.operation!=1&&(group_gain.group>=3||!group_gain.verified_binding[group_gain.group]))||!healthy||!before_tx()){group_gain.state=GAIN_UNCERTAIN;group_gain.error=GAIN_SESSION;group_gain.waiting=false;}
  else{log_bytes("GAIN_PROBE_TX",request,size);if(!check(cdc_acm_host_data_tx_blocking(cdc,request,size,500),"scalar probe bulk OUT")){group_gain.state=GAIN_UNCERTAIN;group_gain.error=GAIN_RESPONSE;group_gain.waiting=false;}}
 }
 if(before==GAIN_BUSY&&group_gain.state!=GAIN_BUSY){scott_diag_event(4,group_gain.error?2:0,J_GAIN,group_gain.generation,group_gain.token,group_gain.group,group_gain.state,group_gain.error);ESP_LOGI(TAG,"GAIN_PROBE_END group=%u token=%" PRIu32 " state=%u read_mask=%u verified_mask=%u error=%u; scalar worker complete",group_gain.group,group_gain.token,group_gain.state,group_gain.read_mask,group_gain.mask,group_gain.error);if(group_gain.state==GAIN_INSPECTED){
  const uint8_t *a=group_gain.last[group_gain.group*2],*b=group_gain.last[group_gain.group*2+1];
  ESP_LOGI(TAG,"GAIN_READ group=%s %c=%02X%02X%02X%02X %c=%02X%02X%02X%02X",
    group_gain.group==0?"Front":group_gain.group==1?"Rear":"Sub","ACE"[group_gain.group],
    (unsigned)a[0],(unsigned)a[1],(unsigned)a[2],(unsigned)a[3],"BDF"[group_gain.group],
    (unsigned)b[0],(unsigned)b[1],(unsigned)b[2],(unsigned)b[3]);
 }}
}
static void run_manual(void)
{
    scott_slot_t *slot=scott_slot_owner();
    if(group_gain.state==GAIN_BUSY||(slot&&(slot->hold||scott_slot_busy(slot)))){
        manual.inspection_busy=true;manual_command_t ignored;uint64_t at;
        for(unsigned i=0;i<16&&scott_ble_take(&ignored,&at);++i)(void)scott_overlay_command(&overlay,&manual,ignored,now_ms());
        scott_ble_publish(&manual,(unsigned)startup.phase,false);
        return;
    }
    bool healthy=response_session_healthy() && response_model.ready;
    uint32_t remote_epoch=scott_ble_epoch();
    if (remote_epoch!=manual_remote_epoch) {
        scott_manual_session(&manual,link_state.generation,healthy,false); manual.last_sequence=0;
        manual_remote_epoch=remote_epoch;
    }
    scott_manual_session(&manual,link_state.generation,healthy,scott_ble_connected());
    manual.inspection_busy=live_eq.state!=LIVE_DONE;
    if (CONFIG_SCOTT_TEN_BAND_BENCH_WRITES && healthy && !manual.allocated) {
        (void)scott_manual_allocate(&manual,&response_model);
        for(unsigned out=0;out<6;++out) ESP_LOGI(TAG,"TEN_BAND_ALLOCATION output=%c saved_ON=%u neutral=%u occupied=%u allocated=%u/10; originals require live match before write",
            'A'+out,9+out,manual.free_stages[out],manual.occupied_stages[out],manual.allocated_stages[out]);
    }
    manual_command_t command;uint64_t received_ms;
    for (unsigned i=0;i<16 && scott_ble_take(&command,&received_ms);++i) {
        bool accepted=scott_overlay_command(&overlay,&manual,command,now_ms());
        if(accepted&&command.op!=3)for(unsigned b=0;b<30;++b)if(manual.slots[b].pending&&manual.slots[b].value.sequence==command.sequence)manual.slots[b].received_ms=received_ms;
        ESP_LOGI(TAG,"BLE_COMMAND seq=%" PRIu32 " group=%u band=%u requested_cdb=%d accepted=%u writes_enabled=%u",
            command.sequence,command.group,command.band,command.gain,(unsigned)accepted,(unsigned)manual.enabled);
        scott_diag_event(4,accepted?0:1,J_DSP_REQUEST,manual.generation,command.sequence,command.group*10+command.band,(uint32_t)(int32_t)command.gain,accepted);
        scott_ble_value(&manual,command.group,command.band);
    }
    scott_manual_tick(&manual,now_ms());
    if (manual.waiting && uxQueueMessagesWaiting(rx_queue)==0) {
        bool accept_healthy=response_session_healthy() && response_model.ready;
        uint32_t verified_before=manual.verified_revision;unsigned verified_member=manual.member,verified_phase=manual.phase;
        if (scott_manual_accept(&manual,link_state.generation,accept_healthy,now_ms())) {
            if(manual.verified_revision!=verified_before)ESP_LOGI(TAG,"EQ_VERIFY status=READBACK_MATCH output=%c band=%u sequence=%" PRIu32 " words=5 revision=%" PRIu32,'A'+manual.current/10*2+verified_member,manual.current%10,manual.operation_sequence,manual.verified_revision);
            if(CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)ESP_LOGI(TAG,"MANUAL_RESPONSE_ACCEPTED_EARLY seq=%" PRIu32 " latency_ms=%" PRIu64,
                manual.operation_sequence,now_ms()-(manual.deadline-2000));
            scott_diag_event(4,0,manual.verified_revision!=verified_before?J_DSP_MATCH:verified_phase==1?J_DSP_ACK:J_DSP_PRE_READ,manual.generation,manual.operation_sequence,manual.current,verified_member,verified_phase);
            scott_ble_value(&manual,manual.current/10,manual.current%10);
            if(!manual.active){const manual_slot_t *s=&manual.slots[manual.current];ESP_LOGI(TAG,"EQ_LATENCY seq=%" PRIu32 " receipt_to_start_ms=%" PRIu32 " spacing_ms=%" PRIu32 " ACK_ms=%" PRIu32 "/%" PRIu32 " readback_ms=%" PRIu32 "/%" PRIu32 " total_ms=%" PRIu32,manual.operation_sequence,s->queue_ms,s->spacing_ms,s->ack_ms[0],s->ack_ms[1],s->read_ms[0],s->read_ms[1],s->value.latency);}
        }
    }
    static bool fault_logged;if(!manual.fault)fault_logged=false;if(manual.fault&&!fault_logged){fault_logged=true;unsigned current=manual.current<30?manual.current:0,member=manual.member<2?manual.member:0;const manual_slot_t *s=&manual.slots[current];bool known=s->value.status==MANUAL_UNCERTAIN;scott_diag_event(4,2,J_DSP_FAULT,manual.generation,manual.operation_sequence,(uint32_t)(known?s->value.error:MANUAL_SESSION)|(manual.phase<<8)|((uint32_t)(known?s->value.verified_mask:0)<<16),known?current*2+member:UINT32_MAX,known?s->member[member].target.address:0);}
    if (manual.fault && link_state.state!=SCOTT_FAULT) scott_fail(&link_state,"manual EQ session uncertain; no automatic restore");
    uint8_t request[30]; size_t n=scott_manual_next(&manual,now_ms(),request);
    if (n) {
        if (!before_tx() || !cdc || !healthy) scott_manual_fail(&manual,MANUAL_SESSION);
        else {
            if(CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)ESP_LOGI(TAG,"MANUAL_TX seq=%" PRIu32 " address_member=%u phase=%u t_ms=%" PRIu64 " bytes=%u",
                manual.operation_sequence,manual.member,manual.phase,now_ms(),(unsigned)n);
            if(CONFIG_SCOTT_VERBOSE_DIAGNOSTICS)ESP_LOG_BUFFER_HEX_LEVEL(TAG,request,n,ESP_LOG_INFO);
            if (!check(cdc_acm_host_data_tx_blocking(cdc,request,n,500),"manual EQ bulk OUT")) {
                scott_manual_fail(&manual,MANUAL_RESPONSE); scott_fail(&link_state,"manual TX uncertain");
            }else scott_diag_event(4,0,J_DSP_SENT,manual.generation,manual.operation_sequence,manual.current,manual.member,manual.phase);
        }
    }
    scott_live_update_verified(&live_eq,&manual);
    if(manual.active||manual.fault)scott_ble_value(&manual,manual.current/10,manual.current%10);
    scott_ble_publish(&manual,(unsigned)startup.phase,response_model.ready);
    scott_ble_curves(&response_model,&manual,&live_eq,configuration.candidate_slot,configuration.index);
    if (now_ms()-last_manual_telemetry>=100) {
        last_manual_telemetry=now_ms();
        scott_ble_value(&manual,telemetry_cursor/10,telemetry_cursor%10);
        telemetry_cursor=(telemetry_cursor+1)%30;
    }
}
static void observe_idle(void)
{
    if (manual.transactions || live_eq.state==LIVE_READING) return; // Prior read-only idle diagnostic no longer describes a control session.
    if (startup.phase!=STARTUP_READY) return;
    if (!cdc || atomic_load(&active_generation)!=link_state.generation ||
        atomic_load(&callback_fault) || atomic_load(&callback_gone) || atomic_load(&host_failed) || inspector.gone) {
        scott_fail(&link_state,"validated idle session no longer open");
        run_startup(); return;
    }
    if (scott_config_active(&configuration)) return;
    uint64_t now=now_ms(), elapsed=now-idle_baseline_ms;
    if (now-last_idle_log_ms>=10000) {
        last_idle_log_ms=now;
        ESP_LOGI(TAG,"SESSION_IDLE generation=%" PRIu32 " elapsed_ms=%" PRIu64
                 " CDC=open snapshot_t_ms=%" PRIu64 " DSP_liveness=not_probed",
                 link_state.generation,elapsed,startup.ready_ms);
    }
    if (elapsed>=60000 && !idle_60_reported) {
        idle_60_reported=true;
        ESP_LOGI(TAG,"SESSION_IDLE_60S_OBSERVED generation=%" PRIu32
                 " CDC=open no_application_TX_since_last_sequence; DSP_liveness=not_probed",link_state.generation);
    }
}
static void daemon_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t flags=0;
        if (!check(usb_host_lib_handle_events(portMAX_DELAY,&flags),"Host events")) {
            atomic_store(&host_failed,true); vTaskDelete(NULL); return;
        }
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            esp_err_t e=usb_host_device_free_all();
            if (e!=ESP_ERR_NOT_FINISHED) (void)check(e,"free devices");
        }
        if (flags & USB_HOST_LIB_EVENT_FLAGS_ALL_FREE) ESP_LOGI(TAG,"HOST_ALL_DEVICES_FREE");
    }
}
static void owner_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG,"HOST_READY: autonomous read-only startup; waiting for enumeration");
    for (;;) {
        esp_err_t e=usb_host_client_handle_events(inspector.client,pdMS_TO_TICKS(20));
        if (e!=ESP_ERR_TIMEOUT && !check(e,"inspector events")) stopped=true;
        if (!detaching && (inspector.gone || atomic_load(&callback_gone))) {
            detaching=true;
            scott_manual_fail(&manual,MANUAL_SESSION);
            invalidate_response("USB detach");
            ESP_LOGW(TAG,"SCOTT_NOT_READY: USB detach; invalidate snapshot generation=%" PRIu32,link_state.generation);
            if (scott_config_active(&configuration)) scott_config_fail(&configuration,"USB detach invalidated configuration sequence");
            report_config_result();
            scott_startup_disconnect(&startup,now_ms()); scott_detach(&link_state);
            scott_diag_event(3,1,J_USB_DETACH,link_state.generation,0,0,0,0);
            (void)close_cdc(); drain_rx("RX_DISCARDED_DETACH",false);
        }
        // Preserve the inspector reference until its own DEV_GONE event is consumed.
        // CDC and inspector callbacks can run in either order; never let an old
        // queued DEV_GONE be mistaken for a newly reused USB device handle.
        if (detaching && !stopped && inspector.gone) {
            if (inspector.device && !check(usb_host_device_close(inspector.client,inspector.device),"detached inspection close")) {
                stopped=true; cleanup_failed=true;
            } else {
                inspector.device=NULL; inspector.active_address=0; inspector.gone=false;
                scott_startup_detach(&startup,now_ms()); detaching=false;
                atomic_store(&callback_gone,false); atomic_store(&callback_fault,false);
                ESP_LOGI(TAG,"DETACH_CLEANUP_COMPLETE: waiting for a new enumerated attachment");
            }
        }
        if (detaching && scott_startup_next(&startup,&link_state,now_ms())==STARTUP_ABORT) {
            ESP_LOGE(TAG,"DETACH_EVENT_TIMEOUT: inspector DEV_GONE missing"); stopped=true;
        }
        if (atomic_load(&host_failed)) stopped=true;
        if (stopped) {
            scott_manual_fail(&manual,MANUAL_SESSION);
            scott_ble_publish(&manual,(unsigned)startup.phase,false);
            invalidate_response("USB host/cleanup halt");
            scott_startup_halt(&startup);
            if (!cleanup_failed) {
                bool closed=close_cdc(); drain_rx("RX_AT_HALT",false);
                if (closed && inspector.device) {
                    if (check(usb_host_device_close(inspector.client,inspector.device),"halt inspection close")) inspector.device=NULL;
                }
            }
            ESP_LOGE(TAG,"SCOTT_HALTED: host/cleanup uncertain; no automatic reset or recovery");
            vTaskDelete(NULL); return;
        }
        if (detaching) continue;
        if (inspector.pending_address) {
            uint8_t address=inspector.pending_address; inspector.pending_address=0;
            if (inspector.device) {
                ESP_LOGW(TAG,"ATTACH_IGNORED address=%u: current attachment owns inspector",address);
            } else if (check(usb_host_device_open(inspector.client,address,&inspector.device),"inspection open")) {
                inspector.active_address=address; attachment_ms=inspector.pending_enumerated_ms; print_device();
                const usb_device_desc_t *d=NULL; const usb_config_desc_t *c=NULL;
                if (usb_host_get_device_descriptor(inspector.device,&d)==ESP_OK &&
                    usb_host_get_active_config_descriptor(inspector.device,&c)==ESP_OK &&
                    scott_match_descriptors(d->idVendor,d->idProduct,(const uint8_t *)c,c->wTotalLength)) {
                    scott_attach(&link_state);
                    scott_diag_event(3,0,J_USB_ATTACH,link_state.generation,0,0,0,0);
                    invalidate_response("new USB generation"); response_attempted=false; memset(session_xml_sha256,0,sizeof(session_xml_sha256));
                    scott_config_reset(&configuration); config_reported=false;
                    scott_startup_attach(&startup,link_state.generation,attachment_ms);
                    ESP_LOGI(TAG,"MATCH_DESCRIPTORS_VALID state=ENUMERATED generation=%" PRIu32,link_state.generation);
                    ESP_LOGI(TAG,"STARTUP_BACKOFF eligible_ms=%" PRIu64 " now_ms=%" PRIu64
                             " configured_settle_ms=%" PRIu32 " validated_delay=0 deadline_ms=%" PRIu64,
                             startup.eligible_ms,now_ms(),startup.settle_ms,startup.deadline_ms);
                } else {
                    scott_fail(&link_state,"descriptor mismatch"); startup.phase=STARTUP_FAILED;
                    ESP_LOGE(TAG,"SCOTT_STARTUP_FAILED: MATCH_REJECTED; no CDC interface opened");
                }
            } else ESP_LOGE(TAG,"SCOTT_STARTUP_FAILED: inspection open; wait for new device event");
        }
        if (atomic_load(&callback_fault)) scott_fail(&link_state,"USB error or bounded RX queue overflow (raw evidence incomplete)");
        drain_rx("RX",true);
        scott_state_t before=link_state.state;
        if(CONFIG_SCOTT_COMPLETION_READS)(void)scott_complete_read(&link_state,atomic_load(&active_generation),now_ms(),cdc&&!atomic_load(&callback_fault)&&!atomic_load(&callback_gone)&&!atomic_load(&host_failed)&&!detaching,uxQueueMessagesWaiting(rx_queue)==0);
        scott_poll(&link_state,now_ms());
        if (before==SCOTT_WAITING && link_state.state==SCOTT_IDENTIFIED)
            ESP_LOGI(TAG,"IDENTITY_VALIDATED model=201D-UP6DSPMK2 bytes=179; validated response accepted");
        if (before==SCOTT_WAITING_READ && link_state.state==SCOTT_READ_COMPLETE) {
            ESP_LOGI(TAG,"READ_147D_VALIDATED bytes=29; validated response accepted");
            log_bytes("READ_147D_DATA",link_state.response+8,20);
            for (unsigned i=0;i<5;++i) {
                const uint8_t *word=link_state.response+8+4*i;
                ESP_LOGI(TAG,"WORD[%u]=%02X%02X%02X%02X",i,word[0],word[1],word[2],word[3]);
            }
        }
        run_startup();
        run_config();
        run_response_model();
        live_eq.completion_driven=CONFIG_SCOTT_COMPLETION_READS;
        scott_slot_t *read_slot=scott_slot_owner();if(read_slot){read_slot->completion_driven=CONFIG_SCOTT_COMPLETION_READS;read_slot->eq.completion_driven=CONFIG_SCOTT_COMPLETION_READS;}
        run_slot_inspection();
        run_mini();
        run_live_eq();
        run_gain_probe();
        run_manual();
        static bool usb_fault_logged;if(link_state.state!=SCOTT_FAULT)usb_fault_logged=false;if(link_state.state==SCOTT_FAULT&&!usb_fault_logged){usb_fault_logged=true;scott_diag_event(3,2,J_USB_FAULT,link_state.generation,0,atomic_load(&callback_fault),atomic_load(&callback_gone),atomic_load(&host_failed));}
        scott_diag_owner(&manual,&live_eq,scott_slot_owner()?scott_slot_owner()->reported:0,(unsigned)uxQueueMessagesWaiting(rx_queue));
        scott_overlay_tick(&overlay,&manual);
        scott_slot_t *mini_slot=scott_slot_owner();
        scott_mini_publish(&manual,&overlay,mini_slot?mini_slot->reported:0,mini_slot&&mini_slot->query_valid&&!mini_slot->hold,mini_slot&&scott_slot_busy(mini_slot));
        group_gain.verified_binding[0]=CONFIG_SCOTT_GAIN_FRONT_VERIFIED;group_gain.verified_binding[1]=CONFIG_SCOTT_GAIN_REAR_VERIFIED;group_gain.verified_binding[2]=CONFIG_SCOTT_GAIN_SUB_BENCH;
        scott_mini_gain_publish(&group_gain);
#if CONFIG_SCOTT_SCREEN_CONTROL
        scott_console_snapshot(&manual,&overlay,&group_gain,mini_slot,&live_eq,session_xml_sha256);
#endif
        scott_mini_eq_process(&manual,&live_eq,mini_slot,configuration.index,session_xml_sha256,response_session_healthy()&&response_model.ready);
        observe_idle();
        if (startup.phase==STARTUP_WAIT_DSP && now_ms()-last_wait_log_ms>=30000) {
            last_wait_log_ms=now_ms();
            ESP_LOGI(TAG,"SCOTT_WAIT_DEVICE t_ms=%" PRIu64 "; no enumerated device, no reset/wake/query",now_ms());
        }
    }
}
void app_main(void)
{
    scott_diag_init();
    scott_manual_init(&manual,CONFIG_SCOTT_MANUAL_WRITES||CONFIG_SCOTT_TEN_BAND_BENCH_WRITES);
    if (!scott_ble_start()) { scott_diag_event(2,2,J_BLE_ERROR,0,0,256,0,0);ESP_LOGE(TAG,"BLE_INIT_FAILED: no USB startup"); return; }
    ESP_LOGI(TAG,"BOOT Mission30 firmware=%s IDF=%s reset_reason=%d",esp_app_get_description()->version,esp_get_idf_version(),(int)esp_reset_reason());
    ESP_LOGI(TAG,"CH343 UART0 115200; native USB HOST. Startup=autonomous-read-only, adaptation=Bypass");
    ESP_LOGW(TAG,"TEN_BAND_BENCH_WRITE_GATE enabled=%u; no automatic writes or Save/Store",(unsigned)CONFIG_SCOTT_TEN_BAND_BENCH_WRITES);
    ESP_LOGW(TAG,"VBUS/CC not qualified by firmware. No GPIO power control, automatic reset or wake commands");
    if (!scott_startup_init(&startup,CONFIG_SCOTT_STARTUP_SETTLE_MS,now_ms())) {
        ESP_LOGE(TAG,"SCOTT_HALTED: invalid startup settings"); return;
    }
    ESP_LOGI(TAG,"STARTUP_POLICY settle_ms=%" PRIu32 " delay_validation=unproven identity_max=3"
             " retry_backoff_ms=2000,5000 post_enumeration_budget_ms=30000 parameter_reads_max=1 CDC_idle=open",
             startup.settle_ms);
    rx_queue=xQueueCreate(4,sizeof(rx_chunk_t));
    if (!rx_queue) { ESP_LOGE(TAG,"SCOTT_HALTED: RX queue allocation failed"); return; }
    const usb_host_config_t host={.skip_phy_setup=false,.intr_flags=ESP_INTR_FLAG_LEVEL1};
    if (!check(usb_host_install(&host),"Host install")) { ESP_LOGE(TAG,"SCOTT_HALTED: Host install failed"); return; }
    ESP_LOGI(TAG,"HOST_INIT_OK");
    const usb_host_client_config_t client={.is_synchronous=false,.max_num_event_msg=5,
        .async={.client_event_callback=client_event,.callback_arg=NULL}};
    if (!check(usb_host_client_register(&client,&inspector.client),"inspector register")) { ESP_LOGE(TAG,"SCOTT_HALTED: inspector registration failed"); return; }
    const cdc_acm_host_driver_config_t driver={.driver_task_stack_size=4096,.driver_task_priority=5,.xCoreID=0,.new_dev_cb=NULL};
    if (!check(cdc_acm_host_install(&driver),"CDC driver install")) { ESP_LOGE(TAG,"SCOTT_HALTED: CDC driver install failed"); return; }
    if (xTaskCreate(daemon_task,"usb_daemon",4096,NULL,2,NULL)!=pdPASS ||
        xTaskCreate(owner_task,"scott_owner",TASK_STACK_BYTES,NULL,3,NULL)!=pdPASS)
        ESP_LOGE(TAG,"SCOTT_HALTED: TASK_INIT_FAILED; no automatic restart; no DSP TX");
}
