#ifndef NOVASHOP_ONLINE_H
#define NOVASHOP_ONLINE_H

#include <stddef.h>
#include <stdint.h>

#define SOURCE_COUNT 3
#define RESULT_LIMIT 75
#define ONLINE_URL_SIZE 4096

typedef struct {
    char title[256];
    char source[48];
    char hash[41];
    char magnet[ONLINE_URL_SIZE];
    char torrent_url[ONLINE_URL_SIZE];
    int64_t bytes;
    int seeds;
} OnlineResult;

typedef struct {
    OnlineResult items[RESULT_LIMIT];
    size_t count;
} OnlineResults;

extern const char *const online_sources[SOURCE_COUNT];
int online_search(size_t source, const char *query, OnlineResults *results,
                  int (*cancelled)(void), char *error, size_t error_size);
int online_get_torrent(const char *url, const char *path, int (*cancelled)(void),
                       char *error, size_t error_size);

#endif
