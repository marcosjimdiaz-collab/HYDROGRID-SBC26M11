#include "cloud.h"
#include "pins.h"
#include "control.h"
#include "sensors.h"
#include "screen.h"
#include "sdkconfig.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stdio.h>

static const char *TAG = "HYDROGRID";

static void init_outputs(void)
{
    /* Drive the reset-safe external interface low before selecting output mode. */
    ESP_ERROR_CHECK(gpio_set_level(PIN_CHARGE_REQ, 0));
    ESP_ERROR_CHECK(gpio_set_level(PIN_ISNS_CS, 1));
    ESP_ERROR_CHECK(gpio_set_level(PIN_OLED_CS, 1));
    gpio_config_t outputs = {
        .pin_bit_mask = (1ULL << PIN_LED_RED) | (1ULL << PIN_LED_GREEN) |
                        (1ULL << PIN_LED_BLUE) | (1ULL << PIN_CHARGE_REQ) |
                        (1ULL << PIN_ISNS_CS) | (1ULL << PIN_OLED_CS),
        .mode = GPIO_MODE_OUTPUT
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
    ESP_ERROR_CHECK(gpio_set_level(PIN_CHARGE_REQ, 0));
}

static void set_led(hydro_state_t state)
{
    const hydro_led_t color = hydro_led(state);
    /* One active colour at a time, including transitions. */
    ESP_ERROR_CHECK(gpio_set_level(PIN_LED_RED, 0));
    ESP_ERROR_CHECK(gpio_set_level(PIN_LED_GREEN, 0));
    ESP_ERROR_CHECK(gpio_set_level(PIN_LED_BLUE, 0));
    gpio_num_t pin = color == LED_GREEN ? PIN_LED_GREEN :
                     color == LED_BLUE ? PIN_LED_BLUE : PIN_LED_RED;
    ESP_ERROR_CHECK(gpio_set_level(pin, 1));
}

static const char *json_bool(bool value)
{
    return value ? "true" : "false";
}

static void report(const hydro_sample_t *sample, const hydro_model_t *model, float raw)
{
    const bool temp_fault = !isfinite(sample->temperature_c);
    const bool isns_fault = !isfinite(sample->pump_ma) || !isfinite(raw);
    const bool full = model->soc >= HYDRO_TARGET_PCT;
    const bool charging = model->state == HYDRO_CHARGING;
    const bool blocked = hydro_led(model->state) == LED_RED;
    const char *detected = json_bool(model->pump_on);
    char temperature[40] = "";
    char current[128] = "";
    if (!temp_fault) {
        snprintf(temperature, sizeof(temperature), "\"temperature_c\":%.2f,",
                 (double)sample->temperature_c);
    }
    if (!isns_fault) {
        snprintf(current, sizeof(current),
                 "\"current_sim_ma\":%.1f,\"pump_current_ma\":%.1f,\"adc_I\":%.2f,",
                 (double)sample->pump_ma, (double)sample->pump_ma, (double)raw);
    }
    char payload[CLOUD_PAYLOAD_SIZE];
    int n = snprintf(payload, sizeof(payload),
        "{%s%s\"simulated\":true,\"manual_input\":%s,\"pump_detected\":%s,"
        "\"battery_soc_pct\":%u,\"system_state\":\"%s\",\"charging\":%s,"
        "\"thermal_block\":%s,\"target_reached\":%s,\"sensor_fault\":%s,"
        "\"isns_fault\":%s,\"overcurrent\":%s,\"blocked\":%s}",
        temperature, current, detected, detected, model->soc, hydro_label(model->state),
        json_bool(charging), json_bool(model->hot), json_bool(full), json_bool(temp_fault),
        json_bool(isns_fault), json_bool(model->overcurrent), json_bool(blocked));
    if (n < 0 || (size_t)n >= sizeof(payload)) {
        ESP_LOGE(TAG, "Error de formato en telemetria");
        return;
    }
    ESP_LOGI(TAG, "%s", payload);
    int flags = ((int)model->state << 6) | (model->pump_on << 5) | (model->hot << 4) |
                (model->overcurrent << 3) | (full << 2) | (temp_fault << 1) | isns_fault;
    cloud_send(payload, flags);
}

void app_main(void)
{
    init_outputs();
    ESP_LOGI(TAG, "Prueba LED: rojo 25, verde 32, azul 33");
    set_led(HYDRO_THERMAL);
    vTaskDelay(pdMS_TO_TICKS(1000));
    set_led(HYDRO_CHARGING);
    vTaskDelay(pdMS_TO_TICKS(1000));
    set_led(HYDRO_IDLE);
    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_ERROR_CHECK(gpio_set_level(PIN_LED_BLUE, 0));
    spi_bus_config_t bus = {
        .sclk_io_num = PIN_SPI_SCK, .mosi_io_num = PIN_SPI_MOSI, .miso_io_num = PIN_SPI_MISO,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 96 * 64 * 2
    };
    ESP_ERROR_CHECK(spi_bus_initialize(HYDRO_SPI_HOST, &bus, SPI_DMA_CH_AUTO));
    sensors_init();
    bool screen_ready = screen_init() == ESP_OK;
    if (!screen_ready) {
        ESP_LOGE(TAG, "Pantalla no inicializada. Medidas disponibles por USB.");
    }
    const hydro_config_t cfg = {
        .on_ma = CONFIG_HYDRO_PUMP_ON_MA,
        .off_ma = CONFIG_HYDRO_PUMP_OFF_MA,
        .limit_ma = CONFIG_HYDRO_PUMP_LIMIT_MA,
        .stop_c = CONFIG_HYDRO_TEMP_STOP,
        .step_seconds = CONFIG_HYDRO_STEP_SECONDS
    };
    hydro_model_t model = {.state = HYDRO_IDLE, .soc = CONFIG_HYDRO_SOC_START};
    ESP_LOGI(TAG, "Simulacion | cero %d | ON %u mA | OFF %u mA | limite %u mA | T %d C",
             CONFIG_HYDRO_ISNS_ZERO, cfg.on_ma, cfg.off_ma, cfg.limit_ma, cfg.stop_c);
    cloud_start();
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        hydro_sample_t sample;
        float raw_mean;
        sensors_read(&sample, &raw_mean);
        hydro_update(&model, &cfg, &sample, (uint64_t)esp_timer_get_time() / 1000ULL);
        set_led(model.state);
        if (screen_ready) {
            esp_err_t err = screen_update(&sample, &model);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Transferencia de pantalla: %s", esp_err_to_name(err));
            }
        }
        report(&sample, &model, raw_mean);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(1000));
    }
}
