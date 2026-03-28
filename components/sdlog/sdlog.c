/**
 * @file    sdlog.c
 * @brief   SD 卡日志组件实现
 */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "sdlog.h"
#include "sdkconfig.h"

#if SOC_SDMMC_IO_POWER_EXTERNAL
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#endif

#define TAG "sdlog"

#define SDLOG_IS_UHS1 \
    (CONFIG_SDLOG_SPEED_UHS_I_SDR50 || CONFIG_SDLOG_SPEED_UHS_I_DDR50)

static sdmmc_card_t *s_card          = NULL;
static bool          s_mounted       = false;
static bool          s_warned_absent = false; /* 已发出拔卡警告，避免重复打印 */

#if CONFIG_SDLOG_PWR_CTRL_LDO_INTERNAL_IO
static sd_pwr_ctrl_handle_t s_pwr_ctrl = NULL;
#endif

/* ------------------------------------------------------------------ */
/* 内部：构建主机 / 插槽配置                                            */
/* ------------------------------------------------------------------ */
static void priv_build_host_slot(sdmmc_host_t *host, sdmmc_slot_config_t *slot)
{
    *host = (sdmmc_host_t)SDMMC_HOST_DEFAULT();

#if CONFIG_SDLOG_SPEED_HS
    host->max_freq_khz = SDMMC_FREQ_HIGHSPEED;
#elif CONFIG_SDLOG_SPEED_UHS_I_SDR50
    host->slot = SDMMC_HOST_SLOT_0;
    host->max_freq_khz = SDMMC_FREQ_SDR50;
    host->flags &= ~SDMMC_HOST_FLAG_DDR;
#elif CONFIG_SDLOG_SPEED_UHS_I_DDR50
    host->slot = SDMMC_HOST_SLOT_0;
    host->max_freq_khz = SDMMC_FREQ_DDR50;
#endif

    *slot = (sdmmc_slot_config_t)SDMMC_SLOT_CONFIG_DEFAULT();

#if SDLOG_IS_UHS1
    slot->flags |= SDMMC_SLOT_FLAG_UHS1;
#endif

#ifdef CONFIG_SDLOG_BUS_WIDTH_4
    slot->width = 4;
#else
    slot->width = 1;
#endif

#ifdef CONFIG_SOC_SDMMC_USE_GPIO_MATRIX
    slot->clk = CONFIG_SDLOG_PIN_CLK;
    slot->cmd = CONFIG_SDLOG_PIN_CMD;
    slot->d0  = CONFIG_SDLOG_PIN_D0;
#ifdef CONFIG_SDLOG_BUS_WIDTH_4
    slot->d1 = CONFIG_SDLOG_PIN_D1;
    slot->d2 = CONFIG_SDLOG_PIN_D2;
    slot->d3 = CONFIG_SDLOG_PIN_D3;
#endif
#endif

    slot->flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
}

/* ------------------------------------------------------------------ */
/* 公开 API                                                             */
/* ------------------------------------------------------------------ */

esp_err_t sdlog_mount(void)
{
    if (s_mounted) return ESP_OK;

#if CONFIG_SDLOG_PWR_CTRL_LDO_INTERNAL_IO
    if (s_pwr_ctrl == NULL) {
        sd_pwr_ctrl_ldo_config_t ldo_cfg = {
            .ldo_chan_id = CONFIG_SDLOG_PWR_CTRL_LDO_IO_ID,
        };
        esp_err_t r = sd_pwr_ctrl_new_on_chip_ldo(&ldo_cfg, &s_pwr_ctrl);
        if (r != ESP_OK) {
            ESP_LOGE(TAG, "LDO 初始化失败: %s", esp_err_to_name(r));
            return r;
        }
    }
#endif

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
#ifdef CONFIG_SDLOG_FORMAT_IF_MOUNT_FAILED
        .format_if_mount_failed = true,
#else
        .format_if_mount_failed = false,
#endif
        .max_files = 5,
        .allocation_unit_size = 16 * 1024,
    };

    sdmmc_host_t        host;
    sdmmc_slot_config_t slot;
    priv_build_host_slot(&host, &slot);

#if CONFIG_SDLOG_PWR_CTRL_LDO_INTERNAL_IO
    host.pwr_ctrl_handle = s_pwr_ctrl;
#endif

    /* 挂载期间压制底层驱动的错误/警告日志，避免 SD 未插入时刷屏 */
    esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_NONE);
    esp_log_level_set("sdmmc_common",  ESP_LOG_NONE);
    esp_err_t ret = esp_vfs_fat_sdmmc_mount(SDLOG_MOUNT_POINT, &host, &slot,
                                             &mount_cfg, &s_card);
    esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_WARN);
    esp_log_level_set("sdmmc_common",  ESP_LOG_WARN);

    if (ret != ESP_OK) {
        return ret;
    }

    s_mounted       = true;
    s_warned_absent = false; /* 卡重新插入，复位警告标志 */
    ESP_LOGI(TAG, "SD 卡已挂载");
    printf("[SD] SD 卡已插入\r\n");
    sdmmc_card_print_info(stdout, s_card);
    return ESP_OK;
}

void sdlog_unmount(void)
{
    if (!s_mounted) return;
    esp_vfs_fat_sdcard_unmount(SDLOG_MOUNT_POINT, s_card);
    s_card    = NULL;
    s_mounted = false;
    ESP_LOGI(TAG, "SD 卡已卸载");
    printf("[SD] SD 卡已拔出\r\n");

#if CONFIG_SDLOG_PWR_CTRL_LDO_INTERNAL_IO
    if (s_pwr_ctrl) {
        sd_pwr_ctrl_del_on_chip_ldo(s_pwr_ctrl);
        s_pwr_ctrl = NULL;
    }
#endif
}

bool sdlog_is_mounted(void)
{
    return s_mounted;
}

void sdlog_poll(void)
{
    if (s_mounted) {
        if (sdmmc_get_status(s_card) != ESP_OK) {
            sdlog_unmount();
            s_warned_absent = true; /* 拔出后标记，后续静默重试 */
        }
    } else {
        if (!s_warned_absent) {
            /* 首次尝试：若失败则发出一次警告并进入静默模式 */
            esp_err_t r = sdlog_mount();
            if (r != ESP_OK) {
                ESP_LOGW(TAG, "SD 卡未就绪 (0x%x)，后续静默重试", r);
                s_warned_absent = true;
            }
        } else {
            /* 静默重试，不产生任何日志 */
            sdlog_mount();
        }
    }
}

esp_err_t sdlog_mkdir(const char *dir_path)
{
    struct stat st;
    if (stat(dir_path, &st) == 0) return ESP_OK;
    if (mkdir(dir_path, 0775) != 0) {
        ESP_LOGE(TAG, "创建目录失败: %s", dir_path);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t sdlog_append(const char *path, const char *line)
{
    if (!s_mounted) return ESP_ERR_INVALID_STATE;
    FILE *f = fopen(path, "a");
    if (!f) {
        ESP_LOGE(TAG, "无法打开文件(追加): %s", path);
        return ESP_FAIL;
    }
    fprintf(f, "%s\n", line);
    fclose(f);
    return ESP_OK;
}

esp_err_t sdlog_write(const char *path, const char *data)
{
    if (!s_mounted) return ESP_ERR_INVALID_STATE;
    FILE *f = fopen(path, "w");
    if (!f) {
        ESP_LOGE(TAG, "无法打开文件(写): %s", path);
        return ESP_FAIL;
    }
    fprintf(f, "%s", data);
    fclose(f);
    return ESP_OK;
}

esp_err_t sdlog_read_line(const char *path, char *buf, size_t buf_size)
{
    if (!s_mounted) return ESP_ERR_INVALID_STATE;
    FILE *f = fopen(path, "r");
    if (!f) {
        ESP_LOGE(TAG, "无法打开文件(读): %s", path);
        return ESP_FAIL;
    }
    if (!fgets(buf, (int)buf_size, f)) {
        fclose(f);
        return ESP_FAIL;
    }
    fclose(f);
    char *nl = strchr(buf, '\n');
    if (nl) *nl = '\0';
    return ESP_OK;
}
