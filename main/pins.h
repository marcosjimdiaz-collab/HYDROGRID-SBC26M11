#pragma once
#include "driver/gpio.h"
#include "driver/spi_master.h"

/* ESP32-WROOM-32. Values are GPIO numbers, not positions on a header. */
#define PIN_LED_RED      GPIO_NUM_25
#define PIN_LED_BLUE     GPIO_NUM_33
#define PIN_LED_GREEN    GPIO_NUM_32
#define PIN_ONEWIRE      GPIO_NUM_26
#define PIN_SPI_SCK      GPIO_NUM_18
#define PIN_SPI_MOSI     GPIO_NUM_23
#define PIN_SPI_MISO     GPIO_NUM_35
#define PIN_OLED_CS      GPIO_NUM_16
#define PIN_OLED_DC      GPIO_NUM_13
#define PIN_OLED_RESET   GPIO_NUM_14
#define PIN_OLED_VCCEN   GPIO_NUM_27
/* OLED J1-10 PMODEN is wired permanently to the 3V3 logic rail. */
#define PIN_ISNS_CS      GPIO_NUM_17
#define PIN_CHARGE_REQ   GPIO_NUM_4
#define HYDRO_SPI_HOST   SPI3_HOST
