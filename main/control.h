#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { HYDRO_TARGET_PCT = 90 };
typedef struct {
    float temperature_c;
    float pump_ma;
} hydro_sample_t;

typedef enum {
    HYDRO_IDLE, HYDRO_CHARGING, HYDRO_TARGET, HYDRO_THERMAL,
    HYDRO_OVERCURRENT, HYDRO_SENSOR_FAULT, HYDRO_CONFIG_ERROR
} hydro_state_t;

typedef enum { LED_BLUE, LED_GREEN, LED_RED } hydro_led_t;

typedef struct {
    unsigned on_ma, off_ma, limit_ma, step_seconds;
    int stop_c;
} hydro_config_t;

typedef struct {
    hydro_state_t state;
    unsigned soc;
    bool pump_on;
    bool hot;
    bool overcurrent;
    unsigned start_samples;
    uint64_t previous_ms;
    uint64_t progress_ms;
} hydro_model_t;

void hydro_update(hydro_model_t *m, const hydro_config_t *cfg,
                  const hydro_sample_t *sample, uint64_t now_ms);
const char *hydro_label(hydro_state_t state);
hydro_led_t hydro_led(hydro_state_t state);
