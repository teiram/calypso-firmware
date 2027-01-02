#ifndef OSD_STATUS_H
#define OSD_STATUS_H

#include <inttypes.h>

#ifdef __cplusplus
extern "C" {
#endif

// What the serial commands are doing, on the OSD. Nothing is shown with the cores without one.
// The progress is drawn at once, as the menu is not attended during an upload

#define OSD_STATUS_UNKNOWN UINT64_MAX

#define OSD_STATUS_WIDTH 28
// The start and the end of a path that does not fit in a line
void osd_status_shorten(char output[OSD_STATUS_WIDTH + 1], const char *path);

void osd_status_progress(const char *path, uint64_t done, uint64_t total);
void osd_status_message(const char *title, const char *first, const char *second);

// The same, and it goes away after a while. The menu comes back if it was open
void osd_status_result(const char *title, const char *first, const char *second);

// Stays until the user closes it, up to 5 lines of 28 characters. closed can be NULL, it is not
// called when something else takes the OSD. Returns 0 if it cannot be shown
typedef void (*osd_status_closed_t)(int accepted);
int osd_status_dialog(const char *title, const char *text, osd_status_closed_t closed);

// The same with yes and no, no by default
int osd_status_confirm(const char *title, const char *text, osd_status_closed_t closed);

// Nobody waits for the answer any more. If nothing else takes the OSD, osd_status_abandoned
// is true and osd_status_restore brings back what was under the dialog
void osd_status_close_dialog(void);
int osd_status_abandoned(void);
void osd_status_restore(void);

// The menu has to read its list of files again
void osd_status_card_changed(void);

// Another one has the OSD now
void osd_status_forget(void);

#ifdef __cplusplus
}
#endif
#endif //OSD_STATUS_H
