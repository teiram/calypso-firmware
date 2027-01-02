#ifndef MOUNTED_H
#define MOUNTED_H

#ifdef __cplusplus
extern "C" {
#endif

// Write what is pending of the disk images
void mounted_sync(void);

// True if the core can have the file open as a disk image. Replacing it would make the next
// write of the core land on clusters that belong to another file
int mounted_file(const char *path);

// False if no file of this size can be one of them, to avoid opening each one
int mounted_size(unsigned long long size);

#ifdef __cplusplus
}
#endif
#endif //MOUNTED_H
