#include "sensors.h"
#include "pins.h"
#include "sdkconfig.h"
#include "ds18b20.h"
#include "onewire_bus.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stddef.h>
#include <stdint.h>

static const char *TAG = "medidas";
static onewire_bus_handle_t wire;
static ds18b20_device_handle_t thermometer;
static spi_device_handle_t current_adc;

static esp_err_t init_wire(void)
{
    onewire_bus_config_t wire_config = {.bus_gpio_num = PIN_ONEWIRE};
    onewire_bus_rmt_config_t rmt = {.max_rx_bytes = 10};
    esp_err_t err = onewire_new_bus_rmt(&wire_config, &rmt, &wire);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "1-Wire: %s", esp_err_to_name(err));
    }
    return err;
}

static esp_err_t find_thermometer(void)
{
    onewire_device_iter_handle_t iter;
    esp_err_t err = onewire_new_device_iter(wire, &iter);
    if (err != ESP_OK) {
        return err;
    }
    onewire_device_t device;
    while ((err = onewire_device_iter_get_next(iter, &device)) == ESP_OK) {
        ds18b20_config_t settings = {};
        err = ds18b20_new_device_from_enumeration(&device, &settings, &thermometer);
        if (err != ESP_ERR_NOT_SUPPORTED) {
            break;
        }
    }
    onewire_del_device_iter(iter);
    return err;
}

static float read_temperature(void)
{
    if (!wire && init_wire() != ESP_OK) {
        return NAN;
    }
    esp_err_t err = thermometer ? ESP_OK : find_thermometer();
    if (err == ESP_OK) {
        err = ds18b20_trigger_temperature_conversion_for_all(wire);
    }
    float t = NAN;
    if (err == ESP_OK) {
        err = ds18b20_get_temperature(thermometer, &t);
    }
    if (err == ESP_OK && isfinite(t) && t >= -55.0f && t <= 125.0f && t != 85.0f) {
        return t;
    }
    if (thermometer) {
        ds18b20_del_device(thermometer);
        thermometer = NULL;
    }
    if (err == ESP_ERR_TIMEOUT || err == ESP_ERR_INVALID_STATE) {
        onewire_bus_del(wire);
        wire = NULL;
    }
    return NAN;
}

static esp_err_t init_current(void)
{
    spi_device_interface_config_t spi = {
        .clock_speed_hz = 500000, .mode = 1, .spics_io_num = PIN_ISNS_CS,
        .queue_size = 1
    };
    esp_err_t err = spi_bus_add_device(HYDRO_SPI_HOST, &spi, &current_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ISNS20 SPI: %s", esp_err_to_name(err));
    }
    return err;
}

static float read_current(float *raw_mean)
{
    enum { samples = 32 };
    *raw_mean = NAN;
    if (!current_adc && init_current() != ESP_OK) {
        return NAN;
    }

    unsigned sum = 0, valid = 0, invalid = 0;
    unsigned minimum = UINT16_MAX, maximum = 0;
    /* Cuatro grupos de ocho. Solo se permite reponer una trama inválida. */
    while (valid < samples && invalid <= 1) {
        spi_transaction_t frame = {
            .length = 16, .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA
        };
        esp_err_t err = spi_device_polling_transmit(current_adc, &frame);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ISNS20 SPI: %s", esp_err_to_name(err));
            return NAN;
        }
        unsigned raw = ((unsigned)frame.rx_data[0] << 8) | frame.rx_data[1];
        if (raw < minimum) minimum = raw;
        if (raw > maximum) maximum = raw;
        if (raw == 0 || raw >= 4095) {
            ++invalid;
            continue;
        }
        sum += raw;
        ++valid;
        if (valid < samples && valid % 8 == 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    ESP_LOGI(TAG, "ISNS20 MIN=%u MAX=%u INVALIDAS=%u/%u",
             minimum, maximum, invalid, valid + invalid);
    if (valid != samples) {
        return NAN;
    }
    *raw_mean = (float)sum / samples;
    return (*raw_mean - CONFIG_HYDRO_ISNS_ZERO) * (1000.0f / 89.95f);
}

void sensors_init(void)
{
    init_wire();
    init_current();
}

void sensors_read(hydro_sample_t *sample, float *isns_raw_mean)
{
    sample->temperature_c = read_temperature();
    sample->pump_ma = read_current(isns_raw_mean);
}
