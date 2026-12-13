#include "esp_attr.h"
#include "esp_system.h"
#include "esp32-hal.h"
#include "control_trace.h"

/* Diagnostic only. No credentials, commands or enable state survive a restart. */
#define TRACE_MAGIC 0x52430746u
RTC_NOINIT_ATTR volatile control_trace_t control_trace;
control_trace_t previous_control;

/* Arduino still calls the standard IDF panic handler. No allocation, locks,
   flash writes or logging in the callback. Never retain frame contents. */
static void IRAM_ATTR save_trace(arduino_panic_info_t *info, void *arg) {
    (void)arg;
    control_trace.cpu=(uint32_t)info->core;
    control_trace.pc=(uint32_t)(uintptr_t)info->pc;
    unsigned n=info->backtrace_len<10u?info->backtrace_len:10u;
    for(unsigned i=0;i<n;i++) control_trace.addresses[i]=info->backtrace[i];
    control_trace.count=n;
}

void control_trace_init(void) {
    esp_reset_reason_t cause=esp_reset_reason();
    if ((cause==ESP_RST_INT_WDT || cause==ESP_RST_TASK_WDT || cause==ESP_RST_PANIC ||
         cause==ESP_RST_WDT) && control_trace.magic==TRACE_MAGIC &&
        control_trace.stage<=CONTROL_RELAY && control_trace.count<=10u) previous_control=control_trace;
    control_trace=(control_trace_t){.magic=TRACE_MAGIC};
    set_arduino_panic_handler(save_trace,NULL);
}
