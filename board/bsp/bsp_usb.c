/**
 * @file    bsp_usb.c
 * @brief   STM32F1 USB 外设 BSP 实现
 */

#include "bsp_usb.h"

#include "stm32f10x.h"
#include "bsp_delay.h"
#include "hw_config.h"
#include "usb_int.h"
#include "usb_istr.h"
#include "usb_lib.h"
#include "usb_init.h"
#include "usb_pwr.h"

static uint8_t s_initialized;

/* 初始化 USB 外设时钟、数据引脚与中断 */
int bsp_usb_init(void)
{
    GPIO_InitTypeDef gpio;

    if (s_initialized) return ERR_BUSY;

    /* USB 时钟源 = PLL/1.5 = 48MHz（需在 APB1 时钟使能前选择） */
    RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_1Div5);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USB, ENABLE);

    /* DM(PA11)/DP(PA12) 交给 USB 外设（复用推挽） */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_11 | GPIO_Pin_12;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    /* 优先级 4：高于 FreeRTOS 可屏蔽阈值（0x50），枚举不被内核临界区延迟；
       本中断服务程序内不得调用 FreeRTOS API */
    NVIC_SetPriority(USB_LP_CAN1_RX0_IRQn, 4u);
    NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);

    s_initialized = 1u;
    return ERR_OK;
}

/* 关闭 USB 中断 */
static int bsp_usb_irq_disable(void)
{
    NVIC_DisableIRQ(USB_LP_CAN1_RX0_IRQn);
    return ERR_OK;
}

/* 开启 USB 中断 */
static int bsp_usb_irq_enable(void)
{
    NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);
    return ERR_OK;
}

/* USB 低优先级中断入口（复位/挂起/控制传输等） */
void USB_LP_CAN1_RX0_IRQHandler(void)
{
    USB_Istr();
}

/* USB 高优先级中断入口（正确传输） */
void USB_HP_CAN1_TX_IRQHandler(void)
{
    CTR_HP();
}

/* 拉低 DP 并保持：主机侧视为设备移除 */
static void bsp_usb_disconnect_hold(void)
{
    GPIO_InitTypeDef gpio;

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_12;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOA, &gpio);
    GPIO_ResetBits(GPIOA, GPIO_Pin_12);
}

/* 断开-重连脉冲：拉低 DP 后交回 USB 外设，触发主机重新枚举 */
static void bsp_usb_disconnect_pulse(void)
{
    GPIO_InitTypeDef gpio;

    bsp_usb_disconnect_hold();
    bsp_delay_ms(20);

    /* 释放回 USB 外设：外部上拉重新拉高 DP，主机看到新连接事件 */
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_12;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);
}

/* ── 库回调（本板无对应功能，空实现） ── */

/* USB 连接控制（硬连，无软连接电路） */
void USB_Cable_Config(FunctionalState state)
{
    (void)state;
}

void Enter_LowPowerMode(void)
{
}

void Leave_LowPowerMode(void)
{
}

void Get_SerialNum(void)
{
}

void Led_RW_ON(void)
{
}

void Led_RW_OFF(void)
{
}

void USB_NotConfigured_LED(void)
{
}

/* ── 语义接口（设备栈细节收敛实现内） ── */

/* 设备上电待命：断开-重连脉冲 + 中断使能 + USB_Init */
int bsp_usb_power_on(void)
{
    bsp_usb_disconnect_pulse();
    bsp_usb_irq_enable();
    USB_Init();
    return ERR_OK;
}

/* 断电并从主机侧断开（DP 拉低保持）：主机视为设备移除 */
void bsp_usb_power_off(void)
{
    PowerOff();
    bsp_usb_irq_disable();
    bsp_usb_disconnect_hold();
}

/* 主机在总线上：已完成枚举复位（设备进入连接态）且未处于总线挂起 */
int bsp_usb_host_on_bus(void)
{
    if (bDeviceState == (uint32_t)UNCONNECTED) return ERR_NOT_READY;
    if ((_GetCNTR() & CNTR_FSUSP) != 0u) return ERR_NOT_READY;
    return ERR_OK;
}

/* 查询设备协议状态（设备栈状态与项目语义枚举一一对应） */
int bsp_usb_get_device_state(bsp_usb_state_t *out_state)
{
    if (!out_state) return ERR_PARAM;

    *out_state = (bsp_usb_state_t)bDeviceState;
    return ERR_OK;
}
