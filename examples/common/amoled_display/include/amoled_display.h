// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "driver/i2c_master.h"
#include "esp_lvgl_port.h"

#ifdef __cplusplus
extern "C" {
#endif

// The UI uses these dimensions in constant expressions. Check them at startup.
#define AMOLED_WIDTH 410
#define AMOLED_HEIGHT 502

i2c_master_bus_handle_t amoled_i2c_bus(void);
i2c_port_num_t amoled_i2c_port(void);
lv_display_t *amoled_start(const lvgl_port_cfg_t *port, bool factory);
esp_err_t amoled_set_brightness(int percent);
int amoled_get_brightness(void);

#ifdef __cplusplus
}
#endif
