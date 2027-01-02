#ifndef LAUNCHER_H
#define LAUNCHER_H

#ifdef __cplusplus
extern "C" {
#endif

// Start a core from an RBF or ARC file, absolute path, as the menu does. Returns what is wrong
// with the file, or NULL. Restarts the board if the FPGA cannot be configured
const char *launch_core(const char *path);

// Press the reset button of the machine. Returns 0 if the core has none
int reset_core(void);

#ifdef __cplusplus
}
#endif
#endif //LAUNCHER_H
