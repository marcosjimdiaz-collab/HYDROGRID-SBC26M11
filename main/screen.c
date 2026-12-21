#include "screen.h"
#include "pins.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { width = 96, height = 64 };
static const char *TAG = "oled";
static spi_device_handle_t oled;
static DMA_ATTR uint8_t image[width * height * 2];

/* Five bits per row. The interface only needs capitals, digits and four signs. */
static const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.-+%m";
static const uint8_t letters[][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {6,8,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
    {14,17,17,15,1,2,12},
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
    {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,25,21,19,17,17,17}, {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4}, {17,17,17,21,21,27,17}, {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
    {0,0,0,0,0,0,4}, {0,0,0,14,0,0,0}, {0,4,4,31,4,4,0}, {17,18,2,4,8,9,17},
    {0,0,26,21,21,21,21}
};
_Static_assert(sizeof(alphabet) - 1 == sizeof(letters) / sizeof(letters[0]), "font map");

static void draw_text(unsigned y, const char *text, uint16_t color)
{
    for (unsigned x = 0; *text && x + 5 <= width; ++text, x += 6) {
        const char *c = strchr(alphabet, *text);
        if (!c) {
            continue;
        }
        const uint8_t *rows = letters[c - alphabet];
        for (unsigned row = 0; row < 7; ++row) {
            for (unsigned col = 0; col < 5; ++col) {
                if (rows[row] & (1u << (4 - col))) {
                    size_t pos = 2 * ((y + row) * width + x + col);
                    image[pos] = color >> 8;
                    image[pos + 1] = color & 255;
                }
            }
        }
    }
}

static esp_err_t transfer(bool pixels, const uint8_t *bytes, size_t len)
{
    esp_err_t err = gpio_set_level(PIN_OLED_DC, pixels);
    if (err != ESP_OK) {
        return err;
    }
    spi_transaction_t t = {.length = len * 8, .tx_buffer = bytes};
    return spi_device_polling_transmit(oled, &t);
}

esp_err_t screen_init(void)
{
    gpio_config_t controls = {
        .pin_bit_mask = (1ULL << PIN_OLED_DC) | (1ULL << PIN_OLED_RESET) |
                        (1ULL << PIN_OLED_VCCEN),
        .mode = GPIO_MODE_OUTPUT
    };
    ESP_RETURN_ON_ERROR(gpio_config(&controls), TAG, "GPIO de pantalla");
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_OLED_VCCEN, 0), TAG, "VCCEN bajo");
    spi_device_interface_config_t device = {
        .clock_speed_hz = 1000000, .mode = 0, .spics_io_num = PIN_OLED_CS, .queue_size = 1
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(HYDRO_SPI_HOST, &device, &oled), TAG, "SPI OLED");
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_OLED_RESET, 0), TAG, "reset");
    vTaskDelay(pdMS_TO_TICKS(25) + 1);
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_OLED_RESET, 1), TAG, "fin de reset");
    vTaskDelay(pdMS_TO_TICKS(10) + 1);

    /* SSD1331: RGB565, horizontal address increment, 64 multiplexed rows.
       J1-10 is high. The panel's VCCEN remains low through RAM clear. */
    static const uint8_t setup[] = {
        0xfd,0x12, 0xae, 0xa0,0x72, 0xa1,0x00, 0xa2,0x00, 0xa4,
        0xa8,0x3f, 0xad,0x8e, 0xb0,0x0b, 0xb1,0x31, 0xb3,0xf0,
        0x8a,0x64, 0x8b,0x78, 0x8c,0x64, 0xbb,0x3a, 0xbe,0x3e,
        0x87,0x06, 0x81,0x91, 0x82,0x50, 0x83,0x7d, 0x2e
    };
    ESP_RETURN_ON_ERROR(transfer(false, setup, sizeof(setup)), TAG, "init SSD1331");
    const uint8_t clear[] = {0x25, 0, 0, width - 1, height - 1};
    ESP_RETURN_ON_ERROR(transfer(false, clear, sizeof(clear)), TAG, "borrado");
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_OLED_VCCEN, 1), TAG, "alimentacion del panel");
    vTaskDelay(pdMS_TO_TICKS(100) + 1);
    const uint8_t on = 0xaf;
    return transfer(false, &on, 1);
}

static void draw_value(unsigned y, const char *label, float value, int decimals, const char *unit)
{
    char line[32];
    if (isfinite(value)) {
        snprintf(line, sizeof(line), "%s %.*f %s", label, decimals, (double)value, unit);
    } else {
        snprintf(line, sizeof(line), "%s -- %s", label, unit);
    }
    draw_text(y, line, 0xffff);
}

static void draw_bar(unsigned soc, uint16_t color)
{
    const unsigned filled = soc * 90 / 100;
    for (unsigned y = 44; y < 51; ++y) {
        for (unsigned x = 1; x <= 94; ++x) {
            const bool edge = y == 44 || y == 50 || x == 1 || x == 94;
            uint16_t pixel = edge ? 0x7bef : x == 84 ? 0xffff :
                             (x >= 3 && x < 3 + filled) ? color : 0x1082;
            size_t pos = 2 * (y * width + x);
            image[pos] = pixel >> 8;
            image[pos + 1] = pixel & 255;
        }
    }
}

esp_err_t screen_update(const hydro_sample_t *sample, const hydro_model_t *model)
{
    const hydro_led_t led = hydro_led(model->state);
    const uint16_t color = led == LED_BLUE ? 0x459f : led == LED_GREEN ? 0x07e0 : 0xfa49;
    memset(image, 0, sizeof(image));
    draw_text(0, "   HYDROGRID", 0x07ff);
    draw_value(9, "TEMP", sample->temperature_c, 1, "C");
    const char *status = !isfinite(sample->pump_ma) ? "TURBINA --" :
                         model->pump_on ? "TURBINA ON" : "TURBINA OFF";
    draw_text(18, status, 0xffff);
    draw_value(27, sample->pump_ma <= -10000.0f ? "I" : "BOMBA", sample->pump_ma, 1, "mA");
    char line[24];
    snprintf(line, sizeof(line), "SOC %2u%%  MAX 90%%", model->soc);
    draw_text(36, line, 0xffff);
    draw_bar(model->soc, color);
    draw_text(55, hydro_label(model->state), color);
    const uint8_t window[] = {0x15, 0, width - 1, 0x75, 0, height - 1};
    ESP_RETURN_ON_ERROR(transfer(false, window, sizeof(window)), TAG, "ventana");
    return transfer(true, image, sizeof(image));
}
