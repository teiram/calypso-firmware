#include "SerialService.h"
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "pico/stdio.h"
#include "pico/stdio_uart.h"
#include "pico/time.h"
#include "tape/TapeService.h"
#include "midi/MidiPlayerService.h"
#include "mist/midireceiver.h"
#include "mist/mounted.h"
#include "mist/launcher.h"
#include "mist/osd_status.h"
extern "C" {
#include "mist-firmware/FatFs/ff.h"
void MCUReset();
extern const char version[];     // starts with $VER:
}

using namespace calypso;

// For the callbacks of the OSD
static SerialService *instance;

SerialService::SerialService(SerialPort &port, Service &usb, TapeService &tape, MidiPlayerService &midiPlayer):
    m_port(port),
    m_usb(usb),
    m_tape(tape),
    m_midiPlayer(midiPlayer),
    m_tree(idleCallback, this),
    m_removePath{},
    m_ready(false),
    m_baudrate(SerialPort::CONSOLE_BAUDRATE),
    m_lastCommand(0),
    m_length(0) {}

const char *SerialService::name() {
    return NAME;
}

bool SerialService::init() {
    instance = this;
    m_ready = m_port.init();
    return m_ready;
}

void SerialService::cleanup() {}

bool SerialService::needsAttention() {
    return m_ready && (m_port.available() || osd_status_abandoned()
        || (m_baudrate != SerialPort::CONSOLE_BAUDRATE && time_us_32() - m_lastCommand > BAUDRATE_IDLE_US));
}

void SerialService::attention() {
    if (osd_status_abandoned()) osd_status_restore();
    if (!m_port.available()) {
        if (m_baudrate == SerialPort::CONSOLE_BAUDRATE || time_us_32() - m_lastCommand <= BAUDRATE_IDLE_US) return;
        // Nobody talks at this speed any more
        m_baudrate = SerialPort::CONSOLE_BAUDRATE;
        m_port.setBaudrate(m_baudrate);
        m_length = 0;
        return;
    }
    while (m_port.available()) {
        int value = m_port.read(0);
        if (value < 0) return;
        if (value == '\r' || value == '\n') {
            bool complete = m_length < LINE_SIZE;
            m_line[complete ? m_length : 0] = 0;
            m_length = 0;
            if (m_line[0]) execute(m_line);
            return;
        }
        // A line that is too long is dropped whole
        if (m_length < LINE_SIZE - 1) m_line[m_length++] = value;
        else m_length = LINE_SIZE;
    }
}

void SerialService::execute(char *line) {
    char *argument = strchr(line, ' ');
    if (argument) {
        *argument++ = 0;
        while (*argument == ' ') argument++;
    } else {
        argument = line + strlen(line);
    }
    // These use the screen, and the question of rm disappears
    for (const char *command : {"rx", "run", "rm", "reset", "dialog"}) {
        if (!strcmp(line, command)) cancelRemove();
    }
    if (!strcmp(line, "rx")) receive(argument);
    else if (!strcmp(line, "ls")) list(absolute(argument));
    else if (!strcmp(line, "rm")) askRemove(absolute(argument));
    else if (!strcmp(line, "crc")) crc(absolute(argument));
    else if (!strcmp(line, "run")) run(absolute(argument));
    else if (!strcmp(line, "reset")) reset(argument);
    else if (!strcmp(line, "version")) printf("VERSION %s\n", version + 5);
    else if (!strcmp(line, "dialog")) dialog(argument);
    else if (!strcmp(line, "baud")) setBaudrate(argument);
    else if (!strcmp(line, "echo")) printf("%s\n", argument);
    else {
        printf("Commands: rx [folder], ls [folder], rm <path>, crc <file>, run <file>, reset [core], version, dialog <text>, baud <rate>, echo <text>\n");
        return;
    }
    m_lastCommand = time_us_32();
}

// The core waits while this runs: nobody else uses the card, and its requests are attended later
void SerialService::receive(const char *folder) {
    if (m_tape.playing()) m_tape.stop();
    if (m_midiPlayer.playing()) m_midiPlayer.stop();
    midi_stop();
    mounted_sync();
    m_upload.setFolder(folder);
    printf("ready to receive\n");
    stdio_flush();
    // The messages of the USB drivers would mix with the protocol
    stdio_set_driver_enabled(&stdio_uart, false);
    m_port.flushInput();
    YmodemReceiver receiver(*this, m_upload);
    YmodemReceiver::Result result = receiver.receive();
    // Let the program of the sender finish
    uint32_t start = time_us_32();
    while (time_us_32() - start < 500000) idle();
    m_port.flushInput();
    stdio_set_driver_enabled(&stdio_uart, true);
    if (m_upload.files()) osd_status_card_changed();
    const char *reason = m_upload.error() ? m_upload.error() : receiver.describe(result);
    if (result == YmodemReceiver::OK) {
        char text[32];
        snprintf(text, sizeof(text), "%lu file%s received", (unsigned long) m_upload.files(), m_upload.files() == 1 ? "" : "s");
        char name[OSD_STATUS_WIDTH + 1];
        osd_status_shorten(name, absolute(m_upload.folder()));
        if (m_upload.files()) osd_status_result("Upload", text, name);
        printf("RX OK files=%lu\n", (unsigned long) m_upload.files());
        return;
    }
    // Nothing to tell on the screen when no file arrived
    if (m_upload.path()[0]) showError("Upload failed:", reason);
    printf("RX ERROR files=%lu %s: %s\n", (unsigned long) m_upload.files(), m_upload.path(), reason);
}

void SerialService::crc(const char *path) {
    FIL file;
    UINT done;
    static uint8_t data[512];
    uint32_t value = 0;
    if (f_open(&file, path, FA_READ) != FR_OK) {
        printf("CRC ERROR cannot open %s\n", path);
        return;
    }
    FRESULT result;
    while ((result = f_read(&file, data, sizeof(data), &done)) == FR_OK && done) {
        value = UploadFile::crc32(value, data, done);
        idle();
    }
    if (result == FR_OK) printf("CRC OK %08lx %llu\n", (unsigned long) value, (unsigned long long) f_size(&file));
    else printf("CRC ERROR reading %s\n", path);
    f_close(&file);
}

void SerialService::run(const char *path) {
    if (m_tape.playing()) m_tape.stop();
    if (m_midiPlayer.playing()) m_midiPlayer.stop();
    const char *error = launch_core(path);
    if (error) {
        showError("Cannot start the core:", error);
        printf("RUN ERROR %s: %s\n", path, error);
        return;
    }
    printf("RUN OK %s\n", path);
}

// The paths count from the root, with or without the first slash
const char *SerialService::absolute(const char *path) {
    snprintf(m_path, sizeof(m_path), "%s%s", *path == '/' ? "" : "/", path);
    return m_path;
}

void SerialService::showError(const char *what, const char *reason) {
    char text[80];
    snprintf(text, sizeof(text), "%s\n\n%s", what, reason);
    osd_status_dialog("Error", text, nullptr);
}

static void dialogClosed(int) {
    printf("DIALOG CLOSED\n");
}

// \\n starts a new line
void SerialService::dialog(char *text) {
    char *output = text;
    for (const char *input = text; *input; input++) {
        if (input[0] == '\\' && input[1] == 'n') {
            *output++ = '\n';
            input++;
        } else {
            *output++ = *input;
        }
    }
    *output = 0;
    if (!*text) printf("DIALOG ERROR no text\n");
    else if (osd_status_dialog("Message", text, dialogClosed)) printf("DIALOG OK\n");
    else printf("DIALOG ERROR the text is too long or the core has no OSD\n");
}

void SerialService::reset(const char *what) {
    if (!strcmp(what, "core")) {
        printf(reset_core() ? "RESET OK\n" : "RESET ERROR the core has no reset\n");
        return;
    }
    // Not the whole board because of a mistake
    if (*what) {
        printf("RESET ERROR unknown option\n");
        return;
    }
    mounted_sync();
    printf("RESET OK\n");
    stdio_flush();
    m_port.drain();
    MCUReset();
    while (true);
}

void SerialService::idleCallback(void *service) {
    static_cast<SerialService *>(service)->idle();
}

void SerialService::list(const char *path) {
    const char *error = CardTree::list(path, idleCallback, this);
    if (error) printf("LS ERROR %s: %s\n", path, error);
}

// Only the user can say yes, at the board
void SerialService::askRemove(const char *path) {
    char name[OSD_STATUS_WIDTH + 1];
    char text[120];
    strcpy(m_removePath, path);
    const char *error = m_tree.check(m_removePath);
    if (!error) {
        osd_status_shorten(name, path);
        snprintf(text, sizeof(text), "Delete from the SD card?\n\n%s\n%lu file%s, %lu KB", name,
            (unsigned long) m_tree.files(), m_tree.files() == 1 ? "" : "s",
            (unsigned long) ((m_tree.bytes() + 1023) / 1024));
        if (!osd_status_confirm("Delete", text, [](int accepted) { instance->answerRemove(accepted); })) error = "the core has no OSD";
    }
    if (error) {
        printf("RM ERROR %s: %s\n", m_removePath, error);
        m_removePath[0] = 0;
    } else {
        printf("RM WAIT\n");
    }
}

void SerialService::cancelRemove() {
    if (!m_removePath[0]) return;
    m_removePath[0] = 0;
    osd_status_close_dialog();
    printf("RM CANCELLED\n");
}

// Called by the menu, that waits until the end
void SerialService::answerRemove(bool accepted) {
    if (!accepted) {
        m_removePath[0] = 0;
        printf("RM CANCELLED\n");
        return;
    }
    if (m_tape.playing()) m_tape.stop();
    if (m_midiPlayer.playing()) m_midiPlayer.stop();
    osd_status_message("Delete", "Deleting", "");
    const char *error = m_tree.remove(m_removePath);
    osd_status_card_changed();
    if (error) {
        showError("Cannot delete:", error);
        printf("RM ERROR %s: %s\n", m_removePath, error);
    } else {
        char text[32];
        snprintf(text, sizeof(text), "%lu file%s deleted", (unsigned long) m_tree.files(), m_tree.files() == 1 ? "" : "s");
        osd_status_result("Delete", text, "");
        printf("RM OK files=%lu\n", (unsigned long) m_tree.files());
    }
    m_removePath[0] = 0;
}

void SerialService::setBaudrate(const char *value) {
    uint32_t baudrate = strtoul(value, nullptr, 10);
    if (baudrate < MIN_BAUDRATE || baudrate > MAX_BAUDRATE) {
        printf("BAUD ERROR\n");
        return;
    }
    printf("BAUD OK %lu\n", (unsigned long) baudrate);
    stdio_flush();
    m_port.setBaudrate(baudrate);
    m_baudrate = baudrate;
}

int SerialService::read(uint32_t timeoutUs) {
    return m_port.read(timeoutUs);
}

void SerialService::write(const uint8_t *data, size_t len) {
    m_port.write(data, len);
}

void SerialService::idle() {
    if (m_upload.active()) osd_status_progress(m_upload.path(), m_upload.received(), m_upload.size());
    m_usb.attention();
}
