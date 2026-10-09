/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Flash 分区地址定义 */
#define APP_ADDR            0x0800C000u  /* App 运行区起始地址 */
#define APP_SIZE            (208u * 1024u)  /* App 区大小 208KB */
#define DOWNLOAD_ADDR       0x08040000u  /* Download 下载区起始地址 */
#define DOWNLOAD_SIZE       (256u * 1024u)  /* Download 区大小 256KB */
#define TRAILER_ADDR        (DOWNLOAD_ADDR + DOWNLOAD_SIZE - 64u)  /* Trailer 地址 */

/* 固件元信息 */
#define FW_META_MAGIC       0xB007C0DEu
#define FW_META_SIZE        64u
#define FW_MD5_HEX_LEN      33u

/* 升级状态标志 */
#define UPGRADE_ACTIVE_COPY 0x01u  /* 待搬运 */
#define UPGRADE_ACTIVE_DONE 0x00u  /* 搬运完成 */

/* 搬运缓冲区大小 */
#define COPY_BUF_SIZE       (10u * 1024u)  /* 10KB */

typedef struct {
    uint32_t magic;
    uint32_t fw_size;
    char     fw_md5[FW_MD5_HEX_LEN];
    char     task_id[16];
    uint8_t  active;
    uint8_t  reserved[6];
} fw_meta_t;

/* MD5 上下文 */
typedef struct {
    uint32_t state[4];
    uint32_t count[2];
    uint8_t  buffer[64];
} bt_md5_ctx_t;
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
static uint8_t s_copy_buf[COPY_BUF_SIZE];  /* 搬运缓冲区 */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
int fputc(int ch, FILE *f)
{
    HAL_UART_Transmit(&huart1, (uint8_t *)&ch, 1, HAL_MAX_DELAY);
    return ch;
}

/* ================================================================
 *  Flash 操作封装（直接调用 HAL）
 * ================================================================ */

/* 根据地址获取扇区号 */
static uint32_t get_sector_from_addr(uint32_t addr)
{
    if (addr < 0x08004000) return FLASH_SECTOR_0;  /* 16KB */
    if (addr < 0x08008000) return FLASH_SECTOR_1;  /* 16KB */
    if (addr < 0x0800C000) return FLASH_SECTOR_2;  /* 16KB */
    if (addr < 0x08010000) return FLASH_SECTOR_3;  /* 16KB */
    if (addr < 0x08020000) return FLASH_SECTOR_4;  /* 64KB */
    if (addr < 0x08040000) return FLASH_SECTOR_5;  /* 128KB */
    if (addr < 0x08060000) return FLASH_SECTOR_6;  /* 128KB */
    return FLASH_SECTOR_7;  /* 128KB */
}

/* 擦除 Flash 扇区 */
static int bt_flash_erase(uint32_t addr, uint32_t size)
{
    FLASH_EraseInitTypeDef erase_init;
    uint32_t sector_error;
    uint32_t end_addr = addr + size;
    uint32_t cur_addr = addr;

    HAL_FLASH_Unlock();

    while (cur_addr < end_addr) {
        uint32_t sector = get_sector_from_addr(cur_addr);

        erase_init.TypeErase   = FLASH_TYPEERASE_SECTORS;
        erase_init.VoltageRange = FLASH_VOLTAGE_RANGE_3;
        erase_init.Sector      = sector;
        erase_init.NbSectors   = 1;

        if (HAL_FLASHEx_Erase(&erase_init, &sector_error) != HAL_OK) {
            HAL_FLASH_Lock();
            return -1;
        }

        /* 跳到下一个扇区 */
        if (sector == FLASH_SECTOR_4) {
            cur_addr = 0x08020000;  /* Sector 4 是 64KB */
        } else if (sector >= FLASH_SECTOR_5) {
            cur_addr += 128 * 1024;  /* Sector 5-7 是 128KB */
        } else {
            cur_addr += 16 * 1024;   /* Sector 0-3 是 16KB */
        }
    }

    HAL_FLASH_Lock();
    return 0;
}

/* 写入 Flash */
static int bt_flash_write(uint32_t addr, const uint8_t *data, uint32_t size)
{
    HAL_FLASH_Unlock();

    for (uint32_t i = 0; i < size; i++) {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_BYTE, addr + i, data[i]) != HAL_OK) {
            HAL_FLASH_Lock();
            return -1;
        }
    }

    HAL_FLASH_Lock();
    return 0;
}

/* 读取 Flash（直接读内存地址） */
#define bt_flash_read(addr, buf, size)  memcpy(buf, (const void*)(addr), size)

/* ================================================================
 *  MD5 实现（从 firmware 复制）
 * ================================================================ */

#define MD5_S11  7
#define MD5_S12 12
#define MD5_S13 17
#define MD5_S14 22
#define MD5_S21  5
#define MD5_S22  9
#define MD5_S23 14
#define MD5_S24 20
#define MD5_S31  4
#define MD5_S32 11
#define MD5_S33 16
#define MD5_S34 23
#define MD5_S41  6
#define MD5_S42 10
#define MD5_S43 15
#define MD5_S44 21

#define MD5_F(x, y, z) (((x) & (y)) | ((~(x)) & (z)))
#define MD5_G(x, y, z) (((x) & (z)) | ((y) & (~(z))))
#define MD5_H(x, y, z) ((x) ^ (y) ^ (z))
#define MD5_I(x, y, z) ((y) ^ ((x) | (~(z))))

#define MD5_ROTATE_LEFT(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

#define MD5_FF(a, b, c, d, x, s, ac)  \
    do { (a) += MD5_F((b), (c), (d)) + (x) + (uint32_t)(ac); \
         (a) = MD5_ROTATE_LEFT((a), (s)); (a) += (b); } while (0)

#define MD5_GG(a, b, c, d, x, s, ac)  \
    do { (a) += MD5_G((b), (c), (d)) + (x) + (uint32_t)(ac); \
         (a) = MD5_ROTATE_LEFT((a), (s)); (a) += (b); } while (0)

#define MD5_HH(a, b, c, d, x, s, ac)  \
    do { (a) += MD5_H((b), (c), (d)) + (x) + (uint32_t)(ac); \
         (a) = MD5_ROTATE_LEFT((a), (s)); (a) += (b); } while (0)

#define MD5_II(a, b, c, d, x, s, ac)  \
    do { (a) += MD5_I((b), (c), (d)) + (x) + (uint32_t)(ac); \
         (a) = MD5_ROTATE_LEFT((a), (s)); (a) += (b); } while (0)

static void md5_transform(uint32_t state[4], const uint8_t block[64])
{
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t x[16];

    for (int i = 0; i < 16; i++) {
        x[i] = (uint32_t)block[i*4] | ((uint32_t)block[i*4+1] << 8) |
               ((uint32_t)block[i*4+2] << 16) | ((uint32_t)block[i*4+3] << 24);
    }

    MD5_FF(a,b,c,d,x[0],MD5_S11,0xD76AA478); MD5_FF(d,a,b,c,x[1],MD5_S12,0xE8C7B756);
    MD5_FF(c,d,a,b,x[2],MD5_S13,0x242070DB); MD5_FF(b,c,d,a,x[3],MD5_S14,0xC1BDCEEE);
    MD5_FF(a,b,c,d,x[4],MD5_S11,0xF57C0FAF); MD5_FF(d,a,b,c,x[5],MD5_S12,0x4787C62A);
    MD5_FF(c,d,a,b,x[6],MD5_S13,0xA8304613); MD5_FF(b,c,d,a,x[7],MD5_S14,0xFD469501);
    MD5_FF(a,b,c,d,x[8],MD5_S11,0x698098D8); MD5_FF(d,a,b,c,x[9],MD5_S12,0x8B44F7AF);
    MD5_FF(c,d,a,b,x[10],MD5_S13,0xFFFF5BB1); MD5_FF(b,c,d,a,x[11],MD5_S14,0x895CD7BE);
    MD5_FF(a,b,c,d,x[12],MD5_S11,0x6B901122); MD5_FF(d,a,b,c,x[13],MD5_S12,0xFD987193);
    MD5_FF(c,d,a,b,x[14],MD5_S13,0xA679438E); MD5_FF(b,c,d,a,x[15],MD5_S14,0x49B40821);

    MD5_GG(a,b,c,d,x[1],MD5_S21,0xF61E2562); MD5_GG(d,a,b,c,x[6],MD5_S22,0xC040B340);
    MD5_GG(c,d,a,b,x[11],MD5_S23,0x265E5A51); MD5_GG(b,c,d,a,x[0],MD5_S24,0xE9B6C7AA);
    MD5_GG(a,b,c,d,x[5],MD5_S21,0xD62F105D); MD5_GG(d,a,b,c,x[10],MD5_S22,0x02441453);
    MD5_GG(c,d,a,b,x[15],MD5_S23,0xD8A1E681); MD5_GG(b,c,d,a,x[4],MD5_S24,0xE7D3FBC8);
    MD5_GG(a,b,c,d,x[9],MD5_S21,0x21E1CDE6); MD5_GG(d,a,b,c,x[14],MD5_S22,0xC33707D6);
    MD5_GG(c,d,a,b,x[3],MD5_S23,0xF4D50D87); MD5_GG(b,c,d,a,x[8],MD5_S24,0x455A14ED);
    MD5_GG(a,b,c,d,x[13],MD5_S21,0xA9E3E905); MD5_GG(d,a,b,c,x[2],MD5_S22,0xFCEFA3F8);
    MD5_GG(c,d,a,b,x[7],MD5_S23,0x676F02D9); MD5_GG(b,c,d,a,x[12],MD5_S24,0x8D2A4C8A);

    MD5_HH(a,b,c,d,x[5],MD5_S31,0xFFFA3942); MD5_HH(d,a,b,c,x[8],MD5_S32,0x8771F681);
    MD5_HH(c,d,a,b,x[11],MD5_S33,0x6D9D6122); MD5_HH(b,c,d,a,x[14],MD5_S34,0xFDE5380C);
    MD5_HH(a,b,c,d,x[1],MD5_S31,0xA4BEEA44); MD5_HH(d,a,b,c,x[4],MD5_S32,0x4BDECFA9);
    MD5_HH(c,d,a,b,x[7],MD5_S33,0xF6BB4B60); MD5_HH(b,c,d,a,x[10],MD5_S34,0xBEBFBC70);
    MD5_HH(a,b,c,d,x[13],MD5_S31,0x289B7EC6); MD5_HH(d,a,b,c,x[0],MD5_S32,0xEAA127FA);
    MD5_HH(c,d,a,b,x[3],MD5_S33,0xD4EF3085); MD5_HH(b,c,d,a,x[6],MD5_S34,0x04881D05);
    MD5_HH(a,b,c,d,x[9],MD5_S31,0xD9D4D039); MD5_HH(d,a,b,c,x[12],MD5_S32,0xE6DB99E5);
    MD5_HH(c,d,a,b,x[15],MD5_S33,0x1FA27CF8); MD5_HH(b,c,d,a,x[2],MD5_S34,0xC4AC5665);

    MD5_II(a,b,c,d,x[0],MD5_S41,0xF4292244); MD5_II(d,a,b,c,x[7],MD5_S42,0x432AFF97);
    MD5_II(c,d,a,b,x[14],MD5_S43,0xAB9423A7); MD5_II(b,c,d,a,x[5],MD5_S44,0xFC93A039);
    MD5_II(a,b,c,d,x[12],MD5_S41,0x655B59C3); MD5_II(d,a,b,c,x[3],MD5_S42,0x8F0CCC92);
    MD5_II(c,d,a,b,x[10],MD5_S43,0xFFEFF47D); MD5_II(b,c,d,a,x[1],MD5_S44,0x85845DD1);
    MD5_II(a,b,c,d,x[8],MD5_S41,0x6FA87E4F); MD5_II(d,a,b,c,x[15],MD5_S42,0xFE2CE6E0);
    MD5_II(c,d,a,b,x[6],MD5_S43,0xA3014314); MD5_II(b,c,d,a,x[13],MD5_S44,0x4E0811A1);
    MD5_II(a,b,c,d,x[4],MD5_S41,0xF7537E82); MD5_II(d,a,b,c,x[11],MD5_S42,0xBD3AF235);
    MD5_II(c,d,a,b,x[2],MD5_S43,0x2AD7D2BB); MD5_II(b,c,d,a,x[9],MD5_S44,0xEB86D391);

    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
}

static void bt_md5_init(bt_md5_ctx_t *ctx)
{
    ctx->count[0] = ctx->count[1] = 0;
    ctx->state[0] = 0x67452301u; ctx->state[1] = 0xEFCDAB89u;
    ctx->state[2] = 0x98BADCFEu; ctx->state[3] = 0x10325476u;
}

static void bt_md5_update(bt_md5_ctx_t *ctx, const uint8_t *data, uint32_t len)
{
    uint32_t index = (ctx->count[0] >> 3) & 0x3F;
    uint32_t bit_len = len << 3;
    ctx->count[0] += bit_len;
    if (ctx->count[0] < bit_len) ctx->count[1]++;
    ctx->count[1] += len >> 29;

    uint32_t space = 64u - index;
    if (len >= space) {
        memcpy(&ctx->buffer[index], data, space);
        md5_transform(ctx->state, ctx->buffer);
        uint32_t i;
        for (i = space; i + 63 < len; i += 64)
            md5_transform(ctx->state, &data[i]);
        index = 0;
        data += i;
        len -= i;
    }
    if (len > 0) memcpy(&ctx->buffer[index], data, len);
}

static void bt_md5_final(bt_md5_ctx_t *ctx, uint8_t *digest)
{
    static const uint8_t padding[64] = { 0x80 };
    uint8_t bits[8];
    uint32_t index = (ctx->count[0] >> 3) & 0x3F;
    uint32_t pad_len = (index < 56) ? (56u - index) : (120u - index);

    for (int i = 0; i < 8; i++)
        bits[i] = (uint8_t)((ctx->count[i >> 2] >> ((i & 3) * 8)) & 0xFF);

    bt_md5_update(ctx, padding, pad_len);
    bt_md5_update(ctx, bits, 8);

    for (int i = 0; i < 4; i++) {
        digest[i*4]   = (uint8_t)(ctx->state[i] & 0xFF);
        digest[i*4+1] = (uint8_t)((ctx->state[i] >> 8) & 0xFF);
        digest[i*4+2] = (uint8_t)((ctx->state[i] >> 16) & 0xFF);
        digest[i*4+3] = (uint8_t)((ctx->state[i] >> 24) & 0xFF);
    }
}

/* MD5 校验 Flash 数据 */
static int bt_md5_verify(uint32_t addr, uint32_t size, const char *expected_md5)
{
    bt_md5_ctx_t ctx;
    uint8_t digest[16];
    char hex[33];
    uint32_t offset = 0;
    uint32_t remaining = size;

    bt_md5_init(&ctx);

    while (remaining > 0) {
        uint32_t n = (remaining < COPY_BUF_SIZE) ? remaining : COPY_BUF_SIZE;
        bt_flash_read(addr + offset, s_copy_buf, n);
        bt_md5_update(&ctx, s_copy_buf, n);
        offset += n;
        remaining -= n;
    }

    bt_md5_final(&ctx, digest);

    static const char hex_digits[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        hex[i*2]   = hex_digits[digest[i] >> 4];
        hex[i*2+1] = hex_digits[digest[i] & 0x0F];
    }
    hex[32] = '\0';

    /* 不区分大小写比较 */
    for (int i = 0; i < 32; i++) {
        char c1 = hex[i], c2 = expected_md5[i];
        if (c1 >= 'A' && c1 <= 'Z') c1 += 32;
        if (c2 >= 'A' && c2 <= 'Z') c2 += 32;
        if (c1 != c2) {
            printf("[BT] MD5 mismatch: calc=%s expect=%s\r\n", hex, expected_md5);
            return -1;
        }
    }

    printf("[BT] MD5 OK: %s\r\n", hex);
    return 0;
}

/* ================================================================
 *  固件搬运
 * ================================================================ */

static int bt_copy_firmware(uint32_t dl_addr, uint32_t app_addr, uint32_t size)
{
    printf("[BT] Copy firmware: 0x%08lX -> 0x%08lX, %lu bytes\r\n",
           dl_addr, app_addr, size);

    /* 擦除 App 区 */
    if (bt_flash_erase(app_addr, size) != 0) {
        printf("[BT] Erase app area failed\r\n");
        return -1;
    }

    /* 循环搬运 */
    uint32_t offset = 0;
    while (offset < size) {
        uint32_t chunk = (size - offset > COPY_BUF_SIZE) ? COPY_BUF_SIZE : (size - offset);

        /* 读 Download 区 */
        bt_flash_read(dl_addr + offset, s_copy_buf, chunk);

        /* 写 App 区 */
        if (bt_flash_write(app_addr + offset, s_copy_buf, chunk) != 0) {
            printf("[BT] Write app area failed at offset %lu\r\n", offset);
            return -1;
        }

        offset += chunk;
        printf("[BT] Copied %lu / %lu bytes\r\n", offset, size);
    }

    return 0;
}

__attribute__((noreturn)) static void jump_to_app(uint32_t addr)
{
    uint32_t sp = *(volatile uint32_t *)addr;
    uint32_t pc = *(volatile uint32_t *)(addr + 4);

    printf("[JUMP] -> 0x%08lX (SP=0x%08lX, PC=0x%08lX)\r\n\r\n", addr, sp, pc);
    HAL_Delay(50);

    __disable_irq();

    /* 系统时钟切回 HSI（16MHz），确保 app 能从干净状态重新配置 */
    RCC->CR |= RCC_CR_HSION;
    while (!(RCC->CR & RCC_CR_HSIRDY)) {}

    /* 选 HSI 为系统时钟 */
    RCC->CFGR &= ~RCC_CFGR_SW;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_HSI) {}

    /* 关 PLL，复位分频器 */
    RCC->CR &= ~RCC_CR_PLLON;
    while (RCC->CR & RCC_CR_PLLRDY) {}
    RCC->CFGR &= ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2);

    /* Flash 延迟退回 0 WS（16MHz HSI 无需等待） */
    FLASH->ACR &= ~FLASH_ACR_LATENCY;

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;
    HAL_DeInit();

    SCB->VTOR = addr;
    __set_MSP(sp);
    __enable_irq();

    void (*reset_handler)(void) = (void (*)(void))pc;
    reset_handler();
    while (1) {}
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */
  {
    fw_meta_t meta;
    bt_flash_read(TRAILER_ADDR, &meta, sizeof(meta));

    if (meta.magic == FW_META_MAGIC && meta.active == UPGRADE_ACTIVE_COPY) {
        printf("[BT] Upgrade pending: size=%lu md5=%s\r\n",
               (unsigned long)meta.fw_size, meta.fw_md5);

        if (bt_copy_firmware(DOWNLOAD_ADDR, APP_ADDR, meta.fw_size) == 0) {
            if (bt_md5_verify(APP_ADDR, meta.fw_size, meta.fw_md5) == 0) {
                /* 搬运成功，写 active=0（从 0x01 写 0x00，合法） */
                uint8_t done = UPGRADE_ACTIVE_DONE;
                HAL_FLASH_Unlock();
                HAL_FLASH_Program(FLASH_TYPEPROGRAM_BYTE,
                    TRAILER_ADDR + offsetof(fw_meta_t, active), done);
                HAL_FLASH_Lock();
                printf("[BT] Upgrade done, active -> 0\r\n");
            } else {
                printf("[BT] App MD5 verify FAILED, keep old app\r\n");
            }
        } else {
            printf("[BT] Copy FAILED, keep old app\r\n");
        }
    } else {
        printf("[BT] Normal boot (magic=0x%08lX active=0x%02X)\r\n",
               (unsigned long)meta.magic, meta.active);
    }

    jump_to_app(APP_ADDR);
  }
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 84;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
