/**
 ******************************************************************************
 * @file        rfic.c
 * @version     V1.0
 * @brief       RFIC2 串口读卡模块驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-P4 开发板
 ******************************************************************************
 */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "rfic.h"

#define TAG         "RFIC"
#define BUF_SIZE    512
#define TIMEOUT_MS  500

/* ------------------------------------------------------------------ */
/* 内部：发送指令并读取响应                                             */
/* ------------------------------------------------------------------ */
static int send_cmd(const char *cmd, char *resp, int resp_len)
{
    uart_flush_input(RFIC_UART_NUM);

    char tx[80];
    snprintf(tx, sizeof(tx), "%s\r\n", cmd);
    uart_write_bytes(RFIC_UART_NUM, tx, strlen(tx));

    int n = uart_read_bytes(RFIC_UART_NUM, (uint8_t *)resp,
                            resp_len - 1, pdMS_TO_TICKS(TIMEOUT_MS));
    resp[n > 0 ? n : 0] = '\0';
    return n;
}

/* ------------------------------------------------------------------ */
/* 初始化                                                               */
/* ------------------------------------------------------------------ */
void rfic_init(void)
{
    /* UART 配置 */
    uart_config_t rfic_config = {0};
    rfic_config.baud_rate  = RFIC_BAUD_RATE;               /* 设置波特率 */
    rfic_config.data_bits  = UART_DATA_8_BITS;              /* 数据位 */
    rfic_config.parity     = UART_PARITY_DISABLE;           /* 无奇偶校验位 */
    rfic_config.stop_bits  = UART_STOP_BITS_1;              /* 一位停止位 */
    rfic_config.flow_ctrl  = UART_HW_FLOWCTRL_DISABLE;      /* 无硬件流控 */
    rfic_config.source_clk = UART_SCLK_DEFAULT;             /* 选择时钟源 */

    ESP_ERROR_CHECK(uart_param_config(RFIC_UART_NUM, &rfic_config));    /* UART配置 */

    /* 设置管脚 */
    ESP_ERROR_CHECK(uart_set_pin(RFIC_UART_NUM, RFIC_TX_GPIO_PIN, RFIC_RX_GPIO_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    /* 安装串口驱动 */
    ESP_ERROR_CHECK(uart_driver_install(RFIC_UART_NUM, RFIC_RX_BUF_SIZE, RFIC_RX_BUF_SIZE, 0, NULL, 0));

    /* OUT 引脚配置 */
    gpio_config_t io_conf = {0};
    io_conf.pin_bit_mask = (1ULL << RFIC_OUT_GPIO_PIN);     /* 选择引脚 */
    io_conf.mode         = GPIO_MODE_INPUT;                  /* 输入模式 */
    io_conf.pull_up_en   = GPIO_PULLUP_DISABLE;              /* 禁用上拉 */
    io_conf.pull_down_en = GPIO_PULLDOWN_ENABLE;             /* 使能下拉，防止悬空误触发 */
    io_conf.intr_type    = GPIO_INTR_DISABLE;                /* 禁用中断 */
    ESP_ERROR_CHECK(gpio_config(&io_conf));

    ESP_LOGI(TAG, "RFIC 初始化完成");
}

/* ------------------------------------------------------------------ */
/* OUT 引脚检测                                                         */
/* ------------------------------------------------------------------ */
bool rfic_card_present(void)
{
    return gpio_get_level(RFIC_OUT_GPIO_PIN) == 1;
}

/* ------------------------------------------------------------------ */
/* 1.1 AT 测试                                                          */
/* ------------------------------------------------------------------ */
bool rfic_test(void)
{
    char resp[BUF_SIZE];
    send_cmd("AT", resp, sizeof(resp));
    return strstr(resp, "OK") != NULL;
}

/* ------------------------------------------------------------------ */
/* 1.2 查询固件版本                                                     */
/* ------------------------------------------------------------------ */
bool rfic_get_version(char *ver_out)
{
    char resp[BUF_SIZE];
    send_cmd("AT+GMR", resp, sizeof(resp));

    /* 响应示例：\r\nAT_Ver1.x.x\r\n */
    char *p = strstr(resp, "AT_Ver");
    if (!p) return false;

    int i = 0;
    while (p[i] && p[i] != '\r' && p[i] != '\n') {
        ver_out[i] = p[i];
        i++;
    }
    ver_out[i] = '\0';
    return true;
}

/* ------------------------------------------------------------------ */
/* 1.3 恢复出厂                                                         */
/* ------------------------------------------------------------------ */
bool rfic_restore(void)
{
    char resp[BUF_SIZE];
    send_cmd("AT+RESTORE", resp, sizeof(resp));
    return strstr(resp, "OK") != NULL;
}

/* ------------------------------------------------------------------ */
/* 1.4 查询/注册当前卡                                                  */
/* ------------------------------------------------------------------ */
bool rfic_query_card(char *card_id_out, bool *registered)
{
    char resp[BUF_SIZE];
    send_cmd("AT+CAR?", resp, sizeof(resp));

    char *p = strstr(resp, "FT+CAROK:");
    if (p) {
        *registered = true;
        p += strlen("FT+CAROK:");
    } else {
        p = strstr(resp, "FT+CARNO:");
        if (!p) return false;
        *registered = false;
        p += strlen("FT+CARNO:");
    }

    int i = 0;
    while (p[i] && p[i] != '\r' && p[i] != '\n' && i < RFIC_CARD_ID_LEN - 1) {
        card_id_out[i] = p[i];
        i++;
    }
    card_id_out[i] = '\0';
    return true;
}

int rfic_register_card(void)
{
    char resp[BUF_SIZE];
    send_cmd("AT+CAR=REG", resp, sizeof(resp));

    if (strstr(resp, "OK"))     return 0;
    if (strstr(resp, "FULL"))   return 1;
    if (strstr(resp, "REPEAT")) return 2;
    return -1;
}

/* ------------------------------------------------------------------ */
/* 1.5 查询全部卡                                                       */
/* ------------------------------------------------------------------ */
bool rfic_get_all_cards(char ids[][RFIC_CARD_ID_LEN], int *count)
{
    char resp[BUF_SIZE];
    int n = send_cmd("AT+ALLCAR?", resp, sizeof(resp));
    if (n <= 0) return false;

    *count = 0;
    char *ptr = resp;
    while (*count < RFIC_MAX_CARDS) {
        char *p = strstr(ptr, "FT+CAR");
        if (!p) break;
        p = strchr(p, ':');
        if (!p) break;
        p++;  /* 跳过 ':' */

        int i = 0;
        while (p[i] && p[i] != '\r' && p[i] != '\n' && i < RFIC_CARD_ID_LEN - 1) {
            ids[*count][i] = p[i];
            i++;
        }
        ids[*count][i] = '\0';
        (*count)++;
        ptr = p + i;
    }
    return *count > 0;
}

/* ------------------------------------------------------------------ */
/* 1.6 删除当前卡                                                       */
/* ------------------------------------------------------------------ */
int rfic_delete_current_card(void)
{
    char resp[BUF_SIZE];
    send_cmd("AT+DELETE", resp, sizeof(resp));

    if (strstr(resp, "NOREG")) return 2;
    if (strstr(resp, "NO"))    return 1;
    if (strstr(resp, "OK"))    return 0;
    return -1;
}

/* ------------------------------------------------------------------ */
/* 1.7 删除指定卡                                                       */
/* ------------------------------------------------------------------ */
int rfic_delete_card(const char *card_id)
{
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "AT+DELCAR=%s", card_id);

    char resp[BUF_SIZE];
    send_cmd(cmd, resp, sizeof(resp));

    if (strstr(resp, "NOREG")) return 2;
    if (strstr(resp, "NO"))    return 1;
    if (strstr(resp, "OK"))    return 0;
    return -1;
}

/* ------------------------------------------------------------------ */
/* 1.8 设置波特率                                                       */
/* ------------------------------------------------------------------ */
bool rfic_set_baud(int baud)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+BAUD=%d", baud);

    char resp[BUF_SIZE];
    send_cmd(cmd, resp, sizeof(resp));
    return strstr(resp, "OK") != NULL;
}

/* ------------------------------------------------------------------ */
/* 1.9 设置输出模式                                                     */
/* ------------------------------------------------------------------ */
bool rfic_set_mode(int mode)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+MODE=%d", mode);

    char resp[BUF_SIZE];
    send_cmd(cmd, resp, sizeof(resp));
    return strstr(resp, "OK") != NULL;
}

/* ------------------------------------------------------------------ */
/* 1.10 擦除当前卡块数据                                                */
/* ------------------------------------------------------------------ */
bool rfic_erase_card(void)
{
    char resp[BUF_SIZE];
    send_cmd("AT+CARERASE", resp, sizeof(resp));
    return strstr(resp, "OK") != NULL;
}

/* ------------------------------------------------------------------ */
/* 1.11 查询扇区                                                        */
/* ------------------------------------------------------------------ */
bool rfic_read_sector(int sec_num, char *data_out)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+READSEC%d?", sec_num);

    char resp[BUF_SIZE];
    int n = send_cmd(cmd, resp, sizeof(resp));
    if (n <= 0) return false;

    char prefix[32];
    snprintf(prefix, sizeof(prefix), "FT+READSEC%d:", sec_num);

    char *p = strstr(resp, prefix);
    if (!p) return false;

    p += strlen(prefix);
    int i = 0;
    while (p[i] && p[i] != '\r' && p[i] != '\n' && i < 8) {
        data_out[i] = p[i];
        i++;
    }
    data_out[i] = '\0';
    return true;
}

/* ------------------------------------------------------------------ */
/* 1.11 写入扇区                                                        */
/* ------------------------------------------------------------------ */
bool rfic_write_sector(int sec_num, const char *data)
{
    char cmd[48];
    snprintf(cmd, sizeof(cmd), "AT+READSEC%d=%s", sec_num, data);

    char resp[BUF_SIZE];
    send_cmd(cmd, resp, sizeof(resp));
    return strstr(resp, "OK") != NULL;
}
