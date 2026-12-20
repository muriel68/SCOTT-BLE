#include "sdkconfig.h"
#include "scott_uart_status.h"
#if CONFIG_SCOTT_SCREEN_CONTROL
#include "scott_console_service.h"
#endif
#if CONFIG_SCOTT_UART_STATUS
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
static portMUX_TYPE guard=portMUX_INITIALIZER_UNLOCKED;
static scott_status_t cached;
static uint32_t updated;
static bool available;
static void sender(void *arg){
    (void)arg;uint32_t boot;do{boot=esp_random();}while(!boot);uint32_t seq=0;
    for(;;){
        scott_status_t s;uint32_t at;
        portENTER_CRITICAL(&guard);s=cached;at=updated;bool valid=available;portEXIT_CRITICAL(&guard);
        if(valid){
            uint32_t now=(uint32_t)(esp_timer_get_time()/1000);s.boot=boot;s.sequence=++seq;if(!seq)s.sequence=++seq;
            s.uptime_ms=now;s.source_age_ms=now-at;
            strncpy(s.version,esp_app_get_description()->version,sizeof(s.version)-1);
            uint8_t packet[SCOTT_STATUS_BYTES];scott_status_encode(&s,packet);
            /* Only this low-priority UART task transmits. The USB owner never waits
             * for UART completion. Read-only mode retains FIFO/drop behaviour. */
            #if CONFIG_SCOTT_SCREEN_CONTROL
            (void)uart_write_bytes(UART_NUM_1,packet,sizeof(packet));
            scott_console_tick(boot,seq,now);
#else
            (void)uart_tx_chars(UART_NUM_1,(const char *)packet,sizeof(packet));
#endif
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
void scott_uart_status_publish(const scott_status_t *s){
    uint32_t now=(uint32_t)(esp_timer_get_time()/1000);
    portENTER_CRITICAL(&guard);cached=*s;updated=now;available=true;portEXIT_CRITICAL(&guard);
}
bool scott_uart_status_baseline(void){portENTER_CRITICAL(&guard);bool proven=available&&(cached.flags&STATUS_BASELINE);portEXIT_CRITICAL(&guard);return proven;}
void scott_uart_status_init(void){
#if CONFIG_ESP_CONSOLE_UART && CONFIG_ESP_CONSOLE_UART_NUM == 1
    ESP_LOGE("SCOTT_UART","UART1 is assigned to console; optional status disabled");return;
#endif
    int pin=CONFIG_SCOTT_UART_STATUS_TX;
    if(!GPIO_IS_VALID_OUTPUT_GPIO(pin)||pin==19||pin==20||pin==4||pin==5||pin==6||pin==7||pin==43||pin==44||
       pin==0||pin==3||pin==45||pin==46||(pin>=26&&pin<=37)){
        ESP_LOGE("SCOTT_UART","Invalid/conflicting TX GPIO; optional status disabled");return;
    }
#if CONFIG_SCOTT_SCREEN_CONTROL
    if(CONFIG_SCOTT_SCREEN_RX!=9||pin==CONFIG_SCOTT_SCREEN_RX){ESP_LOGE("SCOTT_UART","Screen RX must be reserved GPIO9");return;}
#endif
    uart_config_t config={.baud_rate=115200,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_DISABLE,
        .stop_bits=UART_STOP_BITS_1,.flow_ctrl=UART_HW_FLOWCTRL_DISABLE,.source_clk=UART_SCLK_DEFAULT};
    if(uart_param_config(UART_NUM_1,&config)!=ESP_OK||
       uart_set_pin(UART_NUM_1,pin,
#if CONFIG_SCOTT_SCREEN_CONTROL
       CONFIG_SCOTT_SCREEN_RX,
#else
       UART_PIN_NO_CHANGE,
#endif
UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE)!=ESP_OK)return;
    #if CONFIG_SCOTT_SCREEN_CONTROL
    if(uart_driver_install(UART_NUM_1,2048,1024,0,NULL,0)!=ESP_OK)return;
#else
    if(uart_driver_install(UART_NUM_1,256,0,0,NULL,0)!=ESP_OK)return;
#endif
    if(xTaskCreate(sender,"status_uart",
#if CONFIG_SCOTT_SCREEN_CONTROL
    4096,
#else
    2048,
#endif
    NULL,1,NULL)!=pdPASS){uart_driver_delete(UART_NUM_1);ESP_LOGE("SCOTT_UART","Optional status task unavailable");}
}
#else
bool scott_uart_status_baseline(void){return false;}
void scott_uart_status_init(void){}
void scott_uart_status_publish(const scott_status_t *s){(void)s;}
#endif
