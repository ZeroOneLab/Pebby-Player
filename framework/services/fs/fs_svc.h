/**
 * @file    fs_svc.h
 * @brief   文件系统服务——FATFS 薄封装层
 *
 * 对 FATFS 做项目级适配：
 *   - 将 FATFS 的 FRESULT 翻译为项目统一 err_code_t
 *   - 文件描述符使用 uint8_t（支持最多 256 个打开文件，实际上限由内部表决定）
 *   - 对外 API 不暴露任何 FATFS 类型
 *   - 文件大小和偏移按 uint32_t 字节计。打开、查询或写入超出此范围的文件返回 ERR_RANGE。
 *
 * 使用示例：
 *   #include "fs_svc.h"
 *
 *   fs_vol_t *vol = fs_svc_mount("0:");
 *   if (!vol) { error; }
 *
 *   uint8_t fd;
 *   int ret = fs_svc_open("0:/data.txt", FS_MODE_READ, &fd);
 *   if (ret == ERR_OK) {
 *       uint8_t buf[64];
 *       uint32_t br;
 *       fs_svc_read(fd, buf, sizeof(buf), &br);
 *       fs_svc_close(fd);
 *   }
 *   fs_svc_unmount(vol);
 */

#ifndef FS_SVC_H
#define FS_SVC_H

#include <stdint.h>
#include <string.h>

#include "error_code.h"

/* ================================================================
 *  打开模式标志（可按位组合）
 * ================================================================ */

#define FS_MODE_READ    0x01  /**< 读模式 */
#define FS_MODE_WRITE   0x02  /**< 写模式 */
#define FS_MODE_APPEND  0x04  /**< 追加模式（与 WRITE 组合时从末尾开始写） */
#define FS_MODE_CREATE  0x08  /**< 创建模式（文件不存在时新建） */

/* ================================================================
 *  不透明句柄
 * ================================================================ */

/** @brief 文件系统卷句柄（不透明） */
typedef struct fs_vol fs_vol_t;

/* ================================================================
 *  卷生命周期（多卷支持）
 * ================================================================ */

/**
 * @brief   挂载指定盘符的卷
 * @param   [in] drive: 盘符字符串（如 "0:", "1:"）
 * @retval  非 NULL: 卷句柄，挂载成功
 * @retval  NULL:     挂载失败（驱动未就绪/文件系统损坏/I/O错误/内存不足）
 */
fs_vol_t *fs_svc_mount(const char *drive);

/**
 * @brief   挂载指定盘符并返回具体失败原因
 * @param   [in]  drive: 盘符字符串（如 "0:"）
 * @param   [out] out: 成功时为卷句柄，失败时为 NULL
 * @retval  ERR_OK         已挂载并可访问
 * @retval  ERR_FS_CORRUPT 未找到可识别的文件系统
 * @retval  其他 ERR_*    参数、驱动、I/O 或内存错误
 */
int fs_svc_mount_ex(const char *drive, fs_vol_t **out);

/**
 * @brief   卸载卷
 * @param   [in] vol: 卷句柄
 * @retval  ERR_OK 句柄关闭并卸载；其他错误码为关闭/卸载失败
 * @note    无论关闭结果如何均释放卷；交给外部使用者前必须检查返回值。
 */
int fs_svc_unmount(fs_vol_t *vol);

/**
 * @brief   按盘符查找卷
 * @param   [in] drive: 盘符字符串（如 "0:"）
 * @retval  非 NULL: 卷句柄
 * @retval  NULL:     未找到
 */
fs_vol_t *fs_svc_vol_find(const char *drive);

/**
 * @brief   获取默认卷（第一个成功挂载的卷）
 * @retval  卷句柄；无已挂载卷返回 NULL
 */
fs_vol_t *fs_svc_vol_get_default(void);

/* ================================================================
 *  文件操作
 * ================================================================ */

/**
 * @brief   打开文件
 * @param   [in]  path:   文件路径（如 "0:/data.txt"）
 * @param   [in]  mode:   打开模式，FS_MODE_READ / FS_MODE_WRITE / FS_MODE_APPEND / FS_MODE_CREATE 的组合
 * @param   [out] fd_out: 输出文件描述符
 * @retval  ERR_OK              打开成功
 * @retval  ERR_PARAM           path 或 fd_out 为 NULL
 * @retval  ERR_NOT_READY       文件系统未初始化
 * @retval  ERR_NOT_FOUND       文件不存在且未指定 FS_MODE_CREATE
 * @retval  ERR_FS_NOENT        路径不存在
 * @retval  ERR_EXIST           文件已存在（与创建策略冲突）
 * @retval  ERR_FULL            打开文件数达到上限
 * @retval  ERR_PERM            权限不足（写只读文件或目录满）
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_open(const char *path, uint8_t mode, uint8_t *fd_out);

/**
 * @brief   读取文件数据
 * @param   [in]  fd:    文件描述符
 * @param   [out] buf:   读取缓冲区
 * @param   [in]  size:  期望读取字节数
 * @param   [out] br:    实际读取字节数（可为 NULL）
 * @retval  ERR_OK            读取成功，允许 EOF 短读
 * @retval  ERR_PARAM         buf 为 NULL 或 fd 无效
 * @retval  ERR_NOT_READY     文件系统未初始化
 * @retval  ERR_IO            磁盘 I/O 错误
 */
int fs_svc_read(uint8_t fd, void *buf, uint32_t size, uint32_t *br);

/**
 * @brief   读取文件并测量取得文件系统锁的等待时间
 * @param   [in] fd: 文件描述符
 * @param   [out] buf: 读取缓冲区
 * @param   [in] size: 期望读取字节数
 * @param   [out] br: 实际读取字节数，可为 NULL
 * @param   [out] wait_ms: 取得锁后写入等待时间（ms），可为 NULL
 * @retval  ERR_OK 读取成功，允许 EOF 短读
 * @retval  ERR_PARAM 缓冲区或文件描述符无效
 * @retval  ERR_NOT_READY 文件系统未初始化
 * @retval  ERR_BUSY 未取得文件系统锁
 * @retval  其他 ERR_* 文件读取失败
 */
int fs_svc_read_timed(uint8_t fd, void *buf, uint32_t size, uint32_t *br, uint32_t *wait_ms);

/** @brief 只读文件中需要完整读取的一个区域。 */
typedef struct {
    uint32_t offset; /**< 相对文件起点的字节偏移 */
    void *buffer;    /**< 调用方持有的目标缓冲区，整个读取过程内必须有效 */
    uint32_t size;   /**< 必须完整读取的字节数，不可为零 */
} fs_read_span_t;

/**
 * @brief   读取多个文件区域后关闭文件，整个过程与卷卸载互斥
 * @param   [in] path: 完整文件路径
 * @param   [in] revision: fs_svc_get_revision 返回的版本
 * @param   [in] spans: 调用方持有的区域数组及目标缓冲区，返回前必须有效
 * @param   [in] count: 区域数，不可为零
 * @param   [out] size: 文件总字节数，可为 NULL
 * @retval  ERR_OK 所有区域均完整读取
 * @retval  ERR_PARAM 区域参数无效
 * @retval  ERR_NO_MEM 临时文件对象分配失败
 * @retval  ERR_NOT_READY 文件系统或卷不可用，或版本已变化
 * @retval  ERR_IO 文件长度不足或未读满
 * @retval  其他 ERR_* 文件操作失败
 * @note    不占用公共文件描述符。整批共享文件系统锁，调用方应限制区域数。
 *          不得在目录遍历回调、绘制回调或中断中调用。仅在成功后使用输出。
 */
int fs_svc_read_spans(const char *path, uint32_t revision,
                     const fs_read_span_t *spans, uint32_t count, uint32_t *size);

/**
 * @brief   查询本次挂载的编号，重新挂载后编号改变
 * @param   [in] path: 带盘符的路径
 * @param   [out] generation: 非零挂载编号
 * @retval  ERR_OK 成功；ERR_PARAM 参数无效；ERR_NOT_READY 卷不可访问
 */
int fs_svc_get_generation(const char *path, uint32_t *generation);

/**
 * @brief   查询当前文件系统缓存版本
 * @param   [in] path: 用来确认所在卷已挂载的路径
 * @param   [out] revision: 成功时写入版本，只用于相等比较
 * @retval  ERR_OK 成功
 * @retval  ERR_PARAM 参数无效
 * @retval  ERR_NOT_READY 卷不可用
 * @retval  ERR_BUSY 未取得文件系统锁
 * @note    版本由所有卷共享。重新挂载或其他文件的修改也可使缓存失效。
 */
int fs_svc_get_revision(const char *path, uint32_t *revision);

/**
 * @brief   临时打开文件读取一个区域，不占用公共文件描述符
 * @param   [in] path: 文件路径
 * @param   [in] generation: get_generation 返回的挂载编号，拒绝跨卡访问
 * @param   [in] offset: 文件内字节位置
 * @param   [out] buffer: 读取缓冲区
 * @param   [in] size: 缓冲区大小，非零
 * @param   [out] actual: 实际读取字节数，允许 EOF 短读
 * @retval  ERR_OK 成功；ERR_PARAM 参数无效；ERR_NOT_READY 挂载已改变
 * @retval  ERR_NO_MEM 临时对象分配失败；其他 ERR_* 文件操作失败
 * @note    仅任务上下文调用；一次操作与卷卸载互斥，不在绘制或目录回调中调用。
 */
int fs_svc_read_at(const char *path, uint32_t generation, uint32_t offset,
                   void *buffer, uint32_t size, uint32_t *actual);

/**
 * @brief   临时打开或创建文件写入一个区域，同步后关闭
 * @param   [in] path: 文件路径
 * @param   [in] generation: get_generation 返回的挂载编号
 * @param   [in] offset: 写入位置，不得超过已有文件长度
 * @param   [in] buffer: 待写入数据
 * @param   [in] size: 数据字节数，非零
 * @param   [in] truncate: 非零时成功写入后截去尾部，否则保留后续数据
 * @retval  ERR_OK 完整写入并关闭；ERR_FS_FULL 短写；ERR_NOT_READY 挂载已改变
 * @retval  ERR_PARAM 参数无效；ERR_NO_MEM 临时对象分配失败；其他 ERR_* 操作失败
 * @note    不占用公共描述符；失败不保证回滚，调用方须提供格式校验和恢复策略。
 */
int fs_svc_write_at(const char *path, uint32_t generation, uint32_t offset,
                    const void *buffer, uint32_t size, uint8_t truncate);


/**
 * @brief   写入文件数据
 * @param   [in] fd:    文件描述符
 * @param   [in] buf:   写入数据缓冲区
 * @param   [in] size:  期望写入字节数
 * @param   [out] bw:   实际写入字节数（可为 NULL）
 * @retval  ERR_OK            写入成功
 * @retval  ERR_PARAM         buf 为 NULL 或 fd 无效
 * @retval  ERR_NOT_READY     文件系统未初始化
 * @retval  ERR_FS_FULL       存储空间不足
 * @retval  ERR_IO            磁盘 I/O 错误
 */
int fs_svc_write(uint8_t fd, const void *buf, uint32_t size, uint32_t *bw);

/**
 * @brief   关闭文件
 * @param   [in] fd: 文件描述符
 * @retval  ERR_OK            关闭成功
 * @retval  ERR_PARAM         fd 无效
 * @retval  ERR_NOT_READY     文件系统未初始化
 * @retval  ERR_IO            磁盘 I/O 错误
 */
int fs_svc_close(uint8_t fd);

/**
 * @brief   移动文件读写指针
 * @param   [in] fd:     文件描述符
 * @param   [in] offset: 目标偏移量（从文件头计算）
 * @retval  ERR_OK            定位成功
 * @retval  ERR_PARAM         fd 无效
 * @retval  ERR_NOT_READY     文件系统未初始化
 * @retval  ERR_IO            磁盘 I/O 错误
 */
int fs_svc_seek(uint8_t fd, uint32_t offset);

/**
 * @brief   获取当前文件读写指针位置
 * @param   [in]  fd:   文件描述符
 * @param   [out] pos:  当前指针位置（字节偏移）
 * @retval  ERR_OK            查询成功
 * @retval  ERR_PARAM         fd 无效或 pos 为 NULL
 * @retval  ERR_NOT_READY     文件系统未初始化
 */
int fs_svc_tell(uint8_t fd, uint32_t *pos);

/**
 * @brief   获取文件大小（通过已打开的文件描述符）
 * @param   [in]  fd:       文件描述符
 * @param   [out] size_out: 文件大小（字节）
 * @retval  ERR_OK            查询成功
 * @retval  ERR_PARAM         fd 无效或 size_out 为 NULL
 * @retval  ERR_NOT_READY     文件系统未初始化
 */
int fs_svc_size(uint8_t fd, uint32_t *size_out);

/**
 * @brief   将缓存数据强制写入存储介质
 * @param   [in] fd: 文件描述符
 * @retval  ERR_OK            同步成功
 * @retval  ERR_PARAM         fd 无效
 * @retval  ERR_NOT_READY     文件系统未初始化
 * @retval  ERR_IO            磁盘 I/O 错误
 */
int fs_svc_sync(uint8_t fd);

/* ================================================================
 *  文件管理
 * ================================================================ */

/**
 * @brief   删除文件
 * @param   [in] path: 文件路径
 * @retval  ERR_OK              删除成功
 * @retval  ERR_PARAM           path 为 NULL
 * @retval  ERR_NOT_READY       文件系统未初始化
 * @retval  ERR_NOT_FOUND       文件不存在
 * @retval  ERR_FS_NOENT        路径不存在
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_delete(const char *path);

/* 卷服务进入 Stop 前独占 FatFs，持锁时不能调用文件接口。 */
int fs_svc_hold_idle(void);
void fs_svc_release_idle(void);

/**
 * @brief   重命名/移动文件
 * @param   [in] old_path: 旧路径
 * @param   [in] new_path: 新路径
 * @retval  ERR_OK              重命名成功
 * @retval  ERR_PARAM           old_path 或 new_path 为 NULL
 * @retval  ERR_NOT_READY       文件系统未初始化
 * @retval  ERR_NOT_FOUND       源文件不存在
 * @retval  ERR_FS_NOENT        源路径不存在
 * @retval  ERR_EXIST           目标已存在
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_rename(const char *old_path, const char *new_path);

/**
 * @brief   在指定挂载中创建单级目录，已有同名目录视为成功
 * @param   [in] path: 目录路径，父目录须已存在
 * @param   [in] generation: get_generation 返回的非零挂载编号
 * @retval  ERR_OK 目录已创建或已存在
 * @retval  ERR_PARAM 路径为空或挂载编号无效
 * @retval  ERR_NOT_READY 卷不可访问或挂载编号已改变
 * @retval  ERR_EXIST 同名路径是普通文件
 * @retval  ERR_FS_NOENT 父目录不存在
 * @retval  ERR_PERM 介质写保护或拒绝创建
 * @retval  ERR_IO 磁盘操作失败
 * @retval  ERR_NO_MEM 文件系统工作缓冲分配失败
 * @note    挂载检查和建目录共用文件锁，不修改隐藏或系统属性。
 *          其他锁和文件系统错误按服务错误码返回。
 */
int fs_svc_mkdir(const char *path, uint32_t generation);

/**
 * @brief   查询文件大小（通过路径，无需打开文件）
 * @param   [in]  path:     文件路径
 * @param   [out] size_out: 文件大小（字节）；文件不存在时填 0
 * @retval  ERR_OK              查询成功
 * @retval  ERR_PARAM           path 或 size_out 为 NULL
 * @retval  ERR_NOT_READY       文件系统未初始化
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_stat(const char *path, uint32_t *size_out);

/**
 * @brief 查询文件大小及不透明的修改时间标记，用于缓存失效判断
 * @param [in] path: 文件路径
 * @param [out] size_out: 文件大小，失败时为零
 * @param [out] stamp_out: 可为 NULL；文件系统原生时间标记，不作为 UTC 时间使用
 * @retval ERR_OK 查询成功
 * @retval 其他 ERR_* 参数、介质或文件错误
 */
int fs_svc_stat_stamp(const char *path, uint32_t *size_out, uint32_t *stamp_out);

/* ================================================================
 *  目录操作
 * ================================================================ */

/** @brief 目录条目属性，供递归播放等上层跳过系统目录。 */
#define FS_DIR_ATTR_HIDDEN 0x01u
#define FS_DIR_ATTR_SYSTEM 0x02u

/** @brief 目录条目，名称仅在遍历回调期间有效。 */
typedef struct {
    const char *name;
    uint32_t index;           /**< 从 1 开始的目录序号 */
    uint8_t is_dir;
    uint8_t attributes;       /**< FS_DIR_ATTR_* 组合 */
} fs_dir_entry_t;

/** @brief 返回 0 继续、正值结束、负错误码中止；回调中不得执行文件系统 I/O。 */
typedef int (*fs_dir_visit_fn_t)(const fs_dir_entry_t *entry, void *user_data);

/** @brief 独立顺序遍历目录，遍历期间与卷卸载互斥，不改变其他遍历的位置。 */
int fs_svc_dir_walk(const char *path, fs_dir_visit_fn_t visit, void *user_data);

/** 树遍历回调。path 是完整路径，目录返回正数继续向下，0 跳过，负数中止。
 *  路径仅在回调期间有效，回调内不得执行文件系统 I/O。 */
typedef int (*fs_tree_visit_fn_t)(const char *path, uint8_t is_dir, uint8_t attributes, void *user);

/** 按挂载编号逐项遍历，复用调用方以裸盘符初始化的路径缓冲。
 *  路径超长、超过指定子目录深度的项目跳过。每层仅保留一个目录游标。 */
int fs_svc_tree_walk(char *path, uint32_t capacity, uint8_t max_depth, uint32_t generation,
                     fs_tree_visit_fn_t visit, void *user);

/**
 * @brief   打开目录用于遍历
 * @param   [in] path: 目录路径
 * @retval  ERR_OK              打开成功
 * @retval  ERR_PARAM           path 为 NULL
 * @retval  ERR_NOT_READY       文件系统未初始化
 * @retval  ERR_FS_NOENT        目录不存在
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_opendir(const char *path);

/**
 * @brief   读取目录中的下一个条目
 * @param   [out] name_out: 文件名/目录名输出缓冲区
 * @param   [in]  size:     缓冲区大小（字节）
 * @retval  ERR_OK              读取成功
 * @retval  ERR_EMPTY           目录已读完（无更多条目）
 * @retval  ERR_RANGE           名称缓冲不足，不返回截断名称
 * @retval  ERR_PARAM           name_out 为 NULL
 * @retval  ERR_NOT_READY       未先调用 fs_svc_opendir
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_readdir(char *name_out, uint32_t size);

/** @brief 顺序读取目录时随名称一起返回的文件信息。 */
typedef struct {
    uint32_t size;          /**< 字节数；目录或超出范围时为 0 */
    uint8_t is_dir;         /**< 非零表示目录 */
    uint8_t size_overflow;  /**< 文件大小超过 UINT32_MAX 时置 1 */
} fs_dir_info_t;

/**
 * @brief   一次读取下一项的名称、类型和大小，返回值同 fs_svc_readdir。
 * @param   [out] name_out: 名称缓冲区
 * @param   [in]  size: 缓冲区字节数，包含结尾空字符
 * @param   [out] info_out: 可为 NULL；仅 ERR_OK 时有效，大文件通过 size_overflow 标记
 */
int fs_svc_readdir_ex(char *name_out, uint32_t size, fs_dir_info_t *info_out);

/**
 * @brief   关闭当前打开的目录
 * @param   无
 * @retval  ERR_OK              关闭成功
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_closedir(void);

/* ================================================================
 *  磁盘信息
 * ================================================================ */

/**
 * @brief   获取磁盘总容量和剩余容量
 * @param   [in]  vol:   卷句柄
 * @param   [out] total: 总容量（KB），可为 NULL
 * @param   [out] free:  剩余容量（KB），可为 NULL
 * @retval  ERR_OK         查询成功
 * @retval  ERR_PARAM      vol 为 NULL
 * @retval  ERR_NOT_READY  卷未挂载
 * @retval  ERR_IO         磁盘 I/O 错误
 */
int fs_svc_disk_free(fs_vol_t *vol, uint32_t *total, uint32_t *free);

/* ================================================================
 *  目录高级操作
 * ================================================================ */

/**
 * @brief   获取目录中条目数量
 * @param   [in] path: 目录路径
 * @retval  >=0            条目数量
 * @retval  ERR_PARAM      path 为 NULL
 * @retval  ERR_NOT_READY  文件系统未初始化
 * @retval  ERR_IO         磁盘 I/O 错误
 */
int fs_svc_dir_count(const char *path);

/**
 * @brief   获取目录中第 index 个条目的名称
 * @param   [in]  path:  目录路径
 * @param   [in]  index: 条目序号（1 起始）
 * @param   [out] name:  名称输出缓冲区
 * @param   [in]  size:  缓冲区大小（字节）
 * @retval  ERR_OK         查询成功
 * @retval  ERR_PARAM      path / name 为 NULL
 * @retval  ERR_NOT_READY  文件系统未初始化
 * @retval  ERR_EMPTY      index 超出目录条目数
 * @retval  ERR_IO         磁盘 I/O 错误
 * @retval  ERR_RANGE 输出缓冲不足，不返回截断名称
 */
int fs_svc_dir_get_name(const char *path, uint16_t index,
                    char *name, uint32_t size);

/**
 * @brief   查找文件在目录中的序号
 * @param   [in] path: 目录路径
 * @param   [in] name: 要查找的文件名
 * @retval  >=1            序号（1 起始）
 * @retval  0              未找到
 * @retval  ERR_PARAM      path / name 为 NULL
 * @retval  ERR_NOT_READY  文件系统未初始化
 * @retval  ERR_IO         磁盘 I/O 错误
 */
int fs_svc_dir_get_index(const char *path, const char *name);

/**
 * @brief   判断路径是否为目录
 * @param   [in] path: 路径
 * @retval  1              是目录
 * @retval  0              不是目录
 * @retval  ERR_PARAM      path 为 NULL
 * @retval  ERR_NOT_READY  文件系统未初始化
 */
int fs_svc_is_dir(const char *path);

/* ================================================================
 *  路径字符串工具（static inline，不依赖 FATFS）
 * ================================================================ */

static inline const char *fs_svc_file_get_type(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot ? dot + 1 : NULL;
}

/**
 * @brief   判断路径是否为音频文件
 * @param   [in] path: 文件路径
 * @retval  1=是音频文件, 0=不是
 */
static inline int fs_svc_file_is_audio(const char *path)
{
    const char *ext = fs_svc_file_get_type(path);
    if (!ext) return 0;
    if (strcmp(ext, "mp3")  == 0 || strcmp(ext, "MP3")  == 0) return 1;
    if (strcmp(ext, "wav")  == 0 || strcmp(ext, "WAV")  == 0) return 1;
    if (strcmp(ext, "flac") == 0 || strcmp(ext, "FLAC") == 0) return 1;
    if (strcmp(ext, "ape")  == 0 || strcmp(ext, "APE")  == 0) return 1;
    return 0;
}

/* FAT 上沿用媒体列表的比较规则。只折叠 ASCII 大小写，保留 UTF-8 的其他字节。 */
static inline uint8_t fs_svc_path_equal(const char *a, const char *b)
{
    while (*a && *b) {
        uint8_t x = (uint8_t)*a++, y = (uint8_t)*b++;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return 0u;
    }
    return (uint8_t)(*a == *b);
}

/**
 * @brief   从路径中提取文件名
 * @param   [in] path: 路径字符串
 * @retval  最后一个 '/' 或 '\' 之后的字符串指针；无分隔符返回原字符串
 */
static inline const char *fs_svc_path_name(const char *path)
{
    const char *p = strrchr(path, '/');
    if (!p) p = strrchr(path, '\\');
    return p ? p + 1 : path;
}

/**
 * @brief   截断路径到上一级目录（原地修改）
 * @param   [in,out] path: 路径字符串
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无路径分隔符（已在根目录）
 */
static inline int fs_svc_path_parent(char *path)
{
    char *p = strrchr(path, '/');
    if (!p) p = strrchr(path, '\\');
    if (!p) return ERR_PARAM;
    *p = '\0';
    return ERR_OK;
}

/**
 * @brief   在路径末尾追加一级子项（原地修改）
 * @param   [in,out] path: 路径缓冲区
 * @param   [in]     size: 缓冲区大小（字节）
 * @param   [in]     name: 要追加的名称
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    缓冲区不足
 */
static inline int fs_svc_path_join(char *path, uint32_t size, const char *name)
{
    uint32_t len = (uint32_t)strlen(path);
    uint32_t nlen = (uint32_t)strlen(name);
    if (len + 1 + nlen >= size) return ERR_PARAM;
    path[len] = '/';
    memcpy(path + len + 1, name, nlen + 1);
    return ERR_OK;
}

/* ================================================================
 *  工作目录操作
 * ================================================================ */

/**
 * @brief   切换当前工作目录（FATFS 进程级 CWD）
 * @param   [in] path: 目录路径（如 "0:/dir"、"subdir"、".."）
 * @retval  ERR_OK              切换成功
 * @retval  ERR_PARAM           path 为 NULL
 * @retval  ERR_NOT_READY       文件系统未初始化
 * @retval  ERR_FS_NOENT        目录不存在
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_chdir(const char *path);

/**
 * @brief   获取当前工作目录
 * @param   [out] buf:  路径输出缓冲区
 * @param   [in]  size: 缓冲区大小（字节）
 * @retval  ERR_OK              获取成功
 * @retval  ERR_PARAM           buf 为 NULL
 * @retval  ERR_NOT_READY       文件系统未初始化
 * @retval  ERR_IO              磁盘 I/O 错误
 */
int fs_svc_getcwd(char *buf, uint32_t size);

/* ================================================================
 *  编码转换
 * ================================================================ */

/**
 * @brief   将 GBK 字节流转换为 UTF-8 字符串
 * @param   [in]  gbk:       GBK 编码的字节流
 * @param   [in]  gbk_len:   GBK 字节长度
 * @param   [out] utf8:      UTF-8 输出缓冲区
 * @param   [in]  utf8_size: UTF-8 缓冲区大小（字节）
 * @retval  >=0            写入的 UTF-8 字节数（不含结尾 '\0'）
 * @retval  ERR_PARAM      参数无效
 * @note    调用方需确保 utf8 缓冲区足够大（最坏情况 GBK→UTF-8 会膨胀 1.5x）。
 *          内部依赖底层文件系统的 OEM 码表（FATFS: ff_oem2uni, 936=GBK）。
 */
int fs_svc_gbk_to_utf8(const uint8_t *gbk, uint32_t gbk_len,
                   char *utf8, uint32_t utf8_size);

#endif /* FS_SVC_H */
