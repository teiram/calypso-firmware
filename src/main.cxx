#include <cstdio>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "Configuration.h"
#include "SPIDevice.h"
#include "JTAG.h"
#include "DB9Joystick.h"
#include "Button.h"
#include "SPISDCard.h"
#include "Service.h"
#include "PS2Keyboard.h"
#include "PS2Mouse.h"
#include "mist/MistService.h"
#include "USBService.h"
#include "midi/I2SAudioTarget.h"
#include "midi/SampleBankPlayer.h"
#include "midi/MIDIService.h"
#include "midi/MidiPlayerService.h"
#include "Util.h"
#include "serial/SerialService.h"
#include "tape/TapeService.h"
#include "tape/TzxTapeParser.h"
#include "tape/TapTapeParser.h"
#include "tape/C64TapParser.h"
#include "tape/Apple1BinParser.h"
#include "tape/MzfTapeParser.h"
#include "tape/WavTapeParser.h"

using namespace calypso;

SPIDevice spi(spi0, Configuration::GPIO_SPI_SCK, Configuration::GPIO_SPI_MISO, Configuration::GPIO_SPI_MOSI);

JTAG jtag(Configuration::GPIO_JTAG_TDO, Configuration::GPIO_JTAG_TDI,
    Configuration::GPIO_JTAG_TCK, Configuration::GPIO_JTAG_TMS);

DB9Joystick joystick;

SPISDCard sdcard(spi, Configuration::GPIO_SD_SEL, Configuration::GPIO_MIST_DMODE);

uint8_t kbdBuffer[8];
CircularBuffer<uint8_t> kbdFifo(kbdBuffer, 8);
PIOContext kbdPio = {
    .sm = 0,
    .fifo = &kbdFifo
};
PS2Keyboard keyboard(kbdPio, kbdFifo, Configuration::GPIO_PS2_CLK1);

uint8_t mouseBuffer[8];
CircularBuffer<uint8_t> mouseFifo(mouseBuffer, 8);
PIOContext mousePio = {
    .sm = 1,
    .fifo = &mouseFifo
};
PS2Mouse mouse(mousePio, mouseFifo, Configuration::GPIO_PS2_CLK2);

PIOContext* pioContexts[] = {&kbdPio, &mousePio};

USBService usbService;

Button userButton(Configuration::GPIO_USER_BUTTON);
MistService mistService(Configuration::GPIO_MIST_USERIO, Configuration::GPIO_MIST_DATAIO,
    Configuration::GPIO_MIST_OSD, Configuration::GPIO_MIST_DMODE);


I2SAudioTarget i2sAudioTarget(Configuration::MIDI_SAMPLE_FREQ, 
    Configuration::GPIO_I2S_BASE, Configuration::GPIO_I2S_DATA, 0);

// The synth engine. It is static storage on purpose: the player owns tens of kilobytes of
// voice and reverb state that cannot live on the small main stack. WaveTablePlayer and
// SquareWavePlayer are kept as alternatives.
static SampleBankPlayer midiPlayer(i2sAudioTarget);
MIDIService midiService(i2sAudioTarget, midiPlayer);
MidiPlayerService midiPlayerService(midiService);

PulseRenderer::Transition tapeTransitionBuffer[TapeService::TAPE_TRANSITION_BUFFER_SIZE];
ConcurrentCircularBuffer transitionBuffer(tapeTransitionBuffer, TapeService::TAPE_TRANSITION_BUFFER_SIZE);
PulseRenderer pulseRenderer(transitionBuffer, 
    Configuration::GPIO_TAPE_OUTPUT,
    false, false);
TapeService tapeService(pulseRenderer, Configuration::GPIO_TAPE_MOTOR);

SerialPort serialPort(uart0, Configuration::GPIO_SERIAL_RX);
SerialService serialService(serialPort, usbService, tapeService, midiPlayerService);

TzxTapeParser tzxTapeParser;
TapTapeParser tapTapeParser;
C64TapParser c64TapParser;
Apple1BinParser apple1BinParser;
MzfTapeParser mzfTapeParser;
WavTapeParser wavTapeParser;

#if 0
static void device_init() {
    printf("Initializing devices under core1\n");
    keyboard.init();
    mouse.init();
    printf("Devices initialized\n");
}
#endif

int main() {
    // The wavetable mixer needs the headroom: at the default 125 MHz a full
    // 64-voice block cannot be rendered inside its 2.7 ms budget. This must come
    // before stdio_init_all() and every other peripheral init, because clk_sys
    // (and clk_peri) divide the UART, SPI and PIO rates.
    // The core voltage goes up first: 1.10 V (default) is marginal at 250 MHz.
    vreg_set_voltage(VREG_VOLTAGE_1_15);
    sleep_ms(10);
    set_sys_clock_khz(250000, false);

    stdio_init_all();

    Service::registerService(&usbService);
    Service::registerService(&mistService);
    Service::registerService(&tapeService);
    Service::registerService(&midiPlayerService);
    Service::registerService(&serialService);
    spi.init();
    
    //Multicore initialization only works from cold reset
    //for some unknown reason
#if 1
    userButton.init();
    keyboard.init();
    mouse.init();
#else
    multicore_reset_core1();
    sleep_ms(100);
    multicore_launch_core1(&device_init);
#endif
#ifdef MIDI_STATS
    midiPlayer.init();
    midiPlayer.benchmark();
#endif
    printf("Initializing services...\n");
    for (int i = 0; i < Service::serviceCount; i++) {
        Service *s = Service::services[i];
        printf("Initializing service %s\n", s->name());
        if (!s->init()) {
            printf("Error initializing service %s", s->name());
        }
    }
    printf(" ...initialization done\n");
    printf("Calypso Firmware main loop starting\n");
    while (true) {
        for (int i = 0; i < Service::serviceCount; i++) {
            Service *s = Service::services[i];
            if (s->needsAttention()) {
                s->attention();
            }
        }
    }
}
