#pragma once

enum { CLOUD_PAYLOAD_SIZE = 512 };
void cloud_start(void);
void cloud_send(const char *payload, int state);
