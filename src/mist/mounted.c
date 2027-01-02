#include "mounted.h"
#include "mist-firmware/FatFs/ff.h"
#include "mist-firmware/idxfile.h"
#include "mist-firmware/fdd.h"
#include "mist-firmware/tos.h"
#include "mist-firmware/user_io.h"

extern adfTYPE df[4];

static int same_file(const FIL *a, const FIL *b) {
    return a->obj.fs && a->obj.fs == b->obj.fs && a->obj.sclust == b->obj.sclust;
}

void mounted_sync(void) {
    for (int i = 0; i < SD_IMAGES; i++) {
        if (sd_image[i].valid) f_sync(&sd_image[i].file);
    }
}

int mounted_file(const char *path) {
    FIL file;
    unsigned char core = user_io_core_type();
    int minimig = core == CORE_TYPE_MINIMIG || core == CORE_TYPE_MINIMIG2;
    int atari = core == CORE_TYPE_MIST || core == CORE_TYPE_MIST2;

    if (f_open(&file, path, FA_READ) != FR_OK) return 0;
    f_close(&file);
    file.obj.fs = &fs;
    // An empty file has no clusters
    if (!file.obj.sclust) return 0;

    // The floppies of the Atari ST are private to tos.c, so no file is replaced with one inside
    if (atari && (tos_disk_is_inserted(0) || tos_disk_is_inserted(1))) return 1;
    if (user_io_file_is_mounted(&file)) return 1;
    for (int i = 0; i < SD_IMAGES; i++) {
        // Only the 8 bit cores use the valid flag
        if (core != CORE_TYPE_8BIT && same_file(&sd_image[i].file, &file)) return 1;
        if (minimig && (df[i].status & DSK_INSERTED) && same_file(&df[i].file, &file)) return 1;
    }
    return 0;
}

int mounted_size(unsigned long long size) {
    unsigned char core = user_io_core_type();
    // Their files are not known here, or are not only in sd_image
    if (core != CORE_TYPE_8BIT || user_io_is_cue_mounted()) return 1;
    for (int i = 0; i < SD_IMAGES; i++) {
        if (sd_image[i].valid && f_size(&sd_image[i].file) == size) return 1;
    }
    return 0;
}
