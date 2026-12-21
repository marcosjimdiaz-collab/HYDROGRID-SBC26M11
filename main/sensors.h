#pragma once
#include "control.h"
void sensors_init(void);
void sensors_read(hydro_sample_t *sample, float *isns_raw_mean);
