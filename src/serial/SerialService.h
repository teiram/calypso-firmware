#ifndef SERIALSERVICE_H
#define SERIALSERVICE_H

#include "Service.h"
#include "SerialPort.h"
#include "YmodemReceiver.h"
#include "UploadFile.h"
#include "CardTree.h"

namespace calypso {

class TapeService;
class MidiPlayerService;

// Commands through the serial console, a line each:
//   rx [folder]     receive files with YMODEM
//   crc <file>      CRC32 and size of a file
//   ls [folder]     list of files
//   rm <path>       delete a file or a folder, if the user says yes on the screen
//   run <file>      start an RBF or ARC file
//   reset           restart the board
//   reset core      reset the machine, with the same core and disks
//   version         version of the firmware
//   dialog <text>   show a text until the user closes it
//   baud <rate>     change the speed until the line is idle for a while
//   echo <text>     answer the same text, to test the speed
class SerialService : public Service, private YmodemReceiver::Link {
public:
    SerialService(SerialPort &port, Service &usb, TapeService &tape, MidiPlayerService &midiPlayer);
    const char *name() override;
    bool init() override;
    void cleanup() override;
    bool needsAttention() override;
    void attention() override;
    // The user answered the question of rm
    void answerRemove(bool accepted);
private:
    static constexpr const char *NAME = "SerialService";
    static constexpr uint32_t LINE_SIZE = 300;
    static constexpr uint32_t MIN_BAUDRATE = 9600;
    static constexpr uint32_t MAX_BAUDRATE = 3000000;
    static constexpr uint32_t BAUDRATE_IDLE_US = 10000000;

    int read(uint32_t timeoutUs) override;
    void write(const uint8_t *data, size_t len) override;
    void idle() override;

    void execute(char *line);
    void receive(const char *folder);
    void crc(const char *path);
    void list(const char *path);
    void askRemove(const char *path);
    void cancelRemove();
    static void idleCallback(void *service);
    void run(const char *path);
    void reset(const char *what);
    void dialog(char *text);
    void showError(const char *what, const char *reason);
    const char *absolute(const char *path);
    void setBaudrate(const char *value);

    SerialPort &m_port;
    Service &m_usb;
    TapeService &m_tape;
    MidiPlayerService &m_midiPlayer;
    UploadFile m_upload;
    CardTree m_tree;
    char m_removePath[LINE_SIZE + 1];
    bool m_ready;
    uint32_t m_baudrate;
    uint32_t m_lastCommand;
    uint32_t m_length;
    char m_line[LINE_SIZE];
    char m_path[LINE_SIZE + 1];
};

}
#endif //SERIALSERVICE_H
