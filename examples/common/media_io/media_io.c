// SPDX-License-Identifier: Apache-2.0
// Audio and storage are not devices in the 2.06 board pack. Keep the original
// SDMMC, duplex I2S and mixed STD/TDM paths on the managed control bus.
#include "media_io.h"
#include "amoled_display.h"
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "driver/sdmmc_host.h"
#include "esp_check.h"
#include "esp_codec_dev_defaults.h"
#include "esp_spiffs.h"
#include "esp_vfs_fat.h"

static const char *TAG = "media";
sdmmc_card_t *media_sdcard;

#define MEDIA_SD_D0 GPIO_NUM_3
#define MEDIA_SD_CMD GPIO_NUM_1
#define MEDIA_SD_CLK GPIO_NUM_2
#define MEDIA_SD_MOUNT_POINT CONFIG_MEDIA_SD_MOUNT_POINT
#define MEDIA_I2S_SCLK GPIO_NUM_41
#define MEDIA_I2S_MCLK GPIO_NUM_16
#define MEDIA_I2S_LCLK GPIO_NUM_45
#define MEDIA_I2S_DOUT GPIO_NUM_40
#define MEDIA_I2S_DSIN GPIO_NUM_42
#define MEDIA_AUDIO_TDM_SLOT_COUNT 4U
#define MEDIA_AUDIO_ES7210_CONNECTED_MIC_MASK ((1U << 0) | (1U << 1) | (1U << 2))

typedef enum {
    MEDIA_AUDIO_MODE_NONE,
    MEDIA_AUDIO_MODE_STD_STD,
    MEDIA_AUDIO_MODE_TX_STD_RX_TDM,
} media_audio_mode_t;

static media_audio_mode_t audio_mode = MEDIA_AUDIO_MODE_NONE;
static i2s_chan_handle_t i2s_tx_chan = NULL;
static i2s_chan_handle_t i2s_rx_chan = NULL;
static const audio_codec_data_if_t *i2s_data_if = NULL; /* Codec data interface */

static esp_codec_dev_handle_t speaker_codec_dev = NULL;
static const audio_codec_gpio_if_t *speaker_gpio_if = NULL;
static const audio_codec_ctrl_if_t *speaker_ctrl_if = NULL;
static const audio_codec_if_t *speaker_codec_if = NULL;

static esp_codec_dev_handle_t microphone_codec_dev = NULL;
static const audio_codec_ctrl_if_t *microphone_ctrl_if = NULL;
static const audio_codec_if_t *microphone_codec_if = NULL;

#define MEDIA_ES7210_CODEC_ADDR ES7210_CODEC_DEFAULT_ADDR
#define MEDIA_I2S_GPIO_CFG      \
    {                           \
        .mclk = MEDIA_I2S_MCLK, \
        .bclk = MEDIA_I2S_SCLK, \
        .ws = MEDIA_I2S_LCLK,   \
        .dout = MEDIA_I2S_DOUT, \
        .din = MEDIA_I2S_DSIN,  \
        .invert_flags = {       \
            .mclk_inv = false,  \
            .bclk_inv = false,  \
            .ws_inv = false,    \
        },                      \
    }

#define MEDIA_I2S_DUPLEX_MONO_CFG(_sample_rate)                                                         \
    {                                                                                                   \
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(_sample_rate),                                            \
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),   \
        .gpio_cfg = MEDIA_I2S_GPIO_CFG,                                                                 \
    }

esp_err_t media_spiffs_mount(void)
{
    esp_vfs_spiffs_conf_t conf = {
        .base_path = CONFIG_MEDIA_SPIFFS_MOUNT_POINT,
        .partition_label = CONFIG_MEDIA_SPIFFS_PARTITION_LABEL,
        .max_files = CONFIG_MEDIA_SPIFFS_MAX_FILES,
#ifdef CONFIG_MEDIA_SPIFFS_FORMAT_ON_MOUNT_FAIL
        .format_if_mount_failed = true,
#else
        .format_if_mount_failed = false,
#endif
    };

    esp_err_t ret_val = esp_vfs_spiffs_register(&conf);

    ESP_RETURN_ON_ERROR(ret_val, TAG, "SPIFFS mount");

    size_t total = 0, used = 0;
    ret_val = esp_spiffs_info(conf.partition_label, &total, &used);
    if (ret_val != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to get SPIFFS partition information (%s)", esp_err_to_name(ret_val));
    }
    else
    {
        ESP_LOGI(TAG, "Partition size: total: %zu, used: %zu", total, used);
    }

    return ret_val;
}

esp_err_t media_sdcard_mount(void)
{
    const esp_vfs_fat_sdmmc_mount_config_t mount_config = {
#ifdef CONFIG_MEDIA_SD_FORMAT_ON_MOUNT_FAIL
        .format_if_mount_failed = true,
#else
        .format_if_mount_failed = false,
#endif
        .max_files = 5,
        .allocation_unit_size = 16 * 1024};

    const sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    const sdmmc_slot_config_t slot_config = {
        .clk = MEDIA_SD_CLK,
        .cmd = MEDIA_SD_CMD,
        .d0 = MEDIA_SD_D0,
        .d1 = GPIO_NUM_NC,
        .d2 = GPIO_NUM_NC,
        .d3 = GPIO_NUM_NC,
        .d4 = GPIO_NUM_NC,
        .d5 = GPIO_NUM_NC,
        .d6 = GPIO_NUM_NC,
        .d7 = GPIO_NUM_NC,
        .cd = SDMMC_SLOT_NO_CD,
        .wp = SDMMC_SLOT_NO_WP,
        .width = 1,
        .flags = 0,
    };

#if !CONFIG_FATFS_LONG_FILENAMES
    ESP_LOGW(TAG, "Warning: Long filenames on SD card are disabled in menuconfig!");
#endif

    return esp_vfs_fat_sdmmc_mount(MEDIA_SD_MOUNT_POINT, &host, &slot_config, &mount_config, &media_sdcard);
}

esp_err_t media_sdcard_unmount(void)
{
    return esp_vfs_fat_sdcard_unmount(MEDIA_SD_MOUNT_POINT, media_sdcard);
}

static void media_audio_update_result(esp_err_t *result, esp_err_t error)
{
    if (*result == ESP_OK && error != ESP_OK) {
        *result = error;
    }
}

static void media_audio_update_codec_result(esp_err_t *result, int codec_error)
{
    if (*result == ESP_OK && codec_error != ESP_CODEC_DEV_OK) {
        *result = ESP_FAIL;
    }
}

static bool media_audio_has_resources(void)
{
    return audio_mode != MEDIA_AUDIO_MODE_NONE || i2s_tx_chan != NULL ||
           i2s_rx_chan != NULL || i2s_data_if != NULL ||
           speaker_codec_dev != NULL || speaker_gpio_if != NULL ||
           speaker_ctrl_if != NULL || speaker_codec_if != NULL ||
           microphone_codec_dev != NULL || microphone_ctrl_if != NULL ||
           microphone_codec_if != NULL;
}

static esp_err_t media_audio_delete_speaker_codec(void)
{
    esp_err_t ret = ESP_OK;

    if (speaker_codec_dev != NULL) {
        media_audio_update_codec_result(&ret, esp_codec_dev_close(speaker_codec_dev));
        esp_codec_dev_delete(speaker_codec_dev);
        speaker_codec_dev = NULL;
    }
    if (speaker_codec_if != NULL) {
        media_audio_update_codec_result(&ret, audio_codec_delete_codec_if(speaker_codec_if));
        speaker_codec_if = NULL;
    }
    if (speaker_ctrl_if != NULL) {
        media_audio_update_codec_result(&ret, audio_codec_delete_ctrl_if(speaker_ctrl_if));
        speaker_ctrl_if = NULL;
    }
    if (speaker_gpio_if != NULL) {
        media_audio_update_codec_result(&ret, audio_codec_delete_gpio_if(speaker_gpio_if));
        speaker_gpio_if = NULL;
    }

    return ret;
}

static esp_err_t media_audio_delete_microphone_codec(void)
{
    esp_err_t ret = ESP_OK;

    if (microphone_codec_dev != NULL) {
        media_audio_update_codec_result(&ret, esp_codec_dev_close(microphone_codec_dev));
        esp_codec_dev_delete(microphone_codec_dev);
        microphone_codec_dev = NULL;
    }
    if (microphone_codec_if != NULL) {
        media_audio_update_codec_result(&ret, audio_codec_delete_codec_if(microphone_codec_if));
        microphone_codec_if = NULL;
    }
    if (microphone_ctrl_if != NULL) {
        media_audio_update_codec_result(&ret, audio_codec_delete_ctrl_if(microphone_ctrl_if));
        microphone_ctrl_if = NULL;
    }

    return ret;
}

static esp_err_t media_audio_delete_i2s_channel(i2s_chan_handle_t *channel)
{
    esp_err_t ret = ESP_OK;
    esp_err_t err;

    if (*channel == NULL) {
        return ESP_OK;
    }

    err = i2s_channel_disable(*channel);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ret = err;
    }
    media_audio_update_result(&ret, i2s_del_channel(*channel));
    *channel = NULL;

    return ret;
}

esp_err_t media_audio_deinit(void)
{
    esp_err_t ret = ESP_OK;

    media_audio_update_result(&ret, media_audio_delete_microphone_codec());
    media_audio_update_result(&ret, media_audio_delete_speaker_codec());
    if (i2s_data_if != NULL) {
        media_audio_update_codec_result(&ret, audio_codec_delete_data_if(i2s_data_if));
        i2s_data_if = NULL;
    }
    media_audio_update_result(&ret, media_audio_delete_i2s_channel(&i2s_rx_chan));
    media_audio_update_result(&ret, media_audio_delete_i2s_channel(&i2s_tx_chan));
    audio_mode = MEDIA_AUDIO_MODE_NONE;

    return ret;
}

static esp_err_t media_audio_init_channels(const i2s_std_config_t *tx_config,
                                         const i2s_std_config_t *rx_std_config,
                                         const i2s_tdm_config_t *rx_tdm_config,
                                         media_audio_mode_t mode)
{
    esp_err_t ret = ESP_OK;

    if (media_audio_has_resources()) {
        return ESP_ERR_INVALID_STATE;
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(CONFIG_MEDIA_I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ESP_GOTO_ON_ERROR(i2s_new_channel(&chan_cfg, &i2s_tx_chan, &i2s_rx_chan),
                      err, TAG, "I2S channel creation failed");
    ESP_GOTO_ON_ERROR(i2s_channel_init_std_mode(i2s_tx_chan, tx_config),
                      err, TAG, "I2S TX STD initialization failed");
    if (rx_tdm_config != NULL) {
        ESP_GOTO_ON_ERROR(i2s_channel_init_tdm_mode(i2s_rx_chan, rx_tdm_config),
                          err, TAG, "I2S RX TDM initialization failed");
    } else {
        ESP_GOTO_ON_ERROR(i2s_channel_init_std_mode(i2s_rx_chan, rx_std_config),
                          err, TAG, "I2S RX STD initialization failed");
    }
    ESP_GOTO_ON_ERROR(i2s_channel_enable(i2s_tx_chan), err, TAG, "I2S TX enabling failed");
    ESP_GOTO_ON_ERROR(i2s_channel_enable(i2s_rx_chan), err, TAG, "I2S RX enabling failed");

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = CONFIG_MEDIA_I2S_NUM,
        .rx_handle = i2s_rx_chan,
        .tx_handle = i2s_tx_chan,
    };
    i2s_data_if = audio_codec_new_i2s_data(&i2s_cfg);
    if (i2s_data_if == NULL) {
        ret = ESP_ERR_NO_MEM;
        goto err;
    }

    audio_mode = mode;
    return ESP_OK;

err:
    (void)media_audio_deinit();
    return ret;
}

static esp_err_t init_duplex_audio(void)
{
    if (audio_mode == MEDIA_AUDIO_MODE_STD_STD && i2s_tx_chan != NULL &&
        i2s_rx_chan != NULL && i2s_data_if != NULL) {
        return ESP_OK;
    }
    if (media_audio_has_resources()) {
        return ESP_ERR_INVALID_STATE;
    }

    const i2s_std_config_t default_config = MEDIA_I2S_DUPLEX_MONO_CFG(22050);
    return media_audio_init_channels(&default_config, &default_config, NULL, MEDIA_AUDIO_MODE_STD_STD);
}

static esp_err_t media_audio_init_tx_std_rx_tdm(const i2s_std_config_t *tx_config,
                                       const i2s_tdm_config_t *rx_config)
{
    if (media_audio_has_resources()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (tx_config == NULL || rx_config == NULL ||
        tx_config->clk_cfg.sample_rate_hz != rx_config->clk_cfg.sample_rate_hz) {
        return ESP_ERR_INVALID_ARG;
    }

    return media_audio_init_channels(tx_config, NULL, rx_config, MEDIA_AUDIO_MODE_TX_STD_RX_TDM);
}

esp_err_t media_audio_init_voice_24k(void)
{
    i2s_std_config_t tx_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(24000),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = MEDIA_I2S_GPIO_CFG,
    };
    i2s_tdm_config_t rx_config = {
        .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(24000),
        .slot_cfg = I2S_TDM_PHILIP_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO,
            I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3),
        .gpio_cfg = MEDIA_I2S_GPIO_CFG,
    };

    tx_config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    tx_config.gpio_cfg.din = I2S_GPIO_UNUSED;
    rx_config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    rx_config.clk_cfg.bclk_div = 8;
    rx_config.slot_cfg.total_slot = MEDIA_AUDIO_TDM_SLOT_COUNT;
    rx_config.gpio_cfg.dout = I2S_GPIO_UNUSED;

    return media_audio_init_tx_std_rx_tdm(&tx_config, &rx_config);
}

esp_codec_dev_handle_t media_audio_codec_speaker_init(void)
{
    if (speaker_codec_dev != NULL) {
        return speaker_codec_dev;
    }

    i2c_master_bus_handle_t i2c_handle = amoled_i2c_bus();
    if (i2s_data_if == NULL) {
        ESP_ERROR_CHECK(init_duplex_audio());
    }

    speaker_gpio_if = audio_codec_new_gpio();
    if (speaker_gpio_if == NULL) {
        goto err;
    }
    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = amoled_i2c_port(),
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_handle,
    };
    speaker_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (speaker_ctrl_if == NULL) {
        goto err;
    }

    esp_codec_dev_hw_gain_t gain = {
        .pa_voltage = 5.0,
        .codec_dac_voltage = 3.3,
    };
    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = speaker_ctrl_if,
        .gpio_if = speaker_gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = MEDIA_POWER_AMP_IO,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .digital_mic = false,
        .invert_mclk = false,
        .invert_sclk = false,
        .hw_gain = gain,
    };
    speaker_codec_if = es8311_codec_new(&es8311_cfg);
    if (speaker_codec_if == NULL) {
        goto err;
    }

    esp_codec_dev_cfg_t codec_dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = speaker_codec_if,
        .data_if = i2s_data_if,
    };
    speaker_codec_dev = esp_codec_dev_new(&codec_dev_cfg);
    if (speaker_codec_dev != NULL) {
        return speaker_codec_dev;
    }

err:
    (void)media_audio_delete_speaker_codec();
    return NULL;
}

esp_codec_dev_handle_t media_audio_codec_microphone_init(void)
{
    if (microphone_codec_dev != NULL) {
        return microphone_codec_dev;
    }

    i2c_master_bus_handle_t i2c_handle = amoled_i2c_bus();
    if (i2s_data_if == NULL) {
        ESP_ERROR_CHECK(init_duplex_audio());
    }

    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = amoled_i2c_port(),
        .addr = MEDIA_ES7210_CODEC_ADDR,
        .bus_handle = i2c_handle,
    };
    microphone_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (microphone_ctrl_if == NULL) {
        goto err;
    }
    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = microphone_ctrl_if,
        .mic_selected = audio_mode == MEDIA_AUDIO_MODE_TX_STD_RX_TDM ?
                        MEDIA_AUDIO_ES7210_CONNECTED_MIC_MASK : 0,
    };
    microphone_codec_if = es7210_codec_new(&es7210_cfg);
    if (microphone_codec_if == NULL) {
        goto err;
    }

    esp_codec_dev_cfg_t codec_dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = microphone_codec_if,
        .data_if = i2s_data_if,
    };
    microphone_codec_dev = esp_codec_dev_new(&codec_dev_cfg);
    if (microphone_codec_dev != NULL) {
        return microphone_codec_dev;
    }

err:
    (void)media_audio_delete_microphone_codec();
    return NULL;
}
