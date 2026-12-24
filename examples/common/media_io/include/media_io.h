// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "driver/gpio.h"
#include "esp_codec_dev.h"
#include "sdmmc_cmd.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MEDIA_POWER_AMP_IO GPIO_NUM_46
#define MEDIA_SPIFFS_MOUNT_POINT CONFIG_MEDIA_SPIFFS_MOUNT_POINT

extern sdmmc_card_t *media_sdcard;
esp_err_t media_sdcard_mount(void);
esp_err_t media_sdcard_unmount(void);
esp_err_t media_spiffs_mount(void);

esp_err_t media_audio_init_voice_24k(void);
esp_err_t media_audio_deinit(void);
esp_codec_dev_handle_t media_audio_codec_speaker_init(void);
esp_codec_dev_handle_t media_audio_codec_microphone_init(void);

#ifdef __cplusplus
}
#endif
