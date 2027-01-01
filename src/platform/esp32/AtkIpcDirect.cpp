#ifdef ATK_MESHCOMBO_V1
// The SDK registers the GPIO interrupt service on its 1 KB "ipc" task, where a tick interrupt can overflow the stack
// ("canary (ipc1)" at boot). A task pinned to the target core runs the call on its own stack instead.

#include <esp_ipc.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

extern "C" esp_err_t __real_esp_ipc_call_blocking(uint32_t cpu_id, esp_ipc_func_t func, void *arg);

extern "C" esp_err_t __wrap_esp_ipc_call_blocking(uint32_t cpu_id, esp_ipc_func_t func, void *arg)
{
    if (func && cpu_id < portNUM_PROCESSORS && !xPortInIsrContext() && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING &&
        xTaskGetAffinity(nullptr) == (BaseType_t)cpu_id) {
        func(arg);
        return ESP_OK;
    }
    return __real_esp_ipc_call_blocking(cpu_id, func, arg);
}
#endif
