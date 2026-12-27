#pragma once
#include <stddef.h>
#include <stdint.h>

#define TCP3DS_PORT 4950
#define TCP3DS_MAX_FRAME 4096
#define TCP3DS_MAX_COMMANDS 32

typedef int (*tcp3ds_handler)(const uint8_t *args, size_t args_len,
                              uint8_t *reply, size_t reply_cap,
                              size_t *reply_len);

typedef struct {
    const char *name;
    tcp3ds_handler handler;
} tcp3ds_command;

/* Register handlers before tcp3ds_serve(). The registry is fixed-size. */
int tcp3ds_register(const char *name, tcp3ds_handler handler);
int tcp3ds_dispatch(const uint8_t *request, size_t request_len,
                    uint8_t *reply, size_t reply_cap, size_t *reply_len);
