#include <3ds.h>
#include <3ds/allocator/mappable.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include "protocol.h"
#include "ar_engine.h"
#include "ar_memory.h"

#define SOC_ALIGN 0x1000
#define SOC_SIZE 0x100000
static u32 soc_buffer[SOC_SIZE / sizeof(u32)] __attribute__((aligned(SOC_ALIGN)));
static bool soc_ready;

extern Result tcp3dsControlMemoryUnsafe(u32 *out, u32 address, u32 size, MemOp operation, MemPerm permission);

/* System-memory modules need an explicit small heap; libctru's default allocator
   requests the application heap and breaks when the exheader uses MemoryType:System. */
void __system_allocateHeaps(void) {
    extern u32 __ctru_heap, __ctru_heap_size, __ctru_linear_heap, __ctru_linear_heap_size;
    extern char *fake_heap_start, *fake_heap_end;
    u32 out = 0;
    __ctru_heap = 0x08000000;
    __ctru_heap_size = 0x40000;
    __ctru_linear_heap = 0;
    __ctru_linear_heap_size = 0;
    Result rc = tcp3dsControlMemoryUnsafe(&out, __ctru_heap, __ctru_heap_size,
                                          (MemOp)(MEMOP_ALLOC | MEMOP_REGION_SYSTEM),
                                          (MemPerm)(MEMPERM_READ | MEMPERM_WRITE));
    if (R_FAILED(rc)) svcBreak(USERBREAK_PANIC);
    fake_heap_start = (char *)__ctru_heap;
    fake_heap_end = fake_heap_start + __ctru_heap_size;
    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
}

/* libctru's normal application startup tries to initialize APT/HID/FS.
   A resident module only needs SRV here; network is initialized in main. */
void __appInit(void) {
    srvInit();
}
void __appExit(void) {
    if (soc_ready) socExit();
    srvExit();
}

static int send_all(int fd, const uint8_t *p, size_t n) {
    while (n) { ssize_t r = send(fd, p, n, 0); if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}
static int recv_all(int fd, uint8_t *p, size_t n) {
    while (n) { ssize_t r = recv(fd, p, n, 0); if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}
static int cmd_ping(const uint8_t *a, size_t n, uint8_t *r, size_t cap, size_t *rn) {
    (void)a; (void)n; if (cap < 4) return -1; memcpy(r, "pong", 4); *rn = 4; return 0;
}
static int cmd_help(const uint8_t *a, size_t n, uint8_t *r, size_t cap, size_t *rn) {
    static const char help[] = "ping\ntitle.current\ntitle.list\nar.exec <titleid>\\n<AR lines>\nhelp";
    (void)a; (void)n; if (sizeof(help)-1 > cap) return -1;
    memcpy(r, help, sizeof(help)-1); *rn = sizeof(help)-1; return 0;
}
static int cmd_title_current(const uint8_t *a, size_t n, uint8_t *r, size_t cap, size_t *rn) {
    u64 title_id = 0;
    int written;
    (void)a;
    if (n != 0) return -1;
    if (!ar_get_current_title_id(&title_id)) {
        static const char message[] = "no running 00040000 application";
        if (sizeof(message) - 1 > cap) return -1;
        memcpy(r, message, sizeof(message) - 1);
        *rn = sizeof(message) - 1;
        return 0;
    }
    written = snprintf((char *)r, cap, "%016llX", (unsigned long long)title_id);
    if (written != 16 || (size_t)written >= cap) return -1;
    *rn = (size_t)written;
    return 0;
}
static int cmd_title_list(const uint8_t *a, size_t n, uint8_t *r, size_t cap, size_t *rn) {
    u32 pids[64];
    s32 count = 0;
    size_t used = 0;
    (void)a;
    if (n != 0 || cap < 1) return -1;
    Result rc = svcGetProcessList(&count, pids, 64);
    if (R_FAILED(rc)) {
        int written = snprintf((char *)r, cap, "svcGetProcessList failed: 0x%08lX", (unsigned long)rc);
        if (written < 0 || (size_t)written >= cap) return -1;
        *rn = (size_t)written;
        return 0;
    }
    if (count > 64) count = 64;
    for (s32 i = 0; i < count; ++i) {
        Handle process = 0;
        s64 title_id = 0;
        Result open_rc = svcOpenProcess(&process, pids[i]);
        Result info_rc = R_FAILED(open_rc) ? open_rc : svcGetProcessInfo(&title_id, process, 0x10001);
        if (process) svcCloseHandle(process);
        int written = snprintf((char *)r + used, cap - used,
                               "pid=%08lX title=%016llX result=%08lX\n",
                               (unsigned long)pids[i], (unsigned long long)(u64)title_id,
                               (unsigned long)info_rc);
        if (written < 0 || (size_t)written >= cap - used) break;
        used += (size_t)written;
    }
    if (!used) {
        static const char empty[] = "no processes returned";
        if (sizeof(empty) - 1 > cap) return -1;
        memcpy(r, empty, sizeof(empty) - 1);
        used = sizeof(empty) - 1;
    }
    *rn = used;
    return 0;
}
static int cmd_ar_exec(const uint8_t *a, size_t n, uint8_t *r, size_t cap, size_t *rn) {
    return ar_execute_request(a, n, r, cap, rn);
}
static int serve_client(int fd) {
    uint8_t hdr[4], req[TCP3DS_MAX_FRAME], out[TCP3DS_MAX_FRAME + 3];
    for (;;) {
        uint32_t len;
        if (recv_all(fd, hdr, 4)) return 0;
        len = ((uint32_t)hdr[0] << 24) | ((uint32_t)hdr[1] << 16) | ((uint32_t)hdr[2] << 8) | hdr[3];
        if (!len || len > TCP3DS_MAX_FRAME || recv_all(fd, req, len)) return -1;
        size_t out_len = 0;
        int ok = tcp3ds_dispatch(req, len, out + 3, TCP3DS_MAX_FRAME, &out_len) == 0;
        if (!ok) { memcpy(out + 3, "unknown command or handler error", 32); out_len = 32; }
        out[0] = ok ? 'O' : 'E'; out[1] = ok ? 'K' : 'R'; out[2] = '\n';
        len = (uint32_t)out_len + 3;
        hdr[0] = len >> 24; hdr[1] = len >> 16; hdr[2] = len >> 8; hdr[3] = len;
        if (send_all(fd, hdr, 4) || send_all(fd, out, len)) return -1;
    }
}

void tcp3ds_sysmodule_main(void) {
    if (R_FAILED(socInit(soc_buffer, sizeof(soc_buffer)))) return;
    soc_ready = true;
    
    // コマンド登録
    tcp3ds_register("ping", cmd_ping);
    tcp3ds_register("help", cmd_help);
    tcp3ds_register("title.current", cmd_title_current);
    tcp3ds_register("title.list", cmd_title_list);
    tcp3ds_register("ar.exec", cmd_ar_exec);

    int server = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (server < 0) { socExit(); return; }
    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(TCP3DS_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(server, 2) < 0) {
        closesocket(server); return;
    }
    for (;;) {
        int client = accept(server, NULL, NULL);
        if (client >= 0) { serve_client(client); closesocket(client); }
        svcSleepThread(10000000LL);
    }
}

int main(void) {
    tcp3ds_sysmodule_main();
    return 0;
}
