#pragma once
#include "esp_err.h"
#include "control.h"
esp_err_t screen_init(void);
esp_err_t screen_update(const hydro_sample_t *sample, const hydro_model_t *model);
