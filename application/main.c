#include "app_main.h"

#include "stm32f4xx.h"
#include "app_config.h"

int main(void)
{
    /* App 可能由 Bootloader 跳转或调试器直接启动，入口统一按链接地址设置 VTOR */
    SCB->VTOR = APP_FLASH_APP_BASE;
    __DSB();
    __ISB();

    /* 应用入口：创建主任务并启动调度器（不返回） */
    app_main();

    while (1)
    {
    }
}
