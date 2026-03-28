/**
 * @file    sdlog.h
 * @brief   SD 卡日志组件 API
 *
 * 提供 SD 卡挂载/卸载、热插拔检测、文件追加写入和读取功能。
 */

#ifndef __SDLOG_H
#define __SDLOG_H

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 挂载点，可在编译时通过 -DSDLOG_MOUNT_POINT 覆盖 */
#ifndef SDLOG_MOUNT_POINT
#define SDLOG_MOUNT_POINT   "/sdcard"
#endif

/**
 * @brief 初始化 SD 卡并尝试挂载文件系统。
 *
 * 可在 SD 卡未插入时调用，返回 ESP_ERR_NOT_FOUND 表示暂无卡。
 *
 * @return ESP_OK        挂载成功
 * @return ESP_ERR_NOT_FOUND  SD 卡未插入
 * @return 其他          底层错误
 */
esp_err_t sdlog_mount(void);

/**
 * @brief 卸载文件系统并释放资源。
 */
void sdlog_unmount(void);

/**
 * @brief 查询 SD 卡当前是否已挂载。
 *
 * @return true  已挂载
 * @return false 未挂载
 */
bool sdlog_is_mounted(void);

/**
 * @brief 轮询 SD 卡热插拔状态，状态变化时串口输出提示。
 *
 * 建议在主循环或定时任务中周期调用（如 500ms 一次）。
 */
void sdlog_poll(void);

/**
 * @brief 向指定文件追加一行文本（自动补 '\\n'）。
 *
 * 若 SD 卡未挂载则直接返回 ESP_ERR_INVALID_STATE。
 *
 * @param path  文件路径，如 "/sdcard/log/log"
 * @param line  要写入的字符串（不含换行符）
 * @return ESP_OK 成功，其他失败
 */
esp_err_t sdlog_append(const char *path, const char *line);

/**
 * @brief 向指定文件写入数据（覆盖模式）。
 *
 * @param path  文件路径
 * @param data  要写入的字符串
 * @return ESP_OK 成功，其他失败
 */
esp_err_t sdlog_write(const char *path, const char *data);

/**
 * @brief 从指定文件读取一行内容。
 *
 * @param path      文件路径
 * @param buf       输出缓冲区
 * @param buf_size  缓冲区大小
 * @return ESP_OK 成功，其他失败
 */
esp_err_t sdlog_read_line(const char *path, char *buf, size_t buf_size);

/**
 * @brief 确保目录存在，不存在则创建（仅支持单层）。
 *
 * @param dir_path  目录路径，如 "/sdcard/log"
 * @return ESP_OK 成功，其他失败
 */
esp_err_t sdlog_mkdir(const char *dir_path);

#ifdef __cplusplus
}
#endif

#endif /* __SDLOG_H */
