/**
 ******************************************************************************
 * @file        rfic.h
 * @version     V1.0
 * @brief       RFIC2 串口读卡模块驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-P4 开发板
 ******************************************************************************
 */

#ifndef __RFIC_H
#define __RFIC_H

#include <stdbool.h>
#include "driver/uart.h"
#include "driver/gpio.h"

/* 引脚和串口定义 */
#define RFIC_UART_NUM      UART_NUM_2
#define RFIC_TX_GPIO_PIN   GPIO_NUM_17     /* ESP32 TX -> RFIC RXD */
#define RFIC_RX_GPIO_PIN   GPIO_NUM_16     /* ESP32 RX <- RFIC TXD */
#define RFIC_OUT_GPIO_PIN  GPIO_NUM_4      /* RFIC OUT: 已注册卡靠近时高电平 */
#define RFIC_BAUD_RATE     9600

/* 缓冲区定义 */
#define RFIC_RX_BUF_SIZE   512             /* 串口接收缓冲区大小(字节) */

/* 卡号相关定义 */
#define RFIC_MAX_CARDS     16              /* 最多存储卡数量 */
#define RFIC_CARD_ID_LEN   16             /* 卡号字符串最大长度 */

/* 输出模式定义 */
#define RFIC_MODE_REALTIME 0              /* 实时模式 */
#define RFIC_MODE_LATCH    1              /* 自锁模式 */
#define RFIC_MODE_PULSE5S  2              /* 点动5秒 */
#define RFIC_MODE_PULSE10S 3              /* 点动10秒 */

/* 函数声明 */

/* 初始化 */
void rfic_init(void);

/* OUT 引脚检测：已注册卡靠近返回 true */
bool rfic_card_present(void);

/* 1.1 AT 测试，模块在线返回 true */
bool rfic_test(void);

/* 1.2 查询固件版本，ver_out 建议 >=32 字节 */
bool rfic_get_version(char *ver_out);

/* 1.3 恢复出厂设置 */
bool rfic_restore(void);

/* 1.4 查询当前卡（card_id_out 建议 >=RFIC_CARD_ID_LEN，registered 输出注册状态） */
bool rfic_query_card(char *card_id_out, bool *registered);

/* 1.4 注册当前卡：0=成功 1=卡满 2=重复 -1=失败 */
int rfic_register_card(void);

/* 1.5 查询全部卡，ids 为二维数组，count 输出实际卡数 */
bool rfic_get_all_cards(char ids[][RFIC_CARD_ID_LEN], int *count);

/* 1.6 删除当前卡：0=成功 1=无卡 2=未注册 -1=失败 */
int rfic_delete_current_card(void);

/* 1.7 删除指定卡：0=成功 1=无卡 2=未注册 -1=失败 */
int rfic_delete_card(const char *card_id);

/* 1.8 设置波特率（4800/9600/19200/57600/115200，重启生效） */
bool rfic_set_baud(int baud);

/* 1.9 设置输出模式（0~3，见 RFIC_MODE_xxx 定义） */
bool rfic_set_mode(int mode);

/* 1.10 擦除当前卡块数据 */
bool rfic_erase_card(void);

/* 1.11 查询扇区数据（sec_num: 1~16，data_out 建议 >=10 字节） */
bool rfic_read_sector(int sec_num, char *data_out);

/* 1.11 写入扇区数据（sec_num: 1~16，data: 最多8位数字字符串） */
bool rfic_write_sector(int sec_num, const char *data);

#endif /* __RFIC_H */
