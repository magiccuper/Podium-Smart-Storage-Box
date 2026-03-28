#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "RFIC.h"
#include "sdlog.h"

static const char *TAG = "main";

#define LOG_DIR   SDLOG_MOUNT_POINT "/log"
#define LOG_FILE  LOG_DIR "/log"

/* 需要匹配的扇区号和期望数据，按实际情况修改 */
#define CHECK_SECTOR   1
#define EXPECTED_DATA  "12345678"

/* ------------------------------------------------------------------ */
/* 处理一次 IC 卡靠近事件                                               */
/* ------------------------------------------------------------------ */
static void handle_card_detected(void)
{
    ESP_LOGI(TAG, "检测到 IC 卡靠近");
    printf("[RFIC] 检测到 IC 卡靠近\r\n");

    /* 查询卡号及注册状态 */
    char card_id[RFIC_CARD_ID_LEN] = {0};
    bool registered = false;
    if (rfic_query_card(card_id, &registered)) {
        ESP_LOGI(TAG, "卡号: %s  注册状态: %s",
                 card_id, registered ? "已注册" : "未注册");
        printf("[RFIC] 卡号: %s  注册状态: %s\r\n",
               card_id, registered ? "已注册" : "未注册");
    } else {
        ESP_LOGW(TAG, "查询卡号失败");
        printf("[RFIC] 查询卡号失败\r\n");
    }

    /* 查询扇区，验证是否为目标卡 */
    char sec_data[16] = {0};
    bool is_target    = false;
    if (rfic_read_sector(CHECK_SECTOR, sec_data)) {
        ESP_LOGI(TAG, "扇区 %d 数据: %s", CHECK_SECTOR, sec_data);
        printf("[RFIC] 扇区 %d 数据: %s\r\n", CHECK_SECTOR, sec_data);

        if (strcmp(sec_data, EXPECTED_DATA) == 0) {
            is_target = true;
            ESP_LOGI(TAG, "验证通过：目标 IC 卡");
            printf("[RFIC] 验证通过：目标 IC 卡\r\n");
        } else {
            ESP_LOGW(TAG, "验证失败：非目标 IC 卡（期望 %s，实际 %s）",
                     EXPECTED_DATA, sec_data);
            printf("[RFIC] 验证失败：非目标 IC 卡\r\n");
        }
    } else {
        ESP_LOGW(TAG, "读取扇区 %d 失败", CHECK_SECTOR);
        printf("[RFIC] 读取扇区 %d 失败\r\n", CHECK_SECTOR);
    }

    /* 写入 SD 卡日志（SD 未挂载时 sdlog_append 会静默失败） */
    char log_line[128];
    snprintf(log_line, sizeof(log_line),
             "card=%s reg=%s sec%d=%s target=%s",
             card_id[0] ? card_id : "unknown",
             registered ? "yes" : "no",
             CHECK_SECTOR,
             sec_data[0] ? sec_data : "N/A",
             is_target ? "yes" : "no");

    if (sdlog_is_mounted()) {
        sdlog_append(LOG_FILE, log_line);
        ESP_LOGI(TAG, "已写入日志: %s", log_line);
    } else {
        ESP_LOGW(TAG, "SD 卡未挂载，日志未写入");
    }
}

/* ------------------------------------------------------------------ */
/* app_main                                                             */
/* ------------------------------------------------------------------ */
void app_main(void)
{
    /* 初始化 RFIC */
    rfic_init();
    ESP_LOGI(TAG, "RFIC 初始化完成");

    /* 首次尝试挂载 SD 卡，并创建日志目录 */
    if (sdlog_mount() == ESP_OK) {
        sdlog_mkdir(LOG_DIR);
    }

    bool last_ic_present = false;

    while (1) {
        /* ---- SD 卡热插拔检测 ---- */
        bool was_mounted = sdlog_is_mounted();
        sdlog_poll();
        /* 若刚挂载成功，确保日志目录存在 */
        if (!was_mounted && sdlog_is_mounted()) {
            sdlog_mkdir(LOG_DIR);
        }

        /* ---- IC 卡检测 ---- */
        bool ic_present = rfic_card_present();
        if (ic_present && !last_ic_present) {
            handle_card_detected();
        }
        last_ic_present = ic_present;

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
