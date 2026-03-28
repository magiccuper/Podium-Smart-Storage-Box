/*
 * SPDX-FileCopyrightText: 2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief SD 卡引脚配置结构体
 *
 * 用于传递引脚名称、引脚编号以及可选的 ADC 通道信息，
 * 供引脚连接检测函数使用。
 */
typedef struct {
    const char** names;       // 引脚名称数组，如 "CLK"、"CMD"、"D0" 等
    const int* pins;          // 对应的 GPIO 引脚编号数组
#if CONFIG_EXAMPLE_ENABLE_ADC_FEATURE
    const int *adc_channels;  // 对应的 ADC 通道数组（启用 ADC 功能时使用）
#endif
} pin_configuration_t;

/**
 * @brief 检测 SD 卡引脚连接状态及上拉强度
 *
 * 该函数通过拉低/释放各引脚并测量恢复时间来评估上拉电阻强度，
 * 若启用 ADC 功能，还会测量各引脚电压及引脚间串扰情况。
 *
 * @param config    引脚配置结构体指针
 * @param pin_count 需要检测的引脚数量
 */
void check_sd_card_pins(pin_configuration_t *config, const int pin_count);

#ifdef __cplusplus
}
#endif
