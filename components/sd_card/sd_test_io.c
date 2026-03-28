/*
 * SPDX-FileCopyrightText: 2023-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */
#include <stdio.h>
#include <inttypes.h>
#include <unistd.h>
#include "esp_adc/adc_oneshot.h" // ADC 单次采样驱动
#include "driver/gpio.h"         // GPIO 驱动
#include "esp_cpu.h"             // CPU 周期计数器
#include "esp_log.h"             // 日志输出
#include "sd_test_io.h"

// 日志标签
const static char *TAG = "SD_TEST";

// ADC 衰减配置：12dB 衰减，量程约 0~3.1V
#define ADC_ATTEN_DB              ADC_ATTEN_DB_12

// 将引脚编号转换为 GPIO 位掩码的宏
#define GPIO_INPUT_PIN_SEL(pin)   (1ULL<<pin)

#if CONFIG_EXAMPLE_ENABLE_ADC_FEATURE

/**
 * @brief 初始化 ADC 校准方案
 *
 * 根据芯片支持的校准方案（曲线拟合或线性拟合）进行初始化。
 *
 * @param unit       ADC 单元编号
 * @param channel    ADC 通道编号
 * @param atten      ADC 衰减配置
 * @param out_handle 输出的校准句柄
 * @return true 校准初始化成功，false 校准不可用
 */
static bool adc_calibration_init(adc_unit_t unit, adc_channel_t channel, adc_atten_t atten, adc_cali_handle_t *out_handle)
{
    adc_cali_handle_t handle = NULL;
    esp_err_t ret = ESP_FAIL;
    bool calibrated = false;

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    // 尝试使用曲线拟合校准方案
    if (!calibrated) {
        adc_cali_curve_fitting_config_t cali_config = {
            .unit_id  = unit,
            .chan     = channel,
            .atten    = atten,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ret = adc_cali_create_scheme_curve_fitting(&cali_config, &handle);
        if (ret == ESP_OK) {
            calibrated = true;
        }
    }
#endif // ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED

#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    // 尝试使用线性拟合校准方案
    if (!calibrated) {
        adc_cali_line_fitting_config_t cali_config = {
            .unit_id  = unit,
            .atten    = atten,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ret = adc_cali_create_scheme_line_fitting(&cali_config, &handle);
        if (ret == ESP_OK) {
            calibrated = true;
        }
    }
#endif // ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED

    *out_handle = handle;
    if (ret != ESP_OK) {
        if (ret == ESP_ERR_NOT_SUPPORTED || !calibrated) {
            // eFuse 未烧录校准数据，跳过软件校准
            ESP_LOGW(TAG, "eFuse not burnt, skip software calibration");
        } else {
            ESP_LOGE(TAG, "Invalid arg or no memory");
        }
    }

    return calibrated;
}

/**
 * @brief 释放 ADC 校准句柄
 *
 * @param handle 要释放的 ADC 校准句柄
 */
static void example_adc_calibration_deinit(adc_cali_handle_t handle)
{
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    ESP_ERROR_CHECK(adc_cali_delete_scheme_curve_fitting(handle));
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    ESP_ERROR_CHECK(adc_cali_delete_scheme_line_fitting(handle));
#endif
}

/**
 * @brief 读取指定 ADC 通道的引脚电压
 *
 * @param i               ADC 通道编号
 * @param adc_handle      ADC 单元句柄
 * @param do_calibration  是否使用校准转换
 * @param adc_cali_handle ADC 校准句柄
 * @return float 引脚电压值（单位：V）
 */
static float get_pin_voltage(int i, adc_oneshot_unit_handle_t adc_handle, bool do_calibration, adc_cali_handle_t adc_cali_handle)
{
    int voltage = 0;
    int val;
    adc_oneshot_chan_cfg_t config = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten    = ADC_ATTEN_DB,
    };
    // 配置 ADC 通道参数
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_handle, i, &config));

    // 读取 ADC 原始值
    ESP_ERROR_CHECK(adc_oneshot_read(adc_handle, i, &val));
    if (do_calibration) {
        // 将原始值转换为毫伏电压
        ESP_ERROR_CHECK(adc_cali_raw_to_voltage(adc_cali_handle, val, &voltage));
    }

    return (float)voltage / 1000; // 转换为伏特
}
#endif // CONFIG_EXAMPLE_ENABLE_ADC_FEATURE

/**
 * @brief 等待引脚电平变为目标值，并返回等待所用的 CPU 周期数
 *
 * 通过轮询 GPIO 电平，测量引脚从低电平恢复到高电平所需的时间（以 CPU 周期计）。
 *
 * @param i       GPIO 引脚编号
 * @param level   目标电平（0 或 1）
 * @param timeout 超时周期数
 * @return uint32_t 实际等待的 CPU 周期数
 */
static uint32_t get_cycles_until_pin_level(int i, int level, int timeout)
{
    uint32_t start = esp_cpu_get_cycle_count();
    // 轮询直到引脚达到目标电平或超时
    while (gpio_get_level(i) == !level && esp_cpu_get_cycle_count() - start < timeout) {
        ;
    }
    uint32_t end = esp_cpu_get_cycle_count();
    return end - start;
}

/**
 * @brief 检测 SD 卡引脚连接状态及上拉电阻强度
 *
 * 依次执行以下测试：
 * 1. 无上拉时各引脚恢复时间测试
 * 2. 启用内部弱上拉后各引脚恢复时间测试
 * 3. （若启用 ADC）各引脚电压测量
 * 4. （若启用 ADC）启用内部弱上拉后各引脚电压测量
 * 5. （若启用 ADC）引脚间串扰测试
 * 6. （若启用 ADC）启用内部弱上拉后引脚间串扰测试
 *
 * @param config    引脚配置结构体指针（包含引脚名称、编号及 ADC 通道）
 * @param pin_count 需要检测的引脚数量
 */
void check_sd_card_pins(pin_configuration_t *config, const int pin_count)
{
    ESP_LOGI(TAG, "Testing SD pin connections and pullup strength");

    // 将所有引脚配置为开漏输入输出模式，禁用内部上下拉
    gpio_config_t io_conf = {};
    for (int i = 0; i < pin_count; ++i) {
        io_conf.intr_type    = GPIO_INTR_DISABLE;
        io_conf.mode         = GPIO_MODE_INPUT_OUTPUT_OD;
        io_conf.pin_bit_mask = GPIO_INPUT_PIN_SEL(config->pins[i]);
        io_conf.pull_down_en = 0;
        io_conf.pull_up_en   = 0;
        gpio_config(&io_conf);
    }

    // ---- 测试1：无上拉时各引脚恢复时间 ----
    printf("\n**** PIN recovery time ****\n\n");

    for (int i = 0; i < pin_count; ++i) {
        gpio_set_direction(config->pins[i], GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_set_level(config->pins[i], 0);  // 拉低引脚
        usleep(100);                          // 等待 100us
        gpio_set_level(config->pins[i], 1);  // 释放引脚（高阻）
        // 测量引脚恢复到高电平所需的 CPU 周期数
        uint32_t cycles = get_cycles_until_pin_level(config->pins[i], 1, 10000);
        printf("PIN %2d %3s  %"PRIu32" cycles\n", config->pins[i], config->names[i], cycles);
    }

    // ---- 测试2：启用内部弱上拉后各引脚恢复时间 ----
    printf("\n**** PIN recovery time with weak pullup ****\n\n");

    for (int i = 0; i < pin_count; ++i) {
        gpio_set_direction(config->pins[i], GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_pullup_en(config->pins[i]);      // 启用内部上拉
        gpio_set_level(config->pins[i], 0);  // 拉低引脚
        usleep(100);
        gpio_set_level(config->pins[i], 1);  // 释放引脚
        uint32_t cycles = get_cycles_until_pin_level(config->pins[i], 1, 10000);
        printf("PIN %2d %3s  %"PRIu32" cycles\n", config->pins[i], config->names[i], cycles);
        gpio_pullup_dis(config->pins[i]);     // 禁用内部上拉
    }

#if CONFIG_EXAMPLE_ENABLE_ADC_FEATURE

    // 初始化 ADC 单元
    adc_oneshot_unit_handle_t adc_handle;
    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = CONFIG_EXAMPLE_ADC_UNIT,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config, &adc_handle));

    // 为每个引脚分配 ADC 校准句柄和校准标志
    adc_cali_handle_t *adc_cali_handle = (adc_cali_handle_t *)malloc(sizeof(adc_cali_handle_t) * pin_count);
    bool *do_calibration = (bool *)malloc(sizeof(bool) * pin_count);

    for (int i = 0; i < pin_count; i++) {
        do_calibration[i] = adc_calibration_init(CONFIG_EXAMPLE_ADC_UNIT, i, ADC_ATTEN_DB, &adc_cali_handle[i]);
    }

    // ---- 测试3：各引脚电压测量 ----
    printf("\n**** PIN voltage levels ****\n\n");

    for (int i = 0; i < pin_count; ++i) {
        float voltage = get_pin_voltage(config->adc_channels[i], adc_handle, do_calibration[i], adc_cali_handle[i]);
        printf("PIN %2d %3s  %.1fV\n", config->pins[i], config->names[i], voltage);
    }

    // ---- 测试4：启用内部弱上拉后各引脚电压测量 ----
    printf("\n**** PIN voltage levels with weak pullup ****\n\n");

    for (int i = 0; i < pin_count; ++i) {
        gpio_pullup_en(config->pins[i]); // 启用内部上拉
        usleep(100);
        float voltage = get_pin_voltage(config->adc_channels[i], adc_handle, do_calibration[i], adc_cali_handle[i]);
        printf("PIN %2d %3s  %.1fV\n", config->pins[i], config->names[i], voltage);
        gpio_pullup_dis(config->pins[i]); // 禁用内部上拉
    }

    // ---- 测试5：引脚间串扰测试（无上拉）----
    // 依次将每个引脚拉低，测量其他引脚的电压变化
    printf("\n**** PIN cross-talk ****\n\n");

    // 打印表头
    printf("              ");
    for (int i = 0; i < pin_count; ++i) {
        printf("%3s   ", config->names[i]);
    }
    printf("\n");

    for (int i = 0; i < pin_count; ++i) {
        gpio_set_direction(config->pins[i], GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_set_level(config->pins[i], 0); // 将当前引脚拉低
        printf("PIN %2d %3s    ", config->pins[i], config->names[i]);
        for (int j = 0; j < pin_count; ++j) {
            if (j == i) {
                printf(" --   "); // 跳过自身
                continue;
            }
            usleep(100);
            float voltage = get_pin_voltage(config->adc_channels[j], adc_handle, do_calibration[i], adc_cali_handle[i]);
            printf("%1.1fV  ", voltage);
        }
        printf("\n");
        gpio_set_direction(config->pins[i], GPIO_MODE_INPUT); // 恢复为输入模式
    }

    // ---- 测试6：引脚间串扰测试（启用内部弱上拉）----
    printf("\n**** PIN cross-talk with weak pullup ****\n\n");

    // 打印表头
    printf("              ");
    for (int i = 0; i < pin_count; ++i) {
        printf("%3s   ", config->names[i]);
    }
    printf("\n");

    for (int i = 0; i < pin_count; ++i) {
        gpio_set_direction(config->pins[i], GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_set_level(config->pins[i], 0); // 将当前引脚拉低
        printf("PIN %2d %3s    ", config->pins[i], config->names[i]);
        for (int j = 0; j < pin_count; ++j) {
            if (j == i) {
                printf(" --   "); // 跳过自身
                continue;
            }
            gpio_pullup_en(config->pins[j]); // 对被测引脚启用内部上拉
            usleep(100);
            float voltage = get_pin_voltage(config->adc_channels[j], adc_handle, do_calibration[i], adc_cali_handle[i]);
            printf("%1.1fV  ", voltage);
            gpio_pullup_dis(config->pins[j]); // 禁用内部上拉
        }
        printf("\n");
        gpio_set_direction(config->pins[i], GPIO_MODE_INPUT); // 恢复为输入模式
    }

    // 释放所有 ADC 校准句柄
    for (int i = 0; i < pin_count; ++i) {
        if (do_calibration[i]) {
            example_adc_calibration_deinit(adc_cali_handle[i]);
        }
    }
#endif // CONFIG_EXAMPLE_ENABLE_ADC_FEATURE
}
