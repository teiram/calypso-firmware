#ifndef YMODEMRECEIVER_H
#define YMODEMRECEIVER_H

#include <inttypes.h>
#include <stddef.h>

namespace calypso {

// YMODEM batch receiver: blocks of 128 and 1024 bytes with CRC-16, a reply for each one.
// Nothing here depends on the hardware.
class YmodemReceiver {
public:
    class Link {
    public:
        // -1 when nothing arrives within the timeout
        virtual int read(uint32_t timeoutUs) = 0;
        virtual void write(const uint8_t *data, size_t len) = 0;
        // Called often, between blocks and while waiting for the sender
        virtual void idle() = 0;
    };

    // Any false cancels the transfer. The reply to a block is sent when data returns
    class Sink {
    public:
        static constexpr uint64_t UNKNOWN_SIZE = UINT64_MAX;
        virtual bool begin(const char *name, uint64_t size) = 0;
        virtual bool data(const uint8_t *data, size_t len) = 0;
        virtual bool end() = 0;
        // The current file will not be completed
        virtual void abort() = 0;
    };

    enum Result {OK, NO_SENDER, TIMEOUT, CANCELLED, REJECTED, PROTOCOL_ERROR};

    // Seconds to wait for the sender
    YmodemReceiver(Link &link, Sink &sink, uint32_t startTries = 60);
    Result receive();
    static const char *describe(Result result);
private:
    static constexpr uint32_t MAX_BLOCK = 1024;
    static constexpr uint32_t BYTE_TIMEOUT_US = 1000000;
    static constexpr uint32_t POLL_US = 10000;
    static constexpr uint32_t QUIET_US = 50000;
    static constexpr uint32_t BLOCK_TRIES = 10;     // of 3 s
    static constexpr uint32_t BLOCK_TIMEOUT_US = 3000000;

    enum Event {BLOCK, END, CANCEL, SILENCE, DAMAGED};

    Event readBlock(uint32_t timeoutUs);
    int waitByte(uint32_t timeoutUs);
    void send(uint8_t value);
    void cancel();
    void purge();
    Result receiveFile();
    bool parseHeader(uint64_t &size);

    Link &m_link;
    Sink &m_sink;
    uint32_t m_startTries;
    uint8_t m_number;
    uint32_t m_length;
    uint8_t m_block[MAX_BLOCK + 3];     // the CRC too, and a zero after the name
};

}
#endif //YMODEMRECEIVER_H
