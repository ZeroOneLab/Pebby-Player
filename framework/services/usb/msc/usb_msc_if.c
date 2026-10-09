/**
 * @file    usb_msc_if.c
 * @brief   USB MSC 介质适配层 —— MSC 库移植契约的唯一实现（唯一硬件适配点）
 *
 * 职责：
 *   - 实现库移植契约：MAL_Init / MAL_GetStatus / MAL_Read / MAL_Write / Mass_* 几何 /
 *     USB_MSC_OnEject
 *   - 维护 LUN 绑定表：LUN → 介质适配块（换介质 / 加介质只改本文件）
 *
 * 运行时约定：
 *   - MAL_* 运行在 USB 中断上下文（介质驱动须支持中断上下文调用；
 *     注册表查找为无锁数组扫描，注册仅发生在启动期）
 *   - 数据访问仅在接管成功后开放：接管前或弹出后统一报“无介质”，
 *     避免与板端文件系统交叠访问
 *
 * 加介质步骤：
 *   ① 本文件加介质适配块 + LUN 表项（下标用 USB_LUN_xxx 宏显式指定）、
 *      USB_LUN_MAX 与 mass_mal.h 的 MAX_LUN 同步；
 *   ② 多介质按启用情况分配 LUN 下标，被宏关闭的介质不占下标；
 *   ③ LUN 数量超过 2 时，同步 usb_scsi.c / memory.c 内几何数组 extern 宽度（库内为 [2]）
 */

#include "usb_msc_if.h"

#include "app_config.h"

#if APP_USB_MSC_EN

#include "mass_mal.h"
#include "hw_config.h"
#include "sd_dev.h"

/* ================================================================
 *  MSC 几何信息（库通过 extern 引用，宽度按库约定 MAX_LUN + 1）
 * ================================================================ */

uint32_t Mass_Memory_Size[MAX_LUN + 1];
uint32_t Mass_Block_Size[MAX_LUN + 1];
uint32_t Mass_Block_Count[MAX_LUN + 1];

static volatile uint8_t s_ejected;      /**< 主机弹出标志（SCSI 中断上下文置位） */

/* ================================================================
 *  LUN 配置：下标 = 介质在 U 盘中的盘序号（0 起）
 *  多介质时按启用情况分配；被宏关闭的介质不占下标
 * ================================================================ */

#define USB_LUN_SD      0u              /**< SD 卡所在 LUN                          */
#define USB_LUN_MAX     1u              /**< 表项数量（须 = mass_mal.h 的 MAX_LUN） */

#if USB_LUN_MAX > MAX_LUN
#error "USB_LUN_MAX 超出库 MAX_LUN，请先修改 mass_mal.h"
#endif

/* ================================================================
 *  介质适配块：SD 卡（sd_dev；与板端文件系统卷共享）
 * ================================================================ */

static sd_dev_t *s_sd;

static int sd_ready(void)
{
    if (!s_sd) s_sd = sd_dev_registry_get(APP_SD0_DEV_NAME);
    return (s_sd && sd_dev_is_available(s_sd) == ERR_OK) ? ERR_OK : ERR_NOT_READY;
}

static int sd_attach(void)
{
    if (!s_sd) s_sd = sd_dev_registry_get(APP_SD0_DEV_NAME);
    if (!s_sd) return ERR_NODEV;

    int rc = sd_dev_init(s_sd);
    if (rc != ERR_OK) return rc;

    Mass_Block_Size[USB_LUN_SD]  = s_sd->info.block_size;
    Mass_Block_Count[USB_LUN_SD] = s_sd->info.block_count;
    Mass_Memory_Size[USB_LUN_SD] = Mass_Block_Count[USB_LUN_SD] *
                                   Mass_Block_Size[USB_LUN_SD];
    return ERR_OK;
}

static void sd_detach(void)
{
    Mass_Memory_Size[USB_LUN_SD] = 0u;
    Mass_Block_Size[USB_LUN_SD]  = 0u;
    Mass_Block_Count[USB_LUN_SD] = 0u;
}

static int sd_read(uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    return sd_dev_read_blocks(s_sd, buf, lba, blocks);
}

static int sd_write(const uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    return sd_dev_write_blocks(s_sd, buf, lba, blocks);
}

/* ================================================================
 *  LUN 绑定表：加盘 = 加一个介质适配块 + 一行表项
 * ================================================================ */

static const usb_medium_t s_medium_sd = {
    .name     = APP_SD0_DEV_NAME,       /* 诊断名与设备注册名同源 */
    .fs_drive = APP_SD0_DRIVE,          /* 与板端卷共享：接管前由服务卸载 */
    .ready    = sd_ready,
    .attach   = sd_attach,
    .detach   = sd_detach,
    .read     = sd_read,
    .write    = sd_write,
};

static const usb_medium_t *const s_lun_table[USB_LUN_MAX] = {
    [USB_LUN_SD] = &s_medium_sd,
};

/* ================================================================
 *  服务接口（任务上下文）
 * ================================================================ */

/* 查询 LUN 总数（= 表项数量） */
uint8_t usb_msc_if_lun_count(void)
{
    return USB_LUN_MAX;
}

/* 按 LUN 查询介质适配块（NULL = 该 LUN 未使用） */
const usb_medium_t *usb_msc_if_lun(uint8_t lun)
{
    return (lun < USB_LUN_MAX) ? s_lun_table[lun] : NULL;
}

/* 查询主机弹出标志（SCSI 中断置位，任务上下文读取） */
int usb_msc_if_is_ejected(void)
{
    return s_ejected ? 1 : 0;
}

/* 总线断开：清除弹出标志，下次接入重新接管 */
void usb_msc_if_reset_eject(void)
{
    s_ejected = 0u;
}

/* ================================================================
 *  MSC 库移植契约（ISR 上下文）
 * ================================================================ */

/* 介质初始化：按 LUN 分发到介质适配块的 attach */
uint16_t MAL_Init(uint8_t lun)
{
    const usb_medium_t *m = usb_msc_if_lun(lun);
    if (!m) return MAL_FAIL;
    return (m->attach() == ERR_OK) ? MAL_OK : MAL_FAIL;
}

/* 介质在位与几何有效性查询：未接管 / 已弹出 / 介质丢失均报失败 */
uint16_t MAL_GetStatus(uint8_t lun)
{
    const usb_medium_t *m = usb_msc_if_lun(lun);
    if (!m || s_ejected) return MAL_FAIL;
    if (m->ready() != ERR_OK) return MAL_FAIL;
    return (Mass_Block_Count[lun] != 0u) ? MAL_OK : MAL_FAIL;
}

/* 块读：按几何折算 LBA 后分发到介质适配块（ISR 上下文） */
uint16_t MAL_Read(uint8_t lun, uint32_t Memory_Offset, uint32_t *Readbuff,
                  uint16_t Transfer_Length)
{
    const usb_medium_t *m = usb_msc_if_lun(lun);
    uint32_t lba, count;

    if (!m || !Readbuff || s_ejected) return MAL_FAIL;
    if (Mass_Block_Size[lun] == 0u) return MAL_FAIL;

    lba   = Memory_Offset / Mass_Block_Size[lun];
    count = Transfer_Length / Mass_Block_Size[lun];
    return (m->read((uint8_t *)Readbuff, lba, count) == ERR_OK) ? MAL_OK : MAL_FAIL;
}

/* 块写：按几何折算 LBA 后分发到介质适配块（ISR 上下文） */
uint16_t MAL_Write(uint8_t lun, uint32_t Memory_Offset, uint32_t *Writebuff,
                   uint16_t Transfer_Length)
{
    const usb_medium_t *m = usb_msc_if_lun(lun);
    uint32_t lba, count;

    if (!m || !Writebuff || s_ejected) return MAL_FAIL;
    if (Mass_Block_Size[lun] == 0u) return MAL_FAIL;

    lba   = Memory_Offset / Mass_Block_Size[lun];
    count = Transfer_Length / Mass_Block_Size[lun];
    return (m->write((const uint8_t *)Writebuff, lba, count) == ERR_OK)
               ? MAL_OK : MAL_FAIL;
}

/* MSC 主机弹出通知（SCSI START STOP UNIT, LoEj=1，USB 中断上下文）：
   置位后介质探测/读写均报“无介质”，由轮询任务归还卷并等待总线断开 */
void USB_MSC_OnEject(uint8_t lun)
{
    if (lun < USB_LUN_MAX && s_lun_table[lun]) {
        s_ejected = 1u;
    }
}

#endif /* APP_USB_MSC_EN */
