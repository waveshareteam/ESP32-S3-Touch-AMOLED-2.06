// SPDX-License-Identifier: Apache-2.0
#include <stdlib.h>
#include "amoled_display.h"
#include "dev_display_lcd.h"
#include "dev_lcd_touch.h"
#include "esp_board_manager.h"
#include "esp_board_periph.h"
#include "esp_board_device.h"
#include "esp_check.h"
#include "periph_spi.h"
#include "waveshare_amoled_2_06_display.h"
#include "waveshare_amoled_2_06_touch.h"

static const char *TAG = "amoled";
static dev_display_lcd_handles_t *lcd;
static i2c_master_bus_handle_t bus;
static i2c_port_num_t bus_port;
static uint8_t brightness;
static bool factory_mode;

// Video playback opens the codecs before it starts LVGL. Both paths use the
// same Board Manager bus, with the original external pull-ups and ISR settings.
i2c_master_bus_handle_t amoled_i2c_bus(void)
{
    if (!bus) {
        const i2c_master_bus_config_t *defaults;
        ESP_ERROR_CHECK(esp_board_manager_get_periph_config("i2c_master", (void **)&defaults));
        i2c_master_bus_config_t cfg = *defaults;
        bus_port = cfg.i2c_port;
        cfg.flags.enable_internal_pullup = false;
        cfg.intr_priority = 0;
        cfg.glitch_ignore_cnt = 0;
        ESP_ERROR_CHECK(esp_board_periph_override_config("i2c_master", &cfg, sizeof(cfg)));
        ESP_ERROR_CHECK(esp_board_periph_ref_handle("i2c_master", (void **)&bus));
    }
    return bus;
}

i2c_port_num_t amoled_i2c_port(void)
{
    amoled_i2c_bus();
    return bus_port;
}

esp_err_t amoled_set_brightness(int percent)
{
    if (!lcd) {
        return ESP_ERR_INVALID_STATE;
    }
    if (percent < 0 || percent > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t value = percent * 255 / 100;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(lcd->io_handle, 0x02005100, &value, 1),
                        TAG, "Brightness");
    brightness = value;
    return ESP_OK;
}

int amoled_get_brightness(void)
{
    return lcd ? brightness * 100 / 255 : -1;
}

// Use the selected panel settings without issuing the generic mirror/swap
// operations. SH8601 does not implement swap_xy, even for a zero rotation.
static int init_panel(void *cfg, int size, void **out)
{
    if (!cfg || size != sizeof(dev_display_lcd_config_t) || !out) {
        return -1;
    }
    const dev_display_lcd_config_t *display = cfg;
    const dev_display_lcd_spi_sub_config_t *spi = &display->sub_cfg.spi;
    // Factory draws its first frame before enabling emission. Omit only the
    // last full-brightness write in the pinned board pack sequence.
    const size_t count = sizeof(waveshare_amoled_2_06_init_cmds) / sizeof(sh8601_lcd_init_cmd_t);
    if (waveshare_amoled_2_06_init_cmds[count - 1].cmd != 0x51) {
        return -1;
    }
    sh8601_vendor_config_t vendor = {
        .init_cmds = waveshare_amoled_2_06_init_cmds,
        .init_cmds_size = factory_mode ? count - 1 : count,
        .flags.use_qspi_interface = 1,
    };
    esp_lcd_panel_dev_config_t panel = spi->panel_config;
    panel.vendor_config = &vendor;
    periph_spi_handle_t *port;
    dev_display_lcd_handles_t *dev = calloc(1, sizeof(*dev));
    if (!dev || esp_board_periph_ref_handle(spi->spi_name, (void **)&port) != ESP_OK) {
        free(dev);
        return -1;
    }
    if (esp_lcd_new_panel_io_spi(port->spi_port, &spi->io_spi_config, &dev->io_handle) != ESP_OK ||
        esp_lcd_new_panel_sh8601(dev->io_handle, &panel, &dev->panel_handle) != ESP_OK ||
        esp_lcd_panel_reset(dev->panel_handle) != ESP_OK ||
        esp_lcd_panel_init(dev->panel_handle) != ESP_OK ||
        esp_lcd_panel_set_gap(dev->panel_handle, 22, 0) != ESP_OK ||
        esp_lcd_panel_disp_on_off(dev->panel_handle, true) != ESP_OK) {
        if (dev->panel_handle) {
            esp_lcd_panel_del(dev->panel_handle);
        }
        if (dev->io_handle) {
            esp_lcd_panel_io_del(dev->io_handle);
        }
        esp_board_periph_unref_handle(spi->spi_name);
        free(dev);
        return -1;
    }
    *out = dev;
    return 0;
}

// Keep the examples' 100 ms probe and stop on bus errors. Factory firmware
// uses the FT driver directly, including its own reset timing.
static esp_err_t open_touch(const dev_lcd_touch_config_t *cfg, dev_lcd_touch_handles_t *dev,
                            i2c_master_bus_handle_t i2c, bool factory)
{
    const dev_lcd_touch_i2c_sub_config_t *i2c_cfg = &cfg->sub_cfg.i2c;
    esp_lcd_panel_io_i2c_config_t io = i2c_cfg->io_i2c_config;
    esp_lcd_touch_config_t touch = cfg->touch_config;
    if (!factory) {
        ESP_RETURN_ON_ERROR(waveshare_amoled_2_06_reset_touch(&touch), TAG, "Touch reset");
        touch.rst_gpio_num = GPIO_NUM_NC;
    }
    for (size_t i = 0; i < i2c_cfg->i2c_addr_count; ++i) {
        io.dev_addr = i2c_cfg->i2c_addr[i] >> 1;
        if (factory && io.dev_addr != ESP_LCD_TOUCH_IO_I2C_FT5x06_ADDRESS) {
            continue;
        }
        if (!factory) {
            esp_err_t ret = i2c_master_probe(i2c, io.dev_addr, 100);
            if (ret == ESP_ERR_NOT_FOUND) {
                continue;
            }
            ESP_RETURN_ON_ERROR(ret, TAG, "Touch probe");
        }
        ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(i2c, &io, &dev->io_handle), TAG, "Touch IO");
        if (io.dev_addr == ESP_LCD_TOUCH_IO_I2C_CST816S_ADDRESS) {
            return esp_lcd_touch_new_i2c_cst816s(dev->io_handle, &touch, &dev->touch_handle);
        }
        if (io.dev_addr == ESP_LCD_TOUCH_IO_I2C_FT5x06_ADDRESS) {
            return esp_lcd_touch_new_i2c_ft5x06(dev->io_handle, &touch, &dev->touch_handle);
        }
        return ESP_ERR_NOT_SUPPORTED;
    }
    return ESP_ERR_NOT_FOUND;
}

static int init_touch(void *cfg, int size, void **out)
{
    if (!cfg || size != sizeof(dev_lcd_touch_config_t) || !out) {
        return -1;
    }
    const dev_lcd_touch_config_t *touch = cfg;
    const char *name = touch->sub_cfg.i2c.i2c_name;
    i2c_master_bus_handle_t i2c;
    dev_lcd_touch_handles_t *dev = calloc(1, sizeof(*dev));
    if (!dev || esp_board_periph_ref_handle(name, (void **)&i2c) != ESP_OK) {
        free(dev);
        return -1;
    }
    if (open_touch(touch, dev, i2c, factory_mode) != ESP_OK) {
        if (dev->io_handle) {
            esp_lcd_panel_io_del(dev->io_handle);
        }
        esp_board_periph_unref_handle(name);
        free(dev);
        return -1;
    }
    *out = dev;
    return 0;
}

static void round_area(lv_event_t *event)
{
    lv_area_t *area = lv_event_get_param(event);
    area->x1 &= ~1;
    area->y1 &= ~1;
    area->x2 |= 1;
    area->y2 |= 1;
}

lv_display_t *amoled_start(const lvgl_port_cfg_t *port, bool factory)
{
    const lvgl_port_cfg_t defaults = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(port ? port : &defaults));
    const dev_display_lcd_config_t *cfg;
    ESP_ERROR_CHECK(esp_board_manager_get_device_config("display_lcd", (void **)&cfg));
    if (cfg->lcd_width != AMOLED_WIDTH || cfg->lcd_height != AMOLED_HEIGHT) {
        ESP_LOGE(TAG, "Unexpected display size");
        return NULL;
    }
    const uint32_t pixels = cfg->lcd_width * (factory ? 20 : 100);
    if (factory) {
        const periph_spi_config_t *spi;
        ESP_ERROR_CHECK(esp_board_manager_get_periph_config("spi_display", (void **)&spi));
        periph_spi_config_t limited = *spi;
        limited.spi_bus_config.max_transfer_sz = pixels * sizeof(uint16_t);
        ESP_ERROR_CHECK(esp_board_periph_override_config("spi_display", &limited, sizeof(limited)));
    }
    factory_mode = factory;
    ESP_ERROR_CHECK(esp_board_device_set_ops("display_lcd", init_panel, dev_display_lcd_deinit));
    ESP_ERROR_CHECK(esp_board_manager_init_device_by_name("display_lcd"));
    ESP_ERROR_CHECK(esp_board_manager_get_device_handle("display_lcd", (void **)&lcd));
    const lvgl_port_display_cfg_t display = {
        .io_handle = lcd->io_handle,
        .panel_handle = lcd->panel_handle,
        .buffer_size = pixels,
        .hres = cfg->lcd_width,
        .vres = cfg->lcd_height,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = { .sw_rotate = true, .buff_dma = factory, .swap_bytes = true },
    };
    // QSPI needs the panel IO transfer-completion callback.
    lv_display_t *disp = lvgl_port_add_disp(&display);
    if (!disp) {
        return NULL;
    }
    lv_display_add_event_cb(disp, round_area, LV_EVENT_INVALIDATE_AREA, NULL);

    amoled_i2c_bus();
    ESP_ERROR_CHECK(esp_board_device_set_ops("lcd_touch", init_touch, dev_lcd_touch_deinit));
    ESP_ERROR_CHECK(esp_board_manager_init_device_by_name("lcd_touch"));
    dev_lcd_touch_handles_t *touch;
    ESP_ERROR_CHECK(esp_board_manager_get_device_handle("lcd_touch", (void **)&touch));
    const lvgl_port_touch_cfg_t input = { .disp = disp, .handle = touch->touch_handle };
    if (!lvgl_port_add_touch(&input)) {
        return NULL;
    }
    ESP_ERROR_CHECK(amoled_set_brightness(factory ? 0 : 100));
    return disp;
}
