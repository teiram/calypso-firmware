#include "launcher.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "hardware.h"
#include "mounted.h"
#include "osd_status.h"
#include "mist-firmware/errors.h"
#include "mist-firmware/FatFs/ff.h"
#include "mist-firmware/fat_compat.h"
#include "mist-firmware/arc_file.h"
#include "mist-firmware/boot.h"
#include "mist-firmware/fpga.h"
#include "mist-firmware/menu.h"
#include "mist-firmware/osd.h"
#include "mist-firmware/state.h"
#include "mist-firmware/tos.h"
#include "mist-firmware/user_io.h"

// fat_compat.c keeps 255 characters of the current directory
#define FOLDER_SIZE 250

#define RESET_MS 100

extern char kbd_reset;

// The bitstreams start with 32 bytes at FF and a signature
static int is_bitstream(const char *name) {
    FIL file;
    UINT done = 0;
    unsigned char header[33];
    if (f_open(&file, name, FA_READ) != FR_OK) return 0;
    f_read(&file, header, sizeof(header), &done);
    f_close(&file);
    if (done != sizeof(header) || header[32] != 0x6a) return 0;
    for (int i = 0; i < 32; i++) if (header[i] != 0xff) return 0;
    return 1;
}

const char *launch_core(const char *path) {
    static char name[FF_LFN_BUF + 1];
    static char rbf[FF_LFN_BUF + 1];
    char folder[FOLDER_SIZE];
    FILINFO info;
    int64_t mod = 0;

    const char *slash = strrchr(path, '/');
    const char *extension = strrchr(path, '.');
    if (!slash || strlen(slash + 1) >= sizeof(name) || slash - path >= FOLDER_SIZE) return "invalid name";
    if (f_stat(path, &info) != FR_OK || (info.fattrib & AM_DIR)) return "file not found";
    int arc = extension && !strcasecmp(extension, ".arc");
    if (!arc && (!extension || strcasecmp(extension, ".rbf"))) return "not an RBF or ARC file";
    if (!arc && !is_bitstream(path)) return "not a bitstream";

    // The core looks for its files in the current directory
    strcpy(name, slash + 1);
    strcpy(rbf, name);
    memcpy(folder, path, slash - path);
    folder[slash - path] = 0;
    ChangeDirectoryName((unsigned char *) (folder[0] ? folder : "/"));

    arc_reset();
    if (arc) {
        mod = arc_open(name);
        if (mod < 0 || !arc_get_rbfname()[0]) return "error in the ARC file";
        snprintf(rbf, sizeof(rbf), "%s.RBF", arc_get_rbfname());
        if (!is_bitstream(rbf)) snprintf(rbf, sizeof(rbf), "/%s.RBF", arc_get_rbfname());
        if (!is_bitstream(rbf)) return "missing RBF of the ARC file";
    }

    mounted_sync();
    osd_status_message("Serial port", "Starting", name);
    WaitTimer(500);
    osd_status_forget();
    OsdDisable();
    BootHome();
    OsdCoreNameSet(name);
    user_io_reset();
    user_io_set_core_mod(mod);
    if (fpga_init(rbf) != ERROR_NONE) {
        printf("The FPGA cannot be configured, restarting\n");
        WaitTimer(100);
        MCUReset();
        while (1);
    }
    StateReset();
    CloseMenu();
    return NULL;
}

int reset_core(void) {
    switch (user_io_core_type()) {
        case CORE_TYPE_8BIT:
            // Some cores only attend the button and others the bit of the OSD
            kbd_reset = 1;
            user_io_send_buttons(1);
            user_io_8bit_set_status(UIO_STATUS_RESET, UIO_STATUS_RESET);
            WaitTimer(RESET_MS);
            kbd_reset = 0;
            user_io_send_buttons(1);
            user_io_8bit_set_status(0, UIO_STATUS_RESET);
            return 1;
        case CORE_TYPE_MINIMIG:
        case CORE_TYPE_MINIMIG2:
            OsdReset(RESET_NORMAL);
            return 1;
        case CORE_TYPE_MIST:
        case CORE_TYPE_MIST2:
            tos_reset(0);
            return 1;
        default:
            return 0;
    }
}
