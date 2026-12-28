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
    uint32_t generation;        /**< 本次挂载编号，拒绝跨介质的延迟操作 */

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
static os_mutex_handle_t s_file_mutex;  /**< 文件、目录操作与卸载互斥 */
static fs_vol_t          *s_dir_vol;        /**< 当前打开目录所属的卷      */
static fs_fd_entry_t      s_fds[FS_MAX_OPEN_FILES];  /**< 全局 fd 表    */
static uint32_t s_generation;
static uint32_t s_revision; /**< 在文件系统锁内更新，供只读缓存判定失效 */

int fs_svc_hold_idle(void)
{
    /* 首次挂载前尚没有文件锁，卷服务仍保护设备探测。 */
    return s_file_mutex ? os_svc_mutex_lock(s_file_mutex, OS_NO_WAIT) : ERR_OK;
}

void fs_svc_release_idle(void)
{
    if (s_file_mutex) (void)os_svc_mutex_unlock(s_file_mutex);
}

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

/* exFAT 的文件长度为 64 位。所有持久和临时句柄都要在交给 32 位接口前检查。 */
static int open_file(FIL *file, const char *path, BYTE mode)
{
    FRESULT fr = f_open(file, path, mode);
    if (fr != FR_OK) return fr_to_err(fr);
    if (f_size(file) > UINT32_MAX) {
        f_close(file);
        return ERR_RANGE;
    }
    return ERR_OK;
}

/* ================================================================
 *  卷生命周期
 * ================================================================ */

int fs_svc_mount_ex(const char *drive, fs_vol_t **out)
{
    fs_vol_t *existing;
    fs_vol_t *vol;
    FRESULT fr;
    int rc;

    if (!out) return ERR_PARAM;
    *out = NULL;
    if (!drive) return ERR_PARAM;

    if (!s_file_mutex) s_file_mutex = os_svc_mutex_create();
    if (!s_file_mutex) return ERR_NO_MEM;

    /* 幂等：已挂载则直接返回已有句柄 */
    rc = os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    if (rc != ERR_OK) return rc;
    for (existing = s_vol_list; existing; existing = existing->next) {
        if (strcmp(existing->drive, drive) == 0) break;
    }
    if (existing && existing->mounted) {
        LOG_W("fs_svc_mount: %s already mounted", drive);
        *out = existing;
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_OK;
    }

    /* 分配卷实例 */
    vol = (fs_vol_t *)os_svc_malloc(sizeof(*vol));
    if (!vol) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_NO_MEM;
    }
    memset(vol, 0, sizeof(*vol));

    strncpy(vol->drive, drive, sizeof(vol->drive) - 1);
    vol->drive[sizeof(vol->drive) - 1] = '\0';

    /* 介质已初始化，挂载并确认文件系统可访问 */
    fr = f_mount(&vol->fs, vol->drive, 1);
    if (fr != FR_OK) {
        LOG_D("fs_svc_mount: %s FatFs result=%d", drive, (int)fr);
        f_mount(NULL, vol->drive, 0);
        os_svc_free(vol);
        os_svc_mutex_unlock(s_file_mutex);
        return fr_to_err(fr);
    }

    vol->mounted = 1;
    if (++s_generation == 0u) ++s_generation;
    vol->generation = s_generation;
    ++s_revision;

    /* 链入全局链表 */
    vol->next  = s_vol_list;
    s_vol_list = vol;

    /* 第一个成功挂载的卷自动成为默认 */
    if (!s_default_vol) {
        s_default_vol = vol;
    }

    *out = vol;
    os_svc_mutex_unlock(s_file_mutex);
    LOG_I("fs_svc_mount: %s ready", drive);
    return ERR_OK;
}

fs_vol_t *fs_svc_mount(const char *drive)
{
    fs_vol_t *vol;
    int rc = fs_svc_mount_ex(drive, &vol);

    if (drive && rc != ERR_OK)
        LOG_E("fs_svc_mount: %s failed: %s (%d)", drive, err_code_name(rc), rc);
    return vol;
}

int fs_svc_unmount(fs_vol_t *vol)
{
    fs_vol_t **pp;
    char drive[4];
    uint8_t i;
    FRESULT fr, first_error = FR_OK;

    if (!vol) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    for (pp = &s_vol_list; *pp && *pp != vol; pp = &(*pp)->next) {}
    if (!*pp) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_NOT_FOUND;
    }

    strncpy(drive, vol->drive, sizeof(drive) - 1);
    drive[sizeof(drive) - 1] = '\0';

    /* 关闭该卷上所有打开的文件 */
    for (i = 0; i < FS_MAX_OPEN_FILES; i++) {
        if (s_fds[i].used && s_fds[i].vol == vol) {
            fr = f_close(&s_fds[i].fil);
            if (first_error == FR_OK) first_error = fr;
            s_fds[i].used = 0;
        }
    }

    /* 关闭该卷的目录句柄 */
    if (vol->dir_opened) {
        fr = f_closedir(&vol->dir);
        if (first_error == FR_OK) first_error = fr;
        vol->dir_opened = 0;
    }

    if (s_dir_vol == vol) s_dir_vol = NULL;

    /* 卸载 FATFS */
    fr = f_mount(NULL, drive, 0);
    if (first_error == FR_OK) first_error = fr;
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

    os_svc_mutex_unlock(s_file_mutex);

    LOG_I("fs_svc_unmount: %s released, result=%d", drive, fr_to_err(first_error));
    return fr_to_err(first_error);
}

fs_vol_t *fs_svc_vol_find(const char *drive)
{
    fs_vol_t *vol;

    if (!drive || !s_file_mutex) return NULL;
    os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    for (vol = s_vol_list; vol; vol = vol->next) {
        if (strcmp(vol->drive, drive) == 0) break;
    }
    os_svc_mutex_unlock(s_file_mutex);
    return vol;
}

fs_vol_t *fs_svc_vol_get_default(void)
{
    fs_vol_t *vol;

    if (!s_file_mutex) return NULL;
    os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    vol = s_default_vol;
    os_svc_mutex_unlock(s_file_mutex);
    return vol;
}

/* ================================================================
 *  文件操作
 * ================================================================ */

int fs_svc_open(const char *path, uint8_t mode, uint8_t *fd_out)
{
    fs_vol_t *vol;
    int fd_idx;
    int rc;

    if (!path || !fd_out) {
        return ERR_PARAM;
    }

    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    if (!vol || !vol->mounted) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_NOT_READY;
    }

    fd_idx = fd_alloc(vol);
    if (fd_idx < 0) {
        LOG_E("fs_svc_open: no free fd for %s", path);
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_FULL;
    }

    rc = open_file(&s_fds[fd_idx].fil, path, mode_to_fatfs(mode));
    if (rc != ERR_OK) {
        s_fds[fd_idx].used = 0;
        if (rc != ERR_NOT_FOUND) {
            LOG_E("fs_svc_open: %s failed (%d)", path, rc);
        }
        os_svc_mutex_unlock(s_file_mutex);
        return rc;
    }

    if (mode & (FS_MODE_CREATE | FS_MODE_APPEND)) ++s_revision;
    *fd_out = (uint8_t)fd_idx;
    os_svc_mutex_unlock(s_file_mutex);
    return ERR_OK;
}

/* 计时在取得锁后结束，磁盘 I/O 耗时不计入。 */
int fs_svc_read_timed(uint8_t fd, void *buf, uint32_t size, uint32_t *br, uint32_t *wait_ms)
{
    FRESULT fr;
    UINT actual = 0;
    FIL *fil;
    uint32_t start;

    if (!buf) {
        return ERR_PARAM;
    }

    if (!s_file_mutex) return ERR_NOT_READY;
    if (wait_ms) start = os_svc_get_tick_ms();
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    if (wait_ms) *wait_ms = os_svc_get_tick_ms() - start;
    fil = fd_get(fd);
    if (!fil) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_PARAM;
    }

    fr = f_read(fil, buf, (UINT)size, &actual);
    if (br) {
        *br = (uint32_t)actual;
    }

    if (fr != FR_OK) {
        LOG_E("fs_svc_read: fd=%d failed (%d)", (int)fd, (int)fr);
    }

    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

/* 常规读取走相同的锁和读取路径。 */
int fs_svc_read(uint8_t fd, void *buf, uint32_t size, uint32_t *br)
{
    return fs_svc_read_timed(fd, buf, size, br, NULL);
}

/* 在同一把锁内核对版本并读完各区域，避免跨次挂载读取。 */
int fs_svc_read_spans(const char *path, uint32_t revision,
                     const fs_read_span_t *spans, uint32_t count, uint32_t *size)
{
    fs_vol_t *vol;
    FIL *file;
    FRESULT fr = FR_OK, close_fr;
    uint32_t i;
    UINT actual;
    int rc;

    if (!path || !spans || !count) return ERR_PARAM;
    for (i = 0; i < count; i++) {
        if (!spans[i].buffer || !spans[i].size ||
            spans[i].offset > UINT32_MAX - spans[i].size) return ERR_PARAM;
    }
    if (!s_file_mutex) return ERR_NOT_READY;
    file = os_svc_malloc(sizeof(*file));
    if (!file) return ERR_NO_MEM;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) {
        os_svc_free(file);
        return ERR_BUSY;
    }
    vol = vol_from_path(path);
    if (!vol || !vol->mounted || revision != s_revision) {
        rc = ERR_NOT_READY;
    } else {
        rc = open_file(file, path, FA_READ);
        if (rc == ERR_OK) {
            if (size) *size = (uint32_t)f_size(file);
            for (i = 0; i < count; i++) {
                if (spans[i].offset + spans[i].size > f_size(file)) {
                    fr = FR_DISK_ERR;
                    break;
                }
                fr = f_lseek(file, spans[i].offset);
                if (fr != FR_OK) break;
                fr = f_read(file, spans[i].buffer, spans[i].size, &actual);
                if (fr != FR_OK) break;
                if (actual != spans[i].size) { fr = FR_DISK_ERR; break; }
            }
            close_fr = f_close(file);
            if (fr == FR_OK) fr = close_fr;
            rc = fr_to_err(fr);
        }
    }
    os_svc_mutex_unlock(s_file_mutex);
    os_svc_free(file);
    return rc;
}

/* 挂载编号只在文件锁内读取，不保留可能被卸载释放的卷指针。 */
int fs_svc_get_generation(const char *path, uint32_t *generation)
{
    fs_vol_t *vol;
    int rc;

    if (!path || !generation) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    rc = os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    if (rc != ERR_OK) return rc;
    vol = vol_from_path(path);
    rc = vol && vol->mounted ? ERR_OK : ERR_NOT_READY;
    if (rc == ERR_OK) *generation = vol->generation;
    os_svc_mutex_unlock(s_file_mutex);
    return rc;
}

/* 持锁确认卷可用后读取缓存版本。 */
int fs_svc_get_revision(const char *path, uint32_t *revision)
{
    fs_vol_t *vol;
    int rc;

    if (!path || !revision) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    rc = os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    if (rc != ERR_OK) return rc;
    vol = vol_from_path(path);
    rc = vol && vol->mounted ? ERR_OK : ERR_NOT_READY;
    if (rc == ERR_OK) *revision = s_revision;
    os_svc_mutex_unlock(s_file_mutex);
    return rc;
}

/* 单次短事务共享一个临时 FIL；先核对挂载编号再打开，避免请求落到新卡。 */
static int fs_access_at(const char *path, uint32_t generation, uint32_t offset,
                        void *buffer, uint32_t size, uint32_t *actual,
                        uint8_t writing, uint8_t truncate)
{
    fs_vol_t *vol;
    FIL *file;
    FRESULT fr, close_fr;
    UINT done = 0u;
    int rc;

    if (!path || !generation || !buffer || !size || offset > UINT32_MAX - size)
        return ERR_PARAM;
    if (actual) *actual = 0u;
    if (!s_file_mutex) return ERR_NOT_READY;
    file = os_svc_malloc(sizeof(*file));
    if (!file) return ERR_NO_MEM;
    rc = os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    if (rc != ERR_OK) { os_svc_free(file); return rc; }
    vol = vol_from_path(path);
    if (!vol || !vol->mounted || vol->generation != generation) {
        rc = ERR_NOT_READY;
    } else {
        rc = open_file(file, path, writing ? (FA_WRITE | FA_OPEN_ALWAYS) : FA_READ);
        if (rc == ERR_OK) {
            if (writing) ++s_revision;
            if (offset > f_size(file)) {
                fr = writing ? FR_INVALID_PARAMETER : FR_OK;
            } else {
                fr = f_lseek(file, offset);
                if (fr == FR_OK) {
                    if (writing) fr = f_write(file, buffer, size, &done);
                    else fr = f_read(file, buffer, size, &done);
                }
                if (fr == FR_OK && writing && done == size && truncate)
                    fr = f_truncate(file);
                if (fr == FR_OK && writing && done == size) fr = f_sync(file);
            }
            close_fr = f_close(file);
            if (fr == FR_OK) fr = close_fr;
            rc = fr_to_err(fr);
        }
        if (rc == ERR_OK && writing && done != size) rc = ERR_FS_FULL;
        if (rc == ERR_OK && actual) *actual = done;
    }
    os_svc_mutex_unlock(s_file_mutex);
    os_svc_free(file);
    return rc;
}

/* 读取到 EOF 返回实际长度，输出数据只在成功时有效。 */
int fs_svc_read_at(const char *path, uint32_t generation, uint32_t offset,
                   void *buffer, uint32_t size, uint32_t *actual)
{
    if (!actual) return ERR_PARAM;
    return fs_access_at(path, generation, offset, buffer, size, actual, 0u, 0u);
}

/* 仅完整写入才截尾；失败保留可由上层校验识别的尾部。 */
int fs_svc_write_at(const char *path, uint32_t generation, uint32_t offset,
                    const void *buffer, uint32_t size, uint8_t truncate)
{
    return fs_access_at(path, generation, offset, (void *)buffer, size, NULL, 1u, truncate);
}

int fs_svc_write(uint8_t fd, const void *buf, uint32_t size, uint32_t *bw)
{
    FRESULT fr;
    UINT actual = 0;
    FIL *fil;

    if (!buf) {
        return ERR_PARAM;
    }

    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    fil = fd_get(fd);
    if (!fil) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_PARAM;
    }

    if (f_tell(fil) > UINT32_MAX - size) {
        if (bw) *bw = 0u;
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_RANGE;
    }
    fr = f_write(fil, buf, (UINT)size, &actual);
    if (actual) ++s_revision;
    if (bw) {
        *bw = (uint32_t)actual;
    }

    if (fr != FR_OK) {
        LOG_E("fs_svc_write: fd=%d failed (%d)", (int)fd, (int)fr);
    }

    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

int fs_svc_close(uint8_t fd)
{
    FRESULT fr;
    FIL *fil;

    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    fil = fd_get(fd);
    if (!fil) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_PARAM;
    }

    fr = f_close(fil);
    s_fds[fd].used = 0;

    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

int fs_svc_seek(uint8_t fd, uint32_t offset)
{
    FRESULT fr;
    FIL *fil;

    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    fil = fd_get(fd);
    if (!fil) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_PARAM;
    }

    fr = f_lseek(fil, (FSIZE_t)offset);

    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

int fs_svc_tell(uint8_t fd, uint32_t *pos)
{
    FIL *fil;

    if (!pos) {
        return ERR_PARAM;
    }

    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    fil = fd_get(fd);
    if (!fil) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_PARAM;
    }

    *pos = (uint32_t)f_tell(fil);

    os_svc_mutex_unlock(s_file_mutex);
    return ERR_OK;
}

int fs_svc_size(uint8_t fd, uint32_t *size_out)
{
    FIL *fil;

    if (!size_out) {
        return ERR_PARAM;
    }

    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    fil = fd_get(fd);
    if (!fil) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_PARAM;
    }

    *size_out = (uint32_t)f_size(fil);

    os_svc_mutex_unlock(s_file_mutex);
    return ERR_OK;
}

int fs_svc_sync(uint8_t fd)
{
    FRESULT fr;
    FIL *fil;

    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    fil = fd_get(fd);
    if (!fil) {
        os_svc_mutex_unlock(s_file_mutex);
        return ERR_PARAM;
    }

    fr = f_sync(fil);

    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

/* ================================================================
 *  文件管理
 * ================================================================ */

int fs_svc_delete(const char *path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!path) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_unlink(path) : FR_NOT_READY;
    if (fr == FR_OK) ++s_revision;
    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

int fs_svc_rename(const char *old_path, const char *new_path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!old_path || !new_path) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(old_path);
    fr = vol && vol->mounted ? f_rename(old_path, new_path) : FR_NOT_READY;
    if (fr == FR_OK) ++s_revision;
    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

/* 在文件锁内校验挂载并创建目录，已存在的同名路径须为目录。 */
int fs_svc_mkdir(const char *path, uint32_t generation)
{
    fs_vol_t *vol;
    FRESULT fr;
    int rc;

    if (!path || !path[0] || !generation) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    rc = os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER);
    if (rc != ERR_OK) return rc;
    vol = vol_from_path(path);
    if (!vol || !vol->mounted || vol->generation != generation) {
        rc = ERR_NOT_READY;
    } else {
        fr = f_mkdir(path);
        if (fr == FR_OK) ++s_revision;
        if (fr == FR_EXIST) {
            DIR dir;

            /* 只验证目录类型，避免在 SD 写入调用链上保留完整的长文件名缓冲。 */
            fr = f_opendir(&dir, path);
            if (fr == FR_OK) fr = f_closedir(&dir);
            else if (fr == FR_NO_PATH || fr == FR_NO_FILE) fr = FR_EXIST;
        }
        rc = fr_to_err(fr);
    }
    os_svc_mutex_unlock(s_file_mutex);
    return rc;
}

int fs_svc_stat(const char *path, uint32_t *size_out)
{
    return fs_svc_stat_stamp(path, size_out, NULL);
}

int fs_svc_stat_stamp(const char *path, uint32_t *size_out, uint32_t *stamp_out)
{
    fs_vol_t *vol;
    FILINFO info;
    FRESULT fr;

    if (!path || !size_out) return ERR_PARAM;
    *size_out = 0u;
    if (stamp_out) *stamp_out = 0u;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_stat(path, &info) : FR_NOT_READY;
    os_svc_mutex_unlock(s_file_mutex);
    if (fr == FR_OK) {
        if (info.fsize > UINT32_MAX) return ERR_RANGE;
        *size_out = (uint32_t)info.fsize;
        if (stamp_out) *stamp_out = (uint32_t)info.fdate << 16 | info.ftime;
    }
    return fr_to_err(fr);
}

/* ================================================================
 *  目录操作
 * ================================================================ */

int fs_svc_opendir(const char *path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!path) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = FR_NOT_READY;
    if (vol && vol->mounted) {
        if (s_dir_vol && s_dir_vol->dir_opened) {
            f_closedir(&s_dir_vol->dir);
            s_dir_vol->dir_opened = 0u;
        }
        s_dir_vol = NULL;
        fr = f_opendir(&vol->dir, path);
        if (fr == FR_OK) {
            vol->dir_opened = 1u;
            s_dir_vol = vol;
        }
    }
    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

int fs_svc_readdir(char *name_out, uint32_t size)
{
    return fs_svc_readdir_ex(name_out, size, NULL);
}

int fs_svc_readdir_ex(char *name_out, uint32_t size, fs_dir_info_t *info_out)
{
    FILINFO info;
    FRESULT fr;
    int rc = ERR_NOT_READY;

    if (!name_out || !size) return ERR_PARAM;
    name_out[0] = '\0';
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    if (s_dir_vol && s_dir_vol->dir_opened) {
        fr = f_readdir(&s_dir_vol->dir, &info);
        rc = fr_to_err(fr);
        if (fr == FR_OK) {
            if (!info.fname[0]) rc = ERR_EMPTY;
            else if (strlen(info.fname) >= size) rc = ERR_RANGE;
            else {
                strcpy(name_out, info.fname);
                if (info_out) {
                    info_out->is_dir = (info.fattrib & AM_DIR) != 0;
                    info_out->size_overflow = !info_out->is_dir && info.fsize > UINT32_MAX;
                    info_out->size = info_out->is_dir || info_out->size_overflow
                                   ? 0u : (uint32_t)info.fsize;
                }
            }
        }
    }
    os_svc_mutex_unlock(s_file_mutex);
    return rc;
}

int fs_svc_closedir(void)
{
    FRESULT fr = FR_OK;

    if (!s_file_mutex) return ERR_OK;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    if (s_dir_vol && s_dir_vol->dir_opened) {
        fr = f_closedir(&s_dir_vol->dir);
        s_dir_vol->dir_opened = 0u;
    }
    s_dir_vol = NULL;
    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

/* ================================================================
 *  磁盘信息
 * ================================================================ */

int fs_svc_disk_free(fs_vol_t *vol, uint32_t *total, uint32_t *free)
{
    fs_vol_t *current;
    DWORD clusters;
    FATFS *fs;
    FRESULT fr = FR_NOT_READY;

    if (!vol) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    /* 先确认句柄仍在挂载表中，避免解引用刚被卸载的卷。 */
    for (current = s_vol_list; current; current = current->next) {
        if (current != vol) continue;
        fs = &current->fs;
        fr = f_getfree(current->drive, &clusters, &fs);
        if (fr == FR_OK) {
            if (total) *total = (fs->n_fatent - 2u) * fs->csize / 2u;
            if (free) *free = clusters * fs->csize / 2u;
        }
        break;
    }
    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

/* ================================================================
 *  目录高级操作
 * ================================================================ */

int fs_svc_dir_walk(const char *path, fs_dir_visit_fn_t visit, void *user_data)
{
    fs_vol_t *vol;
    DIR dir;
    FILINFO info;
    fs_dir_entry_t entry;
    FRESULT fr;
    int rc;

    if (!path || !visit) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_opendir(&dir, path) : FR_NOT_READY;
    rc = fr_to_err(fr);
    if (fr == FR_OK) {
        entry.index = 0u;
        for (;;) {
            fr = f_readdir(&dir, &info);
            if (fr != FR_OK) { rc = fr_to_err(fr); break; }
            if (!info.fname[0]) break;
            entry.name = info.fname;
            entry.is_dir = (info.fattrib & AM_DIR) != 0;
            entry.attributes = 0u;
            if (info.fattrib & AM_HID) entry.attributes |= FS_DIR_ATTR_HIDDEN;
            if (info.fattrib & AM_SYS) entry.attributes |= FS_DIR_ATTR_SYSTEM;
            entry.index++;
            rc = visit(&entry, user_data);
            if (rc != 0) { if (rc > 0) rc = ERR_OK; break; }
        }
        f_closedir(&dir);
    }
    os_svc_mutex_unlock(s_file_mutex);
    return rc;
}

/* 每个目录只打开一次。解码任务切曲时临时借用目录栈，遍历完立即归还。
 * 不把整张卡的一次扫描变成长时间的文件锁，也不在重新挂载后使用旧 DIR。 */
int fs_svc_tree_walk(char *path, uint32_t capacity, uint8_t max_depth, uint32_t generation,
                     fs_tree_visit_fn_t visit, void *user)
{
    DIR *dirs;
    FILINFO info;
    fs_vol_t *vol;
    uint32_t start, len, root;
    uint16_t opened = 0u;
    FRESULT fr;
    int rc = ERR_NOT_READY;

    if (!path || !visit || !generation || !max_depth) return ERR_PARAM;
    root = len = (uint32_t)strlen(path);
    if (root != 2u || path[1] != ':' || capacity <= root + 1u) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    dirs = os_svc_malloc((max_depth + 1u) * sizeof(*dirs));
    if (!dirs) return ERR_NO_MEM;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) {
        rc = ERR_BUSY;
        goto done;
    }
    vol = vol_from_path(path);
    if (!vol || !vol->mounted || vol->generation != generation) goto unlock;
    rc = fr_to_err(f_opendir(&dirs[0], path));
    if (rc != ERR_OK) goto unlock;
    opened = 1u;
    start = os_svc_get_tick_ms();
    while (opened) {
        uint8_t attributes = 0u;
        uint8_t directory;
        uint32_t n;
        if (os_svc_get_tick_ms() - start >= 8u) {
            os_svc_mutex_unlock(s_file_mutex);
            os_svc_task_delay(1u);
            if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) {
                rc = ERR_BUSY;
                goto done;
            }
            vol = vol_from_path(path);
            if (!vol || !vol->mounted || vol->generation != generation) {
                rc = ERR_NOT_READY;
                goto unlock; /* 卷已卸载，旧 DIR 内的文件系统指针已失效 */
            }
            start = os_svc_get_tick_ms();
        }
        fr = f_readdir(&dirs[opened - 1u], &info);
        if (fr != FR_OK) { rc = fr_to_err(fr); break; }
        if (!info.fname[0]) {
            f_closedir(&dirs[--opened]);
            if (opened) {
                (void)fs_svc_path_parent(path);
                len = (uint32_t)strlen(path);
            }
            continue;
        }
        directory = (info.fattrib & AM_DIR) != 0u;
        if (info.fattrib & AM_HID) attributes |= FS_DIR_ATTR_HIDDEN;
        if (info.fattrib & AM_SYS) attributes |= FS_DIR_ATTR_SYSTEM;
        n = (uint32_t)strlen(info.fname);
        if (n + 1u >= capacity - len || (directory && opened > max_depth)) continue;
        path[len] = '/';
        memcpy(path + len + 1u, info.fname, n + 1u);
        rc = visit(path, directory, attributes, user);
        if (rc < 0) break;
        if (rc > 0 && directory) {
            fr = f_opendir(&dirs[opened], path);
            if (fr == FR_OK) {
                opened++;
                len += n + 1u;
                rc = ERR_OK;
                continue;
            }
            if (fr != FR_NO_PATH && fr != FR_NO_FILE && fr != FR_DENIED) {
                rc = fr_to_err(fr);
                break;
            }
        }
        path[len] = '\0';
        rc = ERR_OK;
    }
    while (opened) f_closedir(&dirs[--opened]);
unlock:
    os_svc_mutex_unlock(s_file_mutex);
done:
    path[root] = '\0';
    os_svc_free(dirs);
    return rc;
}

int fs_svc_dir_count(const char *path)
{
    fs_vol_t *vol;
    DIR dir;
    FILINFO info;
    FRESULT fr;
    int count = 0;

    if (!path) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_opendir(&dir, path) : FR_NOT_READY;
    if (fr == FR_OK) {
        for (;;) {
            fr = f_readdir(&dir, &info);
            if (fr != FR_OK || !info.fname[0]) break;
            count++;
        }
        f_closedir(&dir);
    }
    os_svc_mutex_unlock(s_file_mutex);
    return fr == FR_OK ? count : fr_to_err(fr);
}

int fs_svc_dir_get_name(const char *path, uint16_t index,
                    char *name, uint32_t size)
{
    fs_vol_t *vol;
    DIR dir;
    FILINFO info;
    FRESULT fr;
    uint32_t number = 0u;
    int rc;

    if (!path || !name || !size || !index) return ERR_PARAM;
    name[0] = '\0';
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_opendir(&dir, path) : FR_NOT_READY;
    rc = fr_to_err(fr);
    if (fr == FR_OK) {
        rc = ERR_EMPTY;
        for (;;) {
            fr = f_readdir(&dir, &info);
            if (fr != FR_OK) { rc = fr_to_err(fr); break; }
            if (!info.fname[0]) break;
            if (++number != index) continue;
            if (strlen(info.fname) >= size) rc = ERR_RANGE;
            else { strcpy(name, info.fname); rc = ERR_OK; }
            break;
        }
        f_closedir(&dir);
    }
    os_svc_mutex_unlock(s_file_mutex);
    return rc;
}

int fs_svc_dir_get_index(const char *path, const char *name)
{
    fs_vol_t *vol;
    DIR dir;
    FILINFO info;
    FRESULT fr;
    int index = 0, found = 0;

    if (!path || !name) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_opendir(&dir, path) : FR_NOT_READY;
    if (fr == FR_OK) {
        for (;;) {
            fr = f_readdir(&dir, &info);
            if (fr != FR_OK || !info.fname[0]) break;
            index++;
            if (fs_svc_path_equal(info.fname, name)) { found = index; break; }
        }
        f_closedir(&dir);
    }
    os_svc_mutex_unlock(s_file_mutex);
    return fr == FR_OK ? found : fr_to_err(fr);
}

int fs_svc_is_dir(const char *path)
{
    fs_vol_t *vol;
    FILINFO info;
    FRESULT fr;

    if (!path) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_stat(path, &info) : FR_NOT_READY;
    os_svc_mutex_unlock(s_file_mutex);
    return fr == FR_OK ? ((info.fattrib & AM_DIR) != 0) : fr_to_err(fr);
}

/* ================================================================
 *  工作目录操作
 * ================================================================ */

int fs_svc_chdir(const char *path)
{
    fs_vol_t *vol;
    FRESULT fr;

    if (!path) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    vol = vol_from_path(path);
    fr = vol && vol->mounted ? f_chdir(path) : FR_NOT_READY;
    os_svc_mutex_unlock(s_file_mutex);
    return fr_to_err(fr);
}

int fs_svc_getcwd(char *buf, uint32_t size)
{
    FRESULT fr;

    if (!buf || !size) return ERR_PARAM;
    if (!s_file_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_file_mutex, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    fr = s_default_vol && s_default_vol->mounted ? f_getcwd(buf, (UINT)size) : FR_NOT_READY;
    os_svc_mutex_unlock(s_file_mutex);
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
