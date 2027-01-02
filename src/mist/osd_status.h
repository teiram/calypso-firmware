#ifndef OSD_STATUS_H
#define OSD_STATUS_H

#include <inttypes.h>

#ifdef __cplusplus
extern "C" {
#endif

// What the serial commands are doing, on the OSD. Nothing is shown with the cores without one.
// The progress is drawn at once, as the menu is not attended during an upload

#define OSD_STATUS_UNKNOWN UINT64_MAX

void osd_status_progress(const char *name, uint64_t done, uint64_t total);
void osd_status_message(const char *title, const char *first, const char *second);

// The same, and it goes away after a while. The menu comes back if it was open
void osd_status_result(const char *title, const char *text);
int osd_status_expired(void);
void osd_status_restore(void);

// Stays until the user closes it, up to 5 lines of 28 characters. closed can be NULL, it is not
// called when something else takes the OSD. Returns 0 if it cannot be shown
typedef void (*osd_status_closed_t)(void);
int osd_status_dialog(const char *title, const char *text, osd_status_closed_t closed);

// Another one has the OSD now
void osd_status_forget(void);

#ifdef __cplusplus
}
#endif
#endif //OSD_STATUS_H
