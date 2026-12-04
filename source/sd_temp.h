#ifndef NOVASHOP_SD_TEMP_H
#define NOVASHOP_SD_TEMP_H

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

/* Use the same SD device operation as for the permanent download folders. */
static inline int sd_temp_directory(char *path, size_t cap, const char *parent,
                                    const char *prefix)
{
    unsigned long long stamp = (unsigned long long)time(NULL);
    for (unsigned suffix = 0; suffix < 128; ++suffix) {
        int len = snprintf(path, cap, "%s/%s-%llx-%02x", parent, prefix, stamp, suffix);
        if (len < 0 || (size_t)len >= cap) {
            errno = ENAMETOOLONG;
            break;
        }
        if (mkdir(path, 0777) == 0) return 1;
        if (errno != EEXIST) break;
    }
    if (cap) path[0] = 0;
    return 0;
}
#endif
