#include <3ds.h>
#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define TCP3DS_TITLE_ID 0x0004013000F1D402ULL
#define MODULE_FILE "sdmc:/luma/sysmodules/0004013000F1D402.cxi"
#define TEMP_FILE "sdmc:/luma/sysmodules/0004013000F1D402.cxi.new"
#define SOC_ALIGN 0x1000
#define SOC_SIZE 0x100000

static u32 soc_buffer[SOC_SIZE / sizeof(u32)] __attribute__((aligned(SOC_ALIGN)));

extern Result lumaControlService(u32 operation, Handle *out, const char *name);

static int install_module(void) {
    FILE *in = fopen("romfs:/tcp3ds.cxi", "rb");
    FILE *out;
    unsigned char buffer[8192];
    size_t n;
    int ok = 1;
    if (!in) return -1;
    mkdir("sdmc:/luma", 0777);
    mkdir("sdmc:/luma/sysmodules", 0777);
    remove(TEMP_FILE);
    out = fopen(TEMP_FILE, "wb");
    if (!out) { fclose(in); return -2; }
    while ((n = fread(buffer, 1, sizeof(buffer), in)) != 0)
        if (fwrite(buffer, 1, n, out) != n) { ok = 0; break; }
    if (ferror(in)) ok = 0;
    if (fclose(in) != 0 || fclose(out) != 0) ok = 0;
    if (!ok) { remove(TEMP_FILE); return -3; }
    remove(MODULE_FILE);
    if (rename(TEMP_FILE, MODULE_FILE) != 0) { remove(TEMP_FILE); return -4; }
    return 0;
}

static Result launch_module(void) {
    Result rc = pmAppInit();
    bool stolen = R_FAILED(rc);
    if (stolen)
        rc = lumaControlService(0, pmAppGetSessionHandle(), "pm:app");
    if (R_SUCCEEDED(rc)) {
        const FS_ProgramInfo info = {.programId = TCP3DS_TITLE_ID, .mediaType = MEDIATYPE_NAND};
        rc = PMAPP_LaunchTitle(&info, 0);
    }
    if (stolen) {
        Handle *session = pmAppGetSessionHandle();
        if (session && *session) { svcCloseHandle(*session); *session = 0; }
    } else {
        pmAppExit();
    }
    return rc;
}

int main(void) {
    struct in_addr ip = {0};
    struct in_addr netmask = {0};
    struct in_addr broadcast = {0};
    gfxInitDefault();
    consoleInit(GFX_TOP, NULL);
    printf("==TCP3DS launcher==\n\n");
    if (R_SUCCEEDED(socInit(soc_buffer, sizeof(soc_buffer)))) {
        if (SOCU_GetIPInfo(&ip, &netmask, &broadcast) == 0 && ip.s_addr != 0)
            printf("Current IP: %s\n\n", inet_ntoa(ip));
        else
            printf("Current IP: unavailable (check Wi-Fi).\n\n");
        socExit();
    } else {
        printf("Current IP: network service unavailable.\n\n");
    }
    printf("Mounting bundled CXI...\n");
    Result romfs_rc = romfsInit();
    int install_rc = R_SUCCEEDED(romfs_rc) ? install_module() : -10;
    if (R_SUCCEEDED(romfs_rc)) romfsExit();
    if (install_rc != 0) {
        printf("Install failed (%d), RomFS 0x%08lX.\n", install_rc, (unsigned long)romfs_rc);
    } else {
        printf("Starting Luma sysmodule...\n");
        Result rc = launch_module();
        printf("Launch result: 0x%08lX\n", (unsigned long)rc);
        if (R_SUCCEEDED(rc)) {
            printf("TCP listener uses port 4950.\n");
        }
        else printf("Enable external modules in Luma.\n");
    }
    printf("\nPress START to exit.");
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }
    gfxExit();
    return install_rc == 0 ? 0 : 1;
}
