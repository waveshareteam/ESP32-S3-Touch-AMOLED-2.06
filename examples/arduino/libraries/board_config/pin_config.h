#pragma once

#define XPOWERS_CHIP_AXP2101

// Native Arduino mapping of waveshare_boards 0.3.9, esp32_s3_touch_amoled_2_06.
// spi_display and display_lcd use Arduino_GFX's QSPI and CO5300 interfaces.
#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 11
#define LCD_CS 12
#define LCD_RESET 8
#define LCD_WIDTH 410
#define LCD_HEIGHT 502

// i2c_master and lcd_touch pins. Keep the Arduino Wire port and driver reset policy.
#define IIC_SDA 15
#define IIC_SCL 14
#define TP_INT 38
#define TP_RESET 9

// SDMMC is configured by the sketches, outside this board definition.
const int SDMMC_CLK = 2;
const int SDMMC_CMD = 1;
const int SDMMC_DATA = 3;
const int SDMMC_CS = 17;
