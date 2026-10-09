/**
 * @file    fs_svc_fatfs.c
 * @brief   文件系统服务——FATFS 实现
 */

#include "fs_svc.h"

#define LOG_TAG "fs_svc"

#include <string.h>

#include "common.h"
#include "error_code.h"
#include "log_svc.h"
#include "os_svc.h"

#include "ff.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define FS_MAX_OPEN_FILES   2   /**< 最大同时打开文件数 */

/* ================================================================
 *  内部结构
 * ================================================================ */

/** @brief 文件系统卷实例（不透明句柄） */
typedef struct fs_vol {
    FATFS   fs;                 /**< FATFS 对象                            */
    char    drive[4];           /**< 盘符字符串（如 "0:"），含结尾 '\0'       */
    uint8_t mounted;            /**< 是否已挂载                             */

    DIR     dir;                /**< 目录遍历句柄                           */
    uint8_t dir_opened;         /**< 目录是否已打开                         */

    struct fs_vol *next;        /**< 内部链表指针                           */
} fs_vol_t;

/** @brief 全局文件描述符表项 */
typedef struct {
    FIL       fil;              /**< FATFS 文件对象                        */
    uint8_t   used;             /**< 是否被占用                             */
    fs_vol_t *vol;              /**< 所属卷（用于 fd → vol 反向查找）        */
} fs_fd_entry_t;

/* ================================================================
 *  全局状态
 * ================================================================ */

static fs_vol_t          *s_vol_list;       /**< 全部卷链表头             */
static fs_vol_t          *s_default_vol;    /**< 默认卷（第一个挂载的）    */
static fs_vol_t          *s_dir_vol;        /**< 当前打开目录所属的卷      */
static fs_fd_entry_t      s_fds[FS_MAX_OPEN_FILES];  /**< 全局 fd 表    */

/* ================================================================
 *  FRESULT → err_code_t 翻译
 * ================================================================ */

static int fr_to_err(FRESULT fr)
{
    switch (fr) {
    case FR_OK:                  return ERR_OK;
    case FR_DISK_ERR:            return ERR_IO;
    case FR_INT_ERR:             return ERR_FAIL;
    case FR_NOT_READY:           return ERR_NOT_READY;
    case FR_NO_FILE:             return ERR_NOT_FOUND;
    case FR_NO_PATH:             return ERR_FS_NOENT;
    case FR_INVALID_NAME:        return ERR_PARAM;
    case FR_DENIED:              return ERR_PERM;
    case FR_EXIST:               return ERR_EXIST;
    case FR_INVALID_OBJECT:      return ERR_PARAM;
    case FR_WRITE_PROTECTED:     return ERR_PERM;
    case FR_INVALID_DRIVE:       return ERR_PARAM;
    case FR_NOT_ENABLED:         return ERR_NOT_READY;
    case FR_NO_FILESYSTEM:       return ERR_FS_CORRUPT;
    case FR_MKFS_ABORTED:        return ERR_FAIL;
    case FR_TIMEOUT:             return ERR_TIMEOUT;
    case FR_LOCKED:              return ERR_LOCKED;
    case FR_NOT_ENOUGH_CORE:     return ERR_NO_MEM;
    case FR_TOO_MANY_OPEN_FILES: return ERR_FULL;
    case FR_INVALID_PARAMETER:   return ERR_PARAM;
    default:                     return ERR_FAIL;
    }
}

/* ================================================================
 *  内部辅助
 * ================================================================ */

/** @brief 从路径中提取盘符并查找卷。无盘符则返回默认卷。 */
static fs_vol_t *vol_from_path(const char *path)
{
    fs_vol_t *vol;

    /* 路径含盘符（如 "0:/dir/file"） → 按盘符查找 */
    if (path[0] != '\0' && path[1] == ':') {
        char drive[4];
        drive[0] = path[0];
        drive[1] = ':';
        drive[2] = '\0';
        for (vol = s_vol_list; vol; vol = vol->next) {
            if (strcmp(vol->drive, drive) == 0) return vol;
        }
        return NULL;
    }

    /* 无盘符 → 使用默认卷 */
    return s_default_vol;
}

static int fd_alloc(fs_vol_t *vol)
{
    uint8_t i;
    for (i = 0; i < FS_MAX_OPEN_FILES; i++) {
        if (!s_fds[i].used) {
            s_fds[i].used = 1;
            s_fds[i].vol  = vol;
            memset(&s_fds[i].fil, 0, sizeof(FIL));
            return (int)i;
        }
    }
    return -1;
}

static FIL *fd_get(uint8_t fd)
{
    if (fd >= FS_MAX_OPEN_FILES || !s_fds[fd].used) {
        return NULL;
    }
    return &s_fds[fd].fil;
}

static BYTE mode_to_fatfs(uint8_t mode)
{
    BYTE fmode = 0;
    if (mode & FS_MODE_READ)            fmode |= FA_READ;
    if (mode & FS_MODE_WRITE)           fmode |= FA_WRITE;
    if (mode & FS_MODE_CREATE) {
        fmode |= FA_OPEN_ALWAYS;
    } else if (mode & FS_MODE_APPEND) {
        fmode |= FA_OPEN_APPEND;
    } else {
        fmode |= FA_OPEN_EXISTING;
    }
    return fmode;
}

/* ================================================================
 *  卷生命周期
 * ================================================================ */

fs_vol_t *fs_svc_mount(const char *drive)
{
    fs_vol_t *existing;
    fs_vol_t *vol;
    FRESULT fr;

    if (!drive) {
        return NULL;
    }

    /* 幂等：已挂载则直接返回已有句柄 */
    existing = fs_svc_vol_find(drive);
    if (existing && existing->mounted) {
        LOG_W("fs_svc_mount: %s already mounted", drive);
        return existing;
    }

    /* 分配卷实例 */
    vol = (fs_vol_t *)os_svc_malloc(sizeof(*vol));
    if (!vol) {
        LOG_E("fs_svc_mount: malloc failed");
        return NULL;
    }
    memset(vol, 0, sizeof(*vol));

    strncpy(vol->drive, drive, sizeof(vol->drive) - 1);
    vol->drive[sizeof(vol->drive) - 1] = '\0';

    /* 挂载 FATFS 卷（介质由卷服务 fs_vol_svc 初始化，此处仅注册文件系统对象） */
    fr = f_mount(&vol->fs, vol->drive, 0);
    if (fr != FR_OK) {
        LOG_E("fs_svc_mount: %s failed (%d)", drive, (int)fr);
        os_svc_free(vol);
        return NULL;
    }

    vol->mounted = 1;

    /* 链入全局链表 */
    vol->next  = s_vol_list;
    s_vol_list = vol;

    /* 第一个成功挂载的卷自动成为默认 */
    if (!s_default_vol) {
        s_default_vol = vol;
    }

    LOG_I("fs_svc_mount: %s ready", drive);
    return vol;
}

void fs_svc_unmount(fs_vol_t *vol)
{
    fs_vol_t **pp;
    char drive[4];
    uint8_t i;

    if (!vol || !vol->mounted) {
        return;
    }

    strncpy(drive, vol->drive, sizeof(drive) - 1);
    drive[sizeof(drive) - 1] = '\0';

    /* 关闭该卷上所有打开的文件 */
    for (i = 0; i < FS_MAX_OPEN_FILES; i++) {
        if (s_fds[i].used && s_fds[i].vol == vol) {
            f_close(&s_fds[i].fil);
            s_fds[i].used = 0;
        }
    }

    /* 关闭该卷的目录句柄 */
    if (vol->dir_opened) {
        f_closedir(&vol->dir);
        vol->dir_opened = 0;
    }

    /* 卸载 FATFS */
    f_mount(NULL, drive, 0);
    vol->mounted = 0;

    /* 从全局链表中移除 */
    for (pp = &s_vol_list; *pp; pp = &(*pp)->next) {
        if (*pp == vol) {
            *pp = vol->next;
            break;
        }
    }

    /* 若卸载的恰好是默认卷，选链表第一个替代 */
    if (s_default_vol == vol) {
        s_default_vol = s_vol_list;
    }

    os_svc_free(vol);

    LOG_I("fs_svc_unmount: %s done", drive);
}

fs_vol_t *fs_svc_vol_find(const char *drive)
{
    fs_vol_t *p;

    if (!drive) {
        return NULL;
    }

    for (p = s_vol_list; p; p = p->next) {
        if (strcmp(p->drive, drive) == 0) {
            return p;
        }
    }
    return NULL;
}

fs_vol_t *fs_svc_vol_get_default(void)
{
    return s_default_vol;
}

/* ================================================================
 *  文件操作
 * ================================================================ */

int fs_svc_open(const char *path, uint8_t mode, uint8_t *fd_out)
{
    fs_vol_t *vol;
    int fd_idx;
    BYTE fmode;
    FRESULT fr;

    if (!path || !fd_out) {
        return ERR_PARAM;
    }

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) {
        return ERR_NOT_READY;
    }

    fd_idx = fd_alloc(vol);
    if (fd_idx < 0) {
        LOG_E("fs_svc_open: no free fd for %s", path);
        return ERR_FULL;
    }

    fmode = mode_to_fatfs(mode);
    fr = f_open(&s_fds[fd_idx].fil, path, fmode);
    if (fr != FR_OK) {
        s_fds[fd_idx].used = 0;
        if (fr != FR_NO_FILE) {
            LOG_E("fs_svc_open: %s failed (%d)", path, (int)fr);
        }
        return fr_to_err(fr);
    }

    *fd_out = (uint8_t)fd_idx;
    return ERR_OK;
}

int fs_svc_read(uint8_t fd, void *buf, uint32_t size, uint32_t *br)
{
    FRESULT fr;
    UINT actual = 0;
    FIL *fil;

    if (!buf) {
        return ERR_PARAM;
    }

    fil = fd_get(fd);
    if (!fil) {
        return ERR_PARAM;
    }

    fr = f_read(fil, buf, (UINT)size, &actual);
    if (br) {
        *br = (uint32_t)actual;
    }

    if (fr != FR_OK) {
        LOG_E("fs_svc_read: fd=%d failed (%d)", (int)fd, (int)fr);
    }

    return fr_to_err(fr);
}

int fs_svc_write(uint8_t fd, const void *buf, uint32_t size, uint32_t *bw)
{
    FRESULT fr;
    UINT actual = 0;
    FIL *fil;

    if (!buf) {
        return ERR_PARAM;
    }

    fil = fd_get(fd);
    if (!fil) {
        return ERR_PARAM;
    }

    fr = f_write(fil, buf, (UINT)size, &actual);
    if (bw) {
        *bw = (uint32_t)actual;
    }

    if (fr != FR_OK) {
        LOG_E("fs_svc_write: fd=%d failed (%d)", (int)fd, (int)fr);
    }

    return fr_to_err(fr);
}

int fs_svc_close(uint8_t fd)
{
    FRESULT fr;
    FIL *fil;

    fil = fd_get(fd);
    if (!fil) {
        return ERR_PARAM;
    }

    fr = f_close(fil);
    s_fds[fd].used = 0;

    return fr_to_err(fr);
}

int fs_svc_seek(uint8_t fd, uint32_t offset)
{
    FRESULT fr;
    FIL *fil;

    fil = fd_get(fd);
    if (!fil) {
        return ERR_PARAM;
    }

    fr = f_lseek(fil, (FSIZE_t)offset);

    return fr_to_err(fr);
}

int fs_svc_tell(uint8_t fd, uint32_t *pos)
{
    FIL *fil;

    if (!pos) {
        return ERR_PARAM;
    }

    fil = fd_get(fd);
    if (!fil) {
        return ERR_PARAM;
    }

    *pos = (uint32_t)f_tell(fil);

    return ERR_OK;
}

int fs_svc_size(uint8_t fd, uint32_t *size_out)
{
    FIL *fil;

    if (!size_out) {
        return ERR_PARAM;
    }

    fil = fd_get(fd);
    if (!fil) {
        return ERR_PARAM;
    }

    *size_out = (uint32_t)f_size(fil);

    return ERR_OK;
}

int fs_svc_sync(uint8_t fd)
{
    FRESULT fr;
    FIL *fil;

    fil = fd_get(fd);
    if (!fil) {
        return ERR_PARAM;
    }

    fr = f_sync(fil);

    return fr_to_err(fr);
}

/* ================================================================
 *  文件管理
 * ================================================================ */

int fs_svc_delete(const char *path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!path) {
        return ERR_PARAM;
    }

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) {
        return ERR_NOT_READY;
    }

    fr = f_unlink(path);
    if (fr != FR_OK && fr != FR_NO_FILE) {
        LOG_E("fs_svc_delete: %s failed (%d)", path, (int)fr);
    }

    return fr_to_err(fr);
}

int fs_svc_rename(const char *old_path, const char *new_path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!old_path || !new_path) {
        return ERR_PARAM;
    }

    vol = vol_from_path(old_path);
    if (!vol || !vol->mounted) {
        return ERR_NOT_READY;
    }

    fr = f_rename(old_path, new_path);
    if (fr != FR_OK) {
        LOG_E("fs_svc_rename: %s -> %s failed (%d)", old_path, new_path, (int)fr);
    }

    return fr_to_err(fr);
}

int fs_svc_stat(const char *path, uint32_t *size_out)
{
    fs_vol_t *vol;
    FILINFO fno;
    FRESULT fr;

    if (!path || !size_out) {
        return ERR_PARAM;
    }

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) {
        return ERR_NOT_READY;
    }

    fr = f_stat(path, &fno);
    if (fr != FR_OK) {
        *size_out = 0;
        return fr_to_err(fr);
    }

    *size_out = (uint32_t)fno.fsize;

    return ERR_OK;
}

/* ================================================================
 *  目录操作
 * ================================================================ */

int fs_svc_opendir(const char *path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!path) {
        return ERR_PARAM;
    }

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) {
        return ERR_NOT_READY;
    }

    /* 如果该卷已有打开的目录，先关闭 */
    if (vol->dir_opened) {
        f_closedir(&vol->dir);
        vol->dir_opened = 0;
    }

    fr = f_opendir(&vol->dir, path);
    if (fr != FR_OK) {
        LOG_E("fs_svc_opendir: %s failed (%d)", path, (int)fr);
        return fr_to_err(fr);
    }

    vol->dir_opened = 1;
    s_dir_vol = vol;

    return ERR_OK;
}

int fs_svc_readdir(char *name_out, uint32_t size)
{
    fs_vol_t *vol = s_dir_vol;
    FILINFO fno;
    FRESULT fr;

    if (!name_out) {
        return ERR_PARAM;
    }

    if (!vol || !vol->dir_opened) {
        return ERR_NOT_READY;
    }

    fr = f_readdir(&vol->dir, &fno);
    if (fr != FR_OK) {
        return fr_to_err(fr);
    }

    if (fno.fname[0] == '\0') {
        return ERR_EMPTY;
    }

    strncpy(name_out, fno.fname, size - 1);
    name_out[size - 1] = '\0';

    return ERR_OK;
}

int fs_svc_closedir(void)
{
    fs_vol_t *vol = s_dir_vol;
    FRESULT fr;

    if (!vol || !vol->dir_opened) {
        return ERR_OK;
    }

    fr = f_closedir(&vol->dir);
    vol->dir_opened = 0;

    return fr_to_err(fr);
}

/* ================================================================
 *  磁盘信息
 * ================================================================ */

int fs_svc_disk_free(fs_vol_t *vol, uint32_t *total, uint32_t *free)
{
    DWORD fre_clust;
    FRESULT res;
    FATFS *fs_ptr;

    if (!vol || !vol->mounted) {
        return ERR_NOT_READY;
    }

    fs_ptr = &vol->fs;
    res = f_getfree(vol->drive, &fre_clust, &fs_ptr);
    if (res != FR_OK) {
        return fr_to_err(res);
    }

    if (total) {
        *total = (vol->fs.n_fatent - 2) * vol->fs.csize / 2;
    }
    if (free) {
        *free = fre_clust * vol->fs.csize / 2;
    }

    return ERR_OK;
}

/* ================================================================
 *  目录高级操作
 * ================================================================ */

int fs_svc_dir_count(const char *path)
{
    fs_vol_t *vol;
    DIR dir;
    FILINFO fno;
    FRESULT res;
    int count = 0;

    if (!path) return ERR_PARAM;

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) return ERR_NOT_READY;

    res = f_opendir(&dir, path);
    if (res != FR_OK) return fr_to_err(res);

    for (;;) {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == 0) break;
        count++;
    }
    f_closedir(&dir);
    return count;
}

int fs_svc_dir_get_name(const char *path, uint16_t index,
                    char *name, uint32_t size)
{
    fs_vol_t *vol;
    DIR dir;
    FILINFO fno;
    FRESULT res;
    uint16_t num = 0;

    if (!path || !name) return ERR_PARAM;

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) return ERR_NOT_READY;

    res = f_opendir(&dir, path);
    if (res != FR_OK) return fr_to_err(res);

    for (;;) {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == 0) break;
        num++;
        if (num == index) {
            strncpy(name, fno.fname, (size_t)(size - 1));
            name[size - 1] = '\0';
            f_closedir(&dir);
            return ERR_OK;
        }
    }
    f_closedir(&dir);
    return ERR_EMPTY;
}

int fs_svc_dir_get_index(const char *path, const char *name)
{
    fs_vol_t *vol;
    DIR dir;
    FILINFO fno;
    FRESULT res;
    int idx = 0;

    if (!path || !name) return ERR_PARAM;

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) return ERR_NOT_READY;

    res = f_opendir(&dir, path);
    if (res != FR_OK) return fr_to_err(res);

    for (;;) {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == 0) break;
        idx++;
        if (strcmp(fno.fname, name) == 0) {
            f_closedir(&dir);
            return idx;
        }
    }
    f_closedir(&dir);
    return 0;
}

int fs_svc_is_dir(const char *path)
{
    fs_vol_t *vol;
    FILINFO fno;
    FRESULT res;

    if (!path) return ERR_PARAM;

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) return ERR_NOT_READY;

    res = f_stat(path, &fno);
    if (res != FR_OK) return 0;

    return (fno.fattrib & AM_DIR) ? 1 : 0;
}

/* ================================================================
 *  工作目录操作
 * ================================================================ */

int fs_svc_chdir(const char *path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!path) return ERR_PARAM;

    vol = vol_from_path(path);
    if (!vol || !vol->mounted) return ERR_NOT_READY;

    fr = f_chdir(path);
    return fr_to_err(fr);
}

int fs_svc_getcwd(char *buf, uint32_t size)
{
    FRESULT fr;

    if (!buf || size == 0) return ERR_PARAM;
    if (!s_default_vol || !s_default_vol->mounted) return ERR_NOT_READY;

    fr = f_getcwd(buf, (UINT)size);
    return fr_to_err(fr);
}

/* ================================================================
 *  编码转换
 * ================================================================ */

int fs_svc_gbk_to_utf8(const uint8_t *gbk, uint32_t gbk_len,
                   char *utf8, uint32_t utf8_size)
{
#if (FF_USE_LFN != 3)
	(void)gbk;
	(void)gbk_len;
	(void)utf8;
	(void)utf8_size;
    return 0;
#else
    uint32_t out = 0;
    uint32_t i   = 0;

    if (!gbk || !utf8 || utf8_size == 0) return ERR_PARAM;

    while (i < gbk_len && out + 3 < utf8_size) {
        if (gbk[i] < 0x80) {
            /* ASCII 单字节：直接映射 */
            utf8[out++] = (char)gbk[i];
            i++;
        } else if (i + 1 < gbk_len) {
            /* GBK 双字节 → Unicode → UTF-8 */
            WCHAR gbk_code = ((WCHAR)gbk[i] << 8) | gbk[i + 1];
            WCHAR uni      = ff_oem2uni(gbk_code, 936);
            if (uni == 0) { i += 2; continue; }
            if (uni < 0x80) {
                utf8[out++] = (char)uni;
            } else if (uni < 0x800) {
                utf8[out++] = (char)(0xC0 | (uni >> 6));
                utf8[out++] = (char)(0x80 | (uni & 0x3F));
            } else {
                utf8[out++] = (char)(0xE0 | (uni >> 12));
                utf8[out++] = (char)(0x80 | ((uni >> 6) & 0x3F));
                utf8[out++] = (char)(0x80 | (uni & 0x3F));
            }
            i += 2;
        } else {
            break;
        }
    }
    utf8[out] = '\0';
    return (int)out;
#endif
}
