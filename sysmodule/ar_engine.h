#pragma once
#include <stddef.h>
#include <stdint.h>

int ar_execute_request(const uint8_t *request, size_t request_len,
                       uint8_t *reply, size_t reply_cap, size_t *reply_len);
