#include "UploadFile.h"
#include <cstdio>
#include <cstring>
#include <strings.h>
#include "mist/mounted.h"

extern "C" {
#include "mist-firmware/FatFs/ff.h"
extern FATFS fs;
}

using namespace calypso;

static FIL file;
static uint8_t buffer[4096] __attribute__((aligned(4)));

uint32_t UploadFile::crc32(uint32_t crc, const uint8_t *data, size_t len) {
    static const uint32_t table[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    crc = ~crc;
    while (len--) {
        crc ^= *data++;
        crc = (crc >> 4) ^ table[crc & 15];
        crc = (crc >> 4) ^ table[crc & 15];
    }
    return ~crc;
}

bool UploadFile::fail(const char *error) {
    m_error = error;
    return false;
}

void UploadFile::setFolder(const char *folder) {
    m_files = 0;
    m_error = nullptr;
    m_path[0] = 0;
    while (*folder == '/') folder++;
    size_t length = strlen(folder);
    while (length && folder[length - 1] == '/') length--;
    if (length > sizeof(m_folder) - 1) length = sizeof(m_folder) - 1;
    memcpy(m_folder, folder, length);
    m_folder[length] = 0;
}

// The name can have folders (sb --full-path), always below the destination
bool UploadFile::setPath(const char *name) {
    while (*name == '/') name++;
    int length = snprintf(m_path, sizeof(m_path), "%s%s/%s", m_folder[0] ? "/" : "", m_folder, name);
    if (length >= (int) sizeof(m_path)) return fail("name too long");
    if (!*name || m_path[length - 1] == '/' || strpbrk(m_path, "\\:*?\"<>|")) return fail("invalid name");
    for (const char *part = m_path; part; part = strchr(part + 1, '/')) {
        if (!strncmp(part, "/../", 4) || !strcmp(part, "/..")) return fail("invalid name");
    }
    return true;
}

bool UploadFile::createFolders() {
    for (char *end = strchr(m_path + 1, '/'); end; end = strchr(end + 1, '/')) {
        *end = 0;
        FRESULT result = f_mkdir(m_path);
        *end = '/';
        if (result != FR_OK && result != FR_EXIST) return fail("cannot create the folder");
    }
    return true;
}

// The list of cores of the menu only has the folders with the system attribute
void UploadFile::listFolders() {
    const char *extension = strrchr(m_path, '.');
    if (!extension || (strcasecmp(extension, ".rbf") && strcasecmp(extension, ".arc"))) return;
    for (char *end = strchr(m_path + 1, '/'); end; end = strchr(end + 1, '/')) {
        *end = 0;
        f_chmod(m_path, AM_SYS, AM_SYS);
        *end = '/';
    }
}

bool UploadFile::targetUsable() {
    FILINFO info;
    FRESULT result = f_stat(m_path, &info);
    if (result == FR_NO_FILE || result == FR_NO_PATH) return true;
    if (result != FR_OK) return fail(result == FR_INVALID_NAME ? "invalid name" : "card error");
    if (info.fattrib & AM_DIR) return fail("it is a folder");
    if (info.fattrib & AM_RDO) return fail("the file is read-only");
    if (mounted_file(m_path)) return fail("the core is using the file");
    return true;
}

bool UploadFile::begin(const char *name, uint64_t size) {
    m_used = 0;
    m_written = 0;
    m_size = size;
    if (!setPath(name) || !targetUsable()) return false;
    if (size != UNKNOWN_SIZE && size > 0xffffffff && fs.fs_type != FS_EXFAT) return fail("file too big");
    if (f_open(&file, TEMP_FILE, FA_READ | FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        return fail("cannot create temporary file");
    }
    m_open = true;
    return true;
}

bool UploadFile::flush() {
    UINT done;
    if (!m_used) return true;
    uint32_t crc = crc32(0, buffer, m_used);
    if (f_write(&file, buffer, m_used, &done) != FR_OK) return fail("write error");
    if (done != m_used) return fail("the card is full");
    if (f_lseek(&file, m_written) != FR_OK || f_read(&file, buffer, m_used, &done) != FR_OK
        || done != m_used || crc32(0, buffer, m_used) != crc) return fail("verify error");
    m_written += m_used;
    m_used = 0;
    return true;
}

bool UploadFile::data(const uint8_t *data, size_t len) {
    while (len) {
        size_t chunk = BUFFER_SIZE - m_used < len ? BUFFER_SIZE - m_used : len;
        memcpy(buffer + m_used, data, chunk);
        m_used += chunk;
        data += chunk;
        len -= chunk;
        if (m_used == BUFFER_SIZE && !flush()) return false;
    }
    return true;
}

bool UploadFile::end() {
    FILINFO info;
    if (!flush()) {
        abort();
        return false;
    }
    m_open = false;
    if (f_close(&file) != FR_OK) fail("write error");
    else if (f_stat(TEMP_FILE, &info) != FR_OK || info.fsize != m_written) fail("verify error");
    else if (targetUsable() && createFolders()) {
        FRESULT result = f_unlink(m_path);
        if (result != FR_OK && result != FR_NO_FILE) fail("cannot replace the file");
        else if (f_rename(TEMP_FILE, m_path) != FR_OK) fail("cannot rename temporary file");
    }
    if (m_error) {
        f_unlink(TEMP_FILE);
        return false;
    }
    listFolders();
    m_files++;
    return true;
}

void UploadFile::abort() {
    if (m_open) {
        f_close(&file);
        f_unlink(TEMP_FILE);
        m_open = false;
    }
}
