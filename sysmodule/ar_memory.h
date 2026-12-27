#pragma once
#include <3ds.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { Handle process; } ARTarget;
bool ar_target_open(ARTarget *target, uint64_t title_id);
bool ar_get_current_title_id(uint64_t *title_id);
void ar_target_close(ARTarget *target);
bool ar_mem_read(ARTarget *target, uint32_t address, void *out, size_t size);
bool ar_mem_write(ARTarget *target, uint32_t address, const void *data, size_t size);
bool ar_mem_copy(ARTarget *target, uint32_t dst, uint32_t src, size_t size);
bool ar_mem_search(ARTarget *target, uint32_t start, size_t size,
                   const uint8_t *pattern, size_t pattern_size, uint32_t *found);
