#ifndef UPLOADFILE_H
#define UPLOADFILE_H

#include "YmodemReceiver.h"

namespace calypso {

// Received files go to a temporary one, read back as it is written, that only replaces the
// destination when it is complete
class UploadFile : public YmodemReceiver::Sink {
public:
    static constexpr uint32_t PATH_SIZE = 256;

    // Absolute folder, created when it does not exist
    void setFolder(const char *folder);
    bool begin(const char *name, uint64_t size) override;
    bool data(const uint8_t *data, size_t len) override;
    bool end() override;
    void abort() override;

    // A file is arriving, how much of it, and its size or UNKNOWN_SIZE
    bool active() const { return m_open; }
    uint64_t received() const { return m_written + m_used; }
    uint64_t size() const { return m_size; }
    uint32_t files() const { return m_files; }
    // The last file
    const char *path() const { return m_path; }
    // Without the slashes around it, empty for the root
    const char *folder() const { return m_folder; }
    // What went wrong with it, nullptr if nothing
    const char *error() const { return m_error; }

    static uint32_t crc32(uint32_t crc, const uint8_t *data, size_t len);
private:
    static constexpr uint32_t BUFFER_SIZE = 4096;
    static constexpr const char *TEMP_FILE = "/CALYPSO-UPLOAD.TMP";

    bool fail(const char *error);
    bool setPath(const char *name);
    bool createFolders();
    void listFolders();
    bool targetUsable();
    bool flush();

    bool m_open = false;
    uint32_t m_files = 0;
    uint32_t m_used = 0;
    uint64_t m_written = 0;
    uint64_t m_size = 0;
    const char *m_error = nullptr;
    char m_folder[PATH_SIZE] = "";
    char m_path[PATH_SIZE] = "";
};

}
#endif //UPLOADFILE_H
