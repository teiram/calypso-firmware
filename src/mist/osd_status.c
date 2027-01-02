#include "osd_status.h"
#include <stdio.h>
#include <string.h>
#include "hardware.h"
#include "mist-firmware/menu.h"
#include "mist-firmware/osd.h"
#include "mist-firmware/user_io.h"

#define WIDTH 28
#define CELLS 24
#define RESULT_MS 2000
#define DIALOG_LINES 5     // the rest of the 8 are for the button

static char shown;          // our window is on the OSD
static char over_menu;      // and the menu was open
static unsigned long expires;
static char dialog_open;    // a dialog waits for its OK
static osd_status_closed_t dialog_closed;

static int available(void) {
    switch (user_io_core_type()) {
        case CORE_TYPE_8BIT:
            return user_io_is_8bit_with_config_string();
        case CORE_TYPE_MIST:
        case CORE_TYPE_MIST2:
        case CORE_TYPE_MINIMIG:
        case CORE_TYPE_MINIMIG2:
        case CORE_TYPE_ARCHIE:
            return 1;
        default:
            return 0;
    }
}

// The font has the first 128 characters, and a name can have any
static void line(int number, const char *text) {
    char buffer[WIDTH + 2] = " ";
    int i;
    for (i = 0; i < WIDTH && text[i]; i++) {
        unsigned char c = text[i];
        buffer[i + 1] = c < 128 ? c : '_';
    }
    buffer[i + 1] = 0;
    OsdWrite((OsdLines() - 8) / 2 + number, buffer, 0, 0);
}

static void clear(void) {
    for (int i = 0; i < OsdLines(); i++) OsdWrite(i, "", 0, 0);
}

// Under a dialog of ours that is still open there can be a menu or nothing
static void take_osd(void) {
    if (!shown && !dialog_open) over_menu = user_io_osd_is_visible();
    dialog_open = 0;
    expires = 0;
    if (!over_menu) OsdEnable(0);
}

static void open_window(const char *title) {
    take_osd();
    shown = 1;
    OsdSetTitle((char *) title, 0);
    clear();
}

void osd_status_progress(const char *name, uint64_t done, uint64_t total) {
    static char current[64];
    static int last;
    char text[40];
    if (!available()) return;

    if (!shown || expires || strncmp(current, name, sizeof(current) - 1)) {
        open_window("Upload");
        strncpy(current, name, sizeof(current) - 1);
        last = -1;
        line(1, "Receiving");
        line(2, name);
    }
    int step = total == OSD_STATUS_UNKNOWN ? done >> 14 : total ? done * 50 / total : 50;
    if (step == last) return;
    last = step;
    if (total == OSD_STATUS_UNKNOWN) {
        snprintf(text, sizeof(text), "%lu KB", (unsigned long) (done >> 10));
    } else {
        int cells = step * CELLS / 50;
        text[0] = '[';
        for (int i = 0; i < CELLS; i++) text[i + 1] = i < cells ? '\x7f' : '\x19';
        strcpy(text + CELLS + 1, "]");
        line(4, text);
        snprintf(text, sizeof(text), "%d%% of %lu KB", step * 2, (unsigned long) ((total + 1023) >> 10));
    }
    line(5, text);
}

void osd_status_message(const char *title, const char *first, const char *second) {
    if (!available()) return;
    open_window(title);
    line(2, first);
    line(4, second);
}

void osd_status_result(const char *title, const char *text) {
    if (!available()) return;
    osd_status_message(title, text, "");
    expires = GetTimer(RESULT_MS);
}

static char close_dialog(uint8_t option) {
    dialog_open = 0;
    if (dialog_closed) dialog_closed();
    return 0;
}

// Break the text in lines at the spaces, 0 if it does not fit
static int wrap(char *output, const char *text) {
    int lines = 1;
    while (*text) {
        int length = 0, space = 0;
        while (text[length] && text[length] != '\n' && length <= WIDTH) {
            if (text[length] == ' ') space = length;
            length++;
        }
        if (length > WIDTH) length = space ? space : WIDTH;
        if (lines++ > DIALOG_LINES) return 0;
        *output++ = ' ';
        for (int i = 0; i < length; i++) {
            unsigned char c = text[i];
            *output++ = c < 32 || c > 126 ? '_' : c;
        }
        text += length;
        if (*text == ' ' || *text == '\n') text++;
        if (*text) *output++ = '\n';
    }
    *output = 0;
    return 1;
}

int osd_status_dialog(const char *title, const char *text, osd_status_closed_t closed) {
    // The menu draws it later
    static char message[DIALOG_LINES * (WIDTH + 2) + 1];
    char wrapped[sizeof(message)];
    if (!available() || !wrap(wrapped, text)) return 0;
    take_osd();
    shown = 0;
    dialog_open = 1;
    dialog_closed = closed;
    strcpy(message, wrapped);
    DialogBox(message, MENU_DIALOG_OK, close_dialog);
    OsdSetTitle((char *) title, 0);
    OsdEnable(DISABLE_KEYBOARD);
    return 1;
}

int osd_status_expired(void) {
    return expires && CheckTimer(expires);
}

void osd_status_restore(void) {
    osd_status_forget();
    // A dialog that ends at once, the menu draws its page again after it
    if (over_menu) DialogBox("", 0, 0);
    // Unless the menu was opened in the meantime
    else if (!user_io_osd_is_visible()) CloseMenu();
}

void osd_status_forget(void) {
    dialog_open = 0;
    shown = 0;
    expires = 0;
}
