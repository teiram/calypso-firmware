#include "CardTree.h"
#include <cstdio>
#include <cstring>
#include <strings.h>
#include "mist/mounted.h"
extern "C" {
#include "mist-firmware/FatFs/ff.h"
const char *GetDirectoryName(void);
}

using namespace calypso;

static FILINFO info;

CardTree::CardTree(Idle idle, void *context):
    m_idle(idle),
    m_context(context) {
    m_path[0] = 0;
}

// Absolute, without the slash at the end, and nothing that could mean another place
static const char *checkPath(const char *path) {
    size_t length = strlen(path);
    if (path[0] != '/' || length < 2) return "not the whole card";
    if (length > 255) return "name too long";
    if (path[length - 1] == '/' || strpbrk(path, "\\:*?\"<>|")) return "invalid name";
    for (const char *part = path; part; part = strchr(part + 1, '/')) {
        size_t size = strcspn(part + 1, "/");
        if (!size || strspn(part + 1, ". ") >= size) return "invalid name";
    }
    return nullptr;
}

// The core and the menu look for files in the current directory
static bool hasCurrentDirectory(const char *path) {
    const char *current = GetDirectoryName();
    size_t length = strlen(path);
    return !strncasecmp(current, path, length) && (!current[length] || current[length] == '/');
}

const char *CardTree::check(const char *path) {
    const char *error = checkPath(path);
    return error ? error : walk(path, false);
}

const char *CardTree::remove(const char *path) {
    const char *error = check(path);
    return error ? error : walk(path, true);
}

const char *CardTree::file(uint64_t size, uint8_t attributes, bool removing) {
    if (attributes & AM_RDO) return "there is a read-only file";
    if (mounted_size(size) && mounted_file(m_path)) return "the core is using a file";
    if (removing && f_unlink(m_path) != FR_OK) return "a file cannot be deleted";
    m_files++;
    m_bytes += size;
    return nullptr;
}

const char *CardTree::walk(const char *path, bool removing) {
    static DIR folders[MAX_LEVELS];
    int level = 0;
    m_files = 0;
    m_bytes = 0;
    strcpy(m_path, path);

    FRESULT result = f_stat(m_path, &info);
    if (result == FR_NO_FILE || result == FR_NO_PATH) return "file not found";
    if (result != FR_OK) return result == FR_INVALID_NAME ? "invalid name" : "card error";
    if (!(info.fattrib & AM_DIR)) return file(info.fsize, info.fattrib, removing);
    if (info.fattrib & AM_RDO) return "the folder is read-only";
    if (hasCurrentDirectory(m_path)) return "it is the current folder";
    if (f_opendir(&folders[0], m_path) != FR_OK) return "card error";

    while (true) {
        m_idle(m_context);
        if (f_readdir(&folders[level], &info) != FR_OK) return "card error";
        size_t length = strlen(m_path);
        if (!info.fname[0]) {
            // The end of this folder
            f_closedir(&folders[level]);
            if (removing && f_unlink(m_path) != FR_OK) return "a folder cannot be deleted";
            if (!level--) return nullptr;
            *strrchr(m_path, '/') = 0;
            continue;
        }
        if (length + 1 + strlen(info.fname) >= sizeof(m_path)) return "name too long";
        m_path[length] = '/';
        strcpy(m_path + length + 1, info.fname);
        if (info.fattrib & AM_DIR) {
            if (info.fattrib & AM_RDO) return "there is a read-only folder";
            if (++level == MAX_LEVELS) return "too many folders inside";
            if (f_opendir(&folders[level], m_path) != FR_OK) return "card error";
            continue;
        }
        const char *error = file(info.fsize, info.fattrib, removing);
        if (error) return error;
        m_path[length] = 0;
    }
}

const char *CardTree::list(const char *path, Idle idle, void *context) {
    DIR folder;
    uint32_t files = 0, folders = 0;
    if (f_opendir(&folder, path) != FR_OK) return "folder not found";
    while (true) {
        idle(context);
        if (f_readdir(&folder, &info) != FR_OK) return "card error";
        if (!info.fname[0]) break;
        if (info.fattrib & AM_DIR) {
            folders++;
            printf("LS DIR %s\n", info.fname);
        } else {
            files++;
            printf("LS FILE %llu %s\n", (unsigned long long) info.fsize, info.fname);
        }
    }
    printf("LS OK files=%lu folders=%lu\n", (unsigned long) files, (unsigned long) folders);
    return nullptr;
}
