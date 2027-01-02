#ifndef SERIALPORT_H
#define SERIALPORT_H

#include <inttypes.h>
#include <stddef.h>
#include "hardware/uart.h"

namespace calypso {

// The console UART with a receive buffer filled by DMA: the MIDI synth and the SD card keep
// the processor busy for longer than the 32 bytes of the UART FIFO last.
class SerialPort {
public:
    static constexpr uint32_t CONSOLE_BAUDRATE = 115200;
    static constexpr uint8_t RING_BITS = 12;
    static constexpr uint32_t RING_SIZE = 1 << RING_BITS;

    SerialPort(uart_inst_t *uart, uint8_t rxGpio);
    bool init();
    void setBaudrate(uint32_t baudrate);
    uint32_t available();
    // -1 when nothing arrives within the timeout
    int read(uint32_t timeoutUs);
    void write(const uint8_t *data, size_t len);
    void flushInput();
    // Wait until everything is sent
    void drain();
    // True when bytes were lost or damaged since the last call to clearErrors
    bool overrun() const { return m_overrun; }
    uint32_t lineErrors();
    void clearErrors();
private:
    uint32_t received();
    void startDma();

    uart_inst_t *m_uart;
    uint8_t m_rxGpio;
    int m_channel;
    uint32_t m_consumed;
    bool m_overrun;
};

}
#endif //SERIALPORT_H
