#include "YmodemReceiver.h"
#include "CRC.h"

using namespace calypso;

static constexpr uint8_t SOH = 0x01;
static constexpr uint8_t STX = 0x02;
static constexpr uint8_t EOT = 0x04;
static constexpr uint8_t ACK = 0x06;
static constexpr uint8_t NAK = 0x15;
static constexpr uint8_t CAN = 0x18;
static constexpr uint8_t START = 'C';

YmodemReceiver::YmodemReceiver(Link &link, Sink &sink, uint32_t startTries):
    m_link(link),
    m_sink(sink),
    m_startTries(startTries),
    m_number(0),
    m_length(0) {}

const char *YmodemReceiver::describe(Result result) {
    switch (result) {
        case OK: return "ok";
        case NO_SENDER: return "nothing received";
        case TIMEOUT: return "the sender stopped";
        case CANCELLED: return "cancelled by the sender";
        case REJECTED: return "rejected";
        default: return "protocol error";
    }
}

void YmodemReceiver::send(uint8_t value) {
    m_link.write(&value, 1);
}

void YmodemReceiver::cancel() {
    purge();
    for (int i = 0; i < 5; i++) send(CAN);
}

// Wait until the sender is quiet, so that the next reply belongs to the next block
void YmodemReceiver::purge() {
    for (uint32_t i = 0; i < 8 * MAX_BLOCK && m_link.read(QUIET_US) >= 0; i++);
}

int YmodemReceiver::waitByte(uint32_t timeoutUs) {
    for (uint32_t waited = 0; waited < timeoutUs; waited += POLL_US) {
        int value = m_link.read(POLL_US);
        if (value >= 0) return value;
        m_link.idle();
    }
    return -1;
}

YmodemReceiver::Event YmodemReceiver::readBlock(uint32_t timeoutUs) {
    m_link.idle();
    int value = waitByte(timeoutUs);
    switch (value) {
        case -1: return SILENCE;
        case EOT: return END;
        // A single one can be noise
        case CAN: return m_link.read(BYTE_TIMEOUT_US) == CAN ? CANCEL : DAMAGED;
        case SOH: m_length = 128; break;
        case STX: m_length = 1024; break;
        default: return DAMAGED;
    }
    int number = m_link.read(BYTE_TIMEOUT_US);
    int inverted = m_link.read(BYTE_TIMEOUT_US);
    if (number < 0 || inverted < 0 || number + inverted != 0xff) return DAMAGED;
    for (uint32_t i = 0; i < m_length + 2; i++) {
        value = m_link.read(BYTE_TIMEOUT_US);
        if (value < 0) return DAMAGED;
        m_block[i] = value;
    }
    // The CRC of the data followed by its CRC is zero
    if (CRC::crc16iv(m_block, m_length + 2, 0)) return DAMAGED;
    m_number = number;
    return BLOCK;
}

// "name\0size date ...\0"
bool YmodemReceiver::parseHeader(uint64_t &size) {
    m_block[m_length] = 0;
    uint32_t i = 0;
    while (m_block[i]) i++;
    if (i >= m_length) return false;
    size = Sink::UNKNOWN_SIZE;
    for (i++; i < m_length && m_block[i] >= '0' && m_block[i] <= '9'; i++) {
        size = (size == Sink::UNKNOWN_SIZE ? 0 : size * 10) + m_block[i] - '0';
    }
    return true;
}

YmodemReceiver::Result YmodemReceiver::receive() {
    uint32_t tries = 0;
    bool any = false;
    send(START);
    while (true) {
        Event event = readBlock(any ? BLOCK_TIMEOUT_US : BYTE_TIMEOUT_US);
        if (event == CANCEL) return CANCELLED;
        if (event == SILENCE) {
            if (++tries >= (any ? BLOCK_TRIES : m_startTries)) {
                cancel();
                return any ? TIMEOUT : NO_SENDER;
            }
            send(START);
        } else if (event == END) {
            // Our reply to the end of the last file was lost
            send(ACK);
            send(START);
        } else if (event == DAMAGED) {
            purge();
            if (++tries >= m_startTries) {
                cancel();
                return PROTOCOL_ERROR;
            }
            send(any ? NAK : START);
        } else if (m_number != 0) {
            cancel();
            return PROTOCOL_ERROR;
        } else if (m_block[0] == 0) {
            // A block without a name ends the batch
            send(ACK);
            return OK;
        } else {
            Result result = receiveFile();
            if (result != OK) return result;
            any = true;
            tries = 0;
        }
    }
}

YmodemReceiver::Result YmodemReceiver::receiveFile() {
    uint64_t size;
    if (!parseHeader(size)) {
        cancel();
        return PROTOCOL_ERROR;
    }
    if (!m_sink.begin((const char *) m_block, size)) {
        cancel();
        return REJECTED;
    }
    send(ACK);
    send(START);

    uint8_t expected = 1;
    uint64_t received = 0;
    uint32_t tries = 0;
    bool ending = false;
    Result result;
    while (true) {
        Event event = readBlock(BLOCK_TIMEOUT_US);
        if (event == CANCEL) {
            m_sink.abort();
            return CANCELLED;
        }
        if (event == SILENCE || event == DAMAGED) {
            if (event == DAMAGED) purge();
            if (++tries >= BLOCK_TRIES) {
                result = event == SILENCE ? TIMEOUT : PROTOCOL_ERROR;
                break;
            }
            send(received ? NAK : START);
            continue;
        }
        if (event == END) {
            // The first one is refused, a damaged block can look like an end
            if (!ending) {
                ending = true;
                send(NAK);
                continue;
            }
            if (size != Sink::UNKNOWN_SIZE && received < size) {
                result = PROTOCOL_ERROR;
                break;
            }
            if (!m_sink.end()) {
                cancel();
                return REJECTED;
            }
            send(ACK);
            send(START);
            return OK;
        }
        ending = false;
        if (m_number == (uint8_t) (expected - 1)) {
            // Repeated, our reply was lost
            tries++;
            send(ACK);
            if (expected == 1 && !received) send(START);
            if (tries < BLOCK_TRIES) continue;
            result = PROTOCOL_ERROR;
            break;
        }
        if (m_number != expected) {
            result = PROTOCOL_ERROR;
            break;
        }
        // The last block comes filled up
        uint32_t length = size - received < m_length ? size - received : m_length;
        if (length && !m_sink.data(m_block, length)) {
            result = REJECTED;
            break;
        }
        received += length;
        expected++;
        tries = 0;
        send(ACK);
    }
    m_sink.abort();
    cancel();
    return result;
}
