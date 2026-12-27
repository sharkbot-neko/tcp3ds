#include "protocol.h"
#include <string.h>

static tcp3ds_command commands[TCP3DS_MAX_COMMANDS];
static size_t command_count;

int tcp3ds_register(const char *name, tcp3ds_handler handler) {
    size_t i, n;
    if (!name || !handler || !(n = strlen(name)) || n > 31 ||
        strchr(name, '\n') || strchr(name, ' ') || command_count >= TCP3DS_MAX_COMMANDS)
        return -1;
    for (i = 0; i < command_count; ++i)
        if (!strcmp(commands[i].name, name)) return -1;
    commands[command_count].name = name;
    commands[command_count++].handler = handler;
    return 0;
}

int tcp3ds_dispatch(const uint8_t *request, size_t request_len,
                    uint8_t *reply, size_t reply_cap, size_t *reply_len) {
    size_t i, name_len = 0;
    if (!request || !reply || !reply_len) return -1;
    while (name_len < request_len && request[name_len] != '\n') ++name_len;
    if (!name_len || name_len == request_len) return -1;
    for (i = 0; i < command_count; ++i) {
        if (strlen(commands[i].name) == name_len &&
            !memcmp(request, commands[i].name, name_len))
            return commands[i].handler(request + name_len + 1,
                                       request_len - name_len - 1,
                                       reply, reply_cap, reply_len);
    }
    return -1;
}
