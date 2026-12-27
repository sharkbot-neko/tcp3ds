#include "ar_memory.h"
#include <string.h>

extern Result tcp3dsMapProcessMemoryEx(Handle dst, u32 dst_addr, Handle src, u32 src_addr, u32 size, u32 flags);
extern Result tcp3dsUnmapProcessMemoryEx(Handle process, u32 dst_addr, u32 size);

bool ar_get_current_title_id(u64 *title_id) {
    u32 pids[64];
    s32 count = 0;
    bool found = false;
    u32 best_pid = 0;
    u64 best_title_id = 0;
    if (!title_id || R_FAILED(svcGetProcessList(&count, pids, 64))) return false;
    if (count > 64) count = 64;
    for (s32 i = 0; i < count; ++i) {
        Handle process = 0;
        s64 candidate = 0;
        if (R_FAILED(svcOpenProcess(&process, pids[i]))) continue;
        Result rc = svcGetProcessInfo(&candidate, process, 0x10001);
        svcCloseHandle(process);
        /* 00040000 is the application category used by installed games. */
        if (R_SUCCEEDED(rc) && (((u64)candidate >> 32) == 0x00040000ULL) && pids[i] >= best_pid) {
            found = true;
            best_pid = pids[i];
            best_title_id = (u64)candidate;
        }
    }
    if (!found) return false;
    *title_id = best_title_id;
    return true;
}

bool ar_target_open(ARTarget *target, uint64_t title_id) {
    u32 pids[64]; s32 count = 0;
    target->process = 0;
    if (R_FAILED(svcGetProcessList(&count, pids, 64))) return false;
    if (count > 64) count = 64;
    for (s32 i = 0; i < count; ++i) {
        Handle process = 0; s64 found_id = 0;
        if (R_FAILED(svcOpenProcess(&process, pids[i]))) continue;
        if (R_SUCCEEDED(svcGetProcessInfo(&found_id, process, 0x10001)) && (u64)found_id == title_id) {
            target->process = process;
            return true;
        }
        svcCloseHandle(process);
    }
    return false;
}

void ar_target_close(ARTarget *target) {
    if (target->process) svcCloseHandle(target->process);
    target->process = 0;
}

static u32 free_mapping(void) {
    u32 address = 0x00100000;
    while (address < 0x30000000) {
        MemInfo info; PageInfo page;
        if (R_FAILED(svcQueryProcessMemory(&info, &page, CUR_PROCESS_HANDLE, address))) return 0;
        if (info.state == MEMSTATE_FREE && info.size >= 0x1000) return info.base_addr;
        if (!info.size || info.base_addr + info.size <= address) return 0;
        address = info.base_addr + info.size;
    }
    return 0;
}

static bool map_remote_page(ARTarget *target, u32 remote, u32 *local) {
    u32 dst = free_mapping();
    if (!dst || R_FAILED(tcp3dsMapProcessMemoryEx(CUR_PROCESS_HANDLE, dst, target->process,
                                                 remote & ~0xFFFu, 0x1000, 0))) return false;
    *local = dst;
    return true;
}

static bool unmap_remote_page(u32 local) {
    return R_SUCCEEDED(tcp3dsUnmapProcessMemoryEx(CUR_PROCESS_HANDLE, local, 0x1000));
}

bool ar_mem_read(ARTarget *target, u32 address, void *out, size_t size) {
    u8 *dst = out;
    while (size) {
        u32 local, offset = address & 0xFFFu;
        size_t chunk = 0x1000 - offset;
        if (chunk > size) chunk = size;
        if (!map_remote_page(target, address, &local)) return false;
        memcpy(dst, (const void *)(local + offset), chunk);
        if (!unmap_remote_page(local)) return false;
        address += (u32)chunk; dst += chunk; size -= chunk;
    }
    return true;
}

bool ar_mem_write(ARTarget *target, u32 address, const void *data, size_t size) {
    const u8 *src = data;
    while (size) {
        u32 local, offset = address & 0xFFFu;
        size_t chunk = 0x1000 - offset;
        if (chunk > size) chunk = size;
        if (!map_remote_page(target, address, &local)) return false;
        memcpy((void *)(local + offset), src, chunk);
        if (!unmap_remote_page(local)) return false;
        address += (u32)chunk; src += chunk; size -= chunk;
    }
    return true;
}

bool ar_mem_copy(ARTarget *target, u32 dst, u32 src, size_t size) {
    u8 buffer[256];
    while (size) {
        size_t chunk = size > sizeof(buffer) ? sizeof(buffer) : size;
        if (!ar_mem_read(target, src, buffer, chunk) || !ar_mem_write(target, dst, buffer, chunk)) return false;
        src += (u32)chunk; dst += (u32)chunk; size -= chunk;
    }
    return true;
}

bool ar_mem_search(ARTarget *target, u32 start, size_t size, const u8 *pattern,
                   size_t pattern_size, u32 *found) {
    u8 buffer[512];
    if (!pattern_size || pattern_size > 4096 || size < pattern_size) return false;
    u8 tail[4096]; size_t tail_size = 0;
    while (size) {
        size_t chunk = size > sizeof(buffer) ? sizeof(buffer) : size;
        if (!ar_mem_read(target, start, buffer, chunk)) return false;
        size_t total = tail_size + chunk;
        u8 combined[4608];
        memcpy(combined, tail, tail_size); memcpy(combined + tail_size, buffer, chunk);
        for (size_t i = 0; i + pattern_size <= total; ++i) {
            if (!memcmp(combined + i, pattern, pattern_size)) {
                *found = start - (u32)tail_size + (u32)i;
                return true;
            }
        }
        tail_size = total < pattern_size - 1 ? total : pattern_size - 1;
        memcpy(tail, combined + total - tail_size, tail_size);
        start += (u32)chunk; size -= chunk;
    }
    return false;
}
