#ifndef NOVASHOP_TORRENT_DOWNLOAD_H
#define NOVASHOP_TORRENT_DOWNLOAD_H

#include "online.h"
#include "torrent.h"

#include <stdatomic.h>

typedef struct {
    torrent_meta meta;
    peer_addr peers[80];
    int peer_count;
    const OnlineResult *result;
    char work[512];
    char error[256];
    int selected;
    atomic_bool cancel;
    atomic_bool done;
    atomic_int_fast64_t bytes_written;
} TorrentDownload;

int torrent_create_workspace(TorrentDownload *job, const char *parent);
int torrent_prepare(TorrentDownload *job);
int torrent_transfer(TorrentDownload *job, const char *directory);
void torrent_cleanup(TorrentDownload *job);

#endif
