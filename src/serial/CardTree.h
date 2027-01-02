#ifndef CARDTREE_H
#define CARDTREE_H

#include <inttypes.h>
#include <stddef.h>

namespace calypso {

// A file, or a folder with all its contents. Nothing is recursive, the stack is small
class CardTree {
public:
    // Called for every file, the card can take long
    typedef void (*Idle)(void *context);

    CardTree(Idle idle, void *context);

    // Both return what is wrong, or nullptr. remove checks everything again before it starts
    const char *check(const char *path);
    const char *remove(const char *path);

    uint32_t files() const { return m_files; }
    uint64_t bytes() const { return m_bytes; }

    // A LS line for each file and folder
    static const char *list(const char *path, Idle idle, void *context);
private:
    static constexpr uint32_t PATH_SIZE = 256;
    static constexpr int MAX_LEVELS = 16;

    const char *walk(const char *path, bool removing);
    const char *file(uint64_t size, uint8_t attributes, bool removing);

    Idle m_idle;
    void *m_context;
    uint32_t m_files = 0;
    uint64_t m_bytes = 0;
    char m_path[PATH_SIZE];
};

}
#endif //CARDTREE_H
