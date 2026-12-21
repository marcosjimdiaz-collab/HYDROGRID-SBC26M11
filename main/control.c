#include "control.h"
#include <math.h>

static void detect_pump(hydro_model_t *m, const hydro_config_t *cfg, float ma)
{
    if (!isfinite(ma) || ma <= cfg->off_ma) {
        m->pump_on = false;
        m->start_samples = 0;
        if (isfinite(ma)) {
            m->overcurrent = false;
        }
        return;
    }
    if (ma >= cfg->limit_ma) {
        m->overcurrent = true;
    }
    if (!m->pump_on) {
        m->start_samples = ma >= cfg->on_ma ? m->start_samples + 1 : 0;
        m->pump_on = m->start_samples >= 2;
    }
}

void hydro_update(hydro_model_t *m, const hydro_config_t *cfg,
                  const hydro_sample_t *sample, uint64_t now_ms)
{
    const bool was_charging = m->state == HYDRO_CHARGING;
    const uint64_t elapsed = now_ms - m->previous_ms;
    m->previous_ms = now_ms;
    if (cfg->off_ma >= cfg->on_ma || cfg->on_ma >= cfg->limit_ma ||
        cfg->step_seconds == 0) {
        m->state = HYDRO_CONFIG_ERROR;
        return;
    }
    const float t = sample->temperature_c;
    detect_pump(m, cfg, fabsf(sample->pump_ma));
    if (isfinite(t)) {
        if (t >= cfg->stop_c) {
            m->hot = true;
        } else if (t <= cfg->stop_c - 3) {
            m->hot = false;
        }
    }

    if (!isfinite(t) || !isfinite(sample->pump_ma)) {
        m->state = HYDRO_SENSOR_FAULT;
    } else if (m->overcurrent) {
        m->state = HYDRO_OVERCURRENT;
    } else if (m->hot) {
        m->state = HYDRO_THERMAL;
    } else if (m->soc >= HYDRO_TARGET_PCT) {
        m->state = HYDRO_TARGET;
    } else if (!m->pump_on) {
        m->state = HYDRO_IDLE;
    } else {
        m->state = HYDRO_CHARGING;
        /* Count only intervals bounded by two valid charging samples.
           Discard long gaps if sensor polling stalls. */
        if (was_charging && elapsed <= 2500) {
            m->progress_ms += elapsed;
        }
        const uint64_t period = 1000ULL * cfg->step_seconds;
        while (m->progress_ms >= period && m->soc < HYDRO_TARGET_PCT) {
            m->progress_ms -= period;
            ++m->soc;
        }
        if (m->soc >= HYDRO_TARGET_PCT) {
            m->state = HYDRO_TARGET;
        }
    }
}

hydro_led_t hydro_led(hydro_state_t state)
{
    if (state == HYDRO_CHARGING) return LED_GREEN;
    if (state == HYDRO_IDLE) return LED_BLUE;
    return LED_RED;
}

const char *hydro_label(hydro_state_t state)
{
    switch (state) {
    case HYDRO_IDLE: return "EN ESPERA";
    case HYDRO_CHARGING: return "CARGANDO";
    case HYDRO_TARGET: return "LIMITE 90%";
    case HYDRO_THERMAL: return "CORTE TEMP";
    case HYDRO_OVERCURRENT: return "CORTE CORRIENTE";
    case HYDRO_SENSOR_FAULT: return "FALLO SENSOR";
    default: return "REVISAR CONFIG";
    }
}
