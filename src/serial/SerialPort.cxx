#include "SerialPort.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "pico/time.h"

using namespace calypso;

static uint8_t ring[SerialPort::RING_SIZE] __attribute__((aligned(SerialPort::RING_SIZE)));
static constexpr uint32_t DMA_COUNT = 0xffffffff;
static constexpr uint32_t LINE_ERRORS = UART_UARTRIS_OERIS_BITS | UART_UARTRIS_BERIS_BITS
    | UART_UARTRIS_PERIS_BITS | UART_UARTRIS_FERIS_BITS;

SerialPort::SerialPort(uart_inst_t *uart, uint8_t rxGpio):
    m_uart(uart),
    m_rxGpio(rxGpio),
    m_channel(-1),
    m_consumed(0),
    m_overrun(false) {}

bool SerialPort::init() {
    // The line floats when nothing is connected
    gpio_pull_up(m_rxGpio);
    // From the top: the I2S output takes a fixed channel, the first one, when MIDI starts
    for (int channel = NUM_DMA_CHANNELS - 1; channel > 0; channel--) {
        if (!dma_channel_is_claimed(channel)) {
            dma_channel_claim(channel);
            m_channel = channel;
            break;
        }
    }
    if (m_channel < 0) return false;
    startDma();
    return true;
}

void SerialPort::startDma() {
    dma_channel_abort(m_channel);
    dma_channel_config config = dma_channel_get_default_config(m_channel);
    channel_config_set_transfer_data_size(&config, DMA_SIZE_8);
    channel_config_set_read_increment(&config, false);
    channel_config_set_write_increment(&config, true);
    channel_config_set_ring(&config, true, RING_BITS);
    channel_config_set_dreq(&config, uart_get_dreq(m_uart, false));
    dma_channel_configure(m_channel, &config, ring, &uart_get_hw(m_uart)->dr, DMA_COUNT, true);
    m_consumed = 0;
    clearErrors();
}

void SerialPort::setBaudrate(uint32_t baudrate) {
    uart_tx_wait_blocking(m_uart);
    uart_set_baudrate(m_uart, baudrate);
    flushInput();
}

uint32_t SerialPort::received() {
    return DMA_COUNT - dma_channel_hw_addr(m_channel)->transfer_count;
}

uint32_t SerialPort::available() {
    uint32_t count = received() - m_consumed;
    if (count > RING_SIZE) {
        m_overrun = true;
        m_consumed += count;
        return 0;
    }
    return count;
}

int SerialPort::read(uint32_t timeoutUs) {
    uint32_t start = time_us_32();
    while (!available()) {
        if (time_us_32() - start >= timeoutUs) return -1;
    }
    return ring[m_consumed++ & (RING_SIZE - 1)];
}

void SerialPort::write(const uint8_t *data, size_t len) {
    uart_write_blocking(m_uart, data, len);
}

void SerialPort::flushInput() {
    startDma();
}

void SerialPort::drain() {
    uart_tx_wait_blocking(m_uart);
}

uint32_t SerialPort::lineErrors() {
    return uart_get_hw(m_uart)->ris & LINE_ERRORS;
}

void SerialPort::clearErrors() {
    m_overrun = false;
    uart_get_hw(m_uart)->icr = LINE_ERRORS;
}
