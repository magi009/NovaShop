#include "torrent_download.h"
#include "torrentfs.h"
#include "sd_temp.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define FULL_TORRENT (-2)

static TorrentDownload *active_job;

static int cancelled(void) {
    return atomic_load(&active_job->cancel);
}

static void set_error(TorrentDownload *job, const char *message) {
    snprintf(job->error, sizeof job->error, "%s", message);
}

static int relative_path(const char *path, int nested) {
    const char *component = path;
    for (const char *p = path; ; ++p) {
        unsigned char ch = (unsigned char)*p;
        if (!ch || ch == '/') {
            size_t len = (size_t)(p - component);
            if (!len || component[0] == '.' || p[-1] == '.' || p[-1] == ' ') return 0;
            if (!ch) return 1;
            if (!nested) return 0;
            component = p + 1;
        } else if (ch < 32 || ch == 127 || strchr("\\:*?\"<>|", ch)) {
            return 0;
        }
    }
}

static int collides(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b);
    size_t len = na < nb ? na : nb;
    return !strncasecmp(a, b, len) && (na == nb || (na < nb ? b[len] : a[len]) == '/');
}

static int validate_paths(TorrentDownload *job, int index) {
    int full = index == FULL_TORRENT;
    const torrent_meta *meta = &job->meta;
    if (full && !relative_path(meta->name, 0)) return 0;
    int first = full ? 0 : index;
    int end = full ? meta->file_count : index + 1;
    for (int i = first; i < end; ++i) {
        const char *path = meta->files[i].path;
        if (!relative_path(path, 1)) return 0;
        for (int j = first; j < i; ++j)
            if (collides(path, meta->files[j].path)) return 0;
    }
    return 1;
}

static int check_hash(TorrentDownload *job) {
    if (strlen(job->result->hash) != 40) return 1;
    char actual[41];
    for (size_t i = 0; i < sizeof job->meta.info_hash; ++i)
        snprintf(actual + 2 * i, 3, "%02x", job->meta.info_hash[i]);
    if (!strcasecmp(actual, job->result->hash)) return 1;
    torrent_unload(&job->meta);
    memset(&job->meta, 0, sizeof job->meta);
    set_error(job, "El torrent no coincide con la huella del resultado");
    return 0;
}

int torrent_create_workspace(TorrentDownload *job, const char *parent) {
    if (sd_temp_directory(job->work, sizeof job->work, parent, ".novashop-torrent"))
        return 1;
    snprintf(job->error, sizeof job->error, "No se pudo crear el temporal en la microSD: %s",
             strerror(errno));
    return 0;
}

int torrent_prepare(TorrentDownload *job) {
    active_job = job;
    if (!job->work[0]) {
        set_error(job, "No se preparó el espacio temporal");
        return 0;
    }
    char metadata[560];
    snprintf(metadata, sizeof metadata, "%s/source.torrent", job->work);
    if (job->result->torrent_url[0] &&
        online_get_torrent(job->result->torrent_url, metadata, cancelled, job->error, sizeof job->error)) {
        if (!torrent_load(&job->meta, metadata, job->error, sizeof job->error) && check_hash(job)) return 1;
    }
    if (cancelled() || !job->result->magnet[0]) return 0;
    return !torrent_load_magnet_peers(&job->meta, job->result->magnet,
                                    job->peers, 80, &job->peer_count,
                                    job->error, sizeof job->error) && check_hash(job);
}

static int mkdir_if_needed(const char *path) {
    if (!mkdir(path, 0777)) return 1;
    struct stat info;
    return errno == EEXIST && !stat(path, &info) && S_ISDIR(info.st_mode);
}

static int prepare_parent_directories(char *path, size_t prefix) {
    for (char *p = path + prefix; (p = strchr(p, '/')); ++p) {
        *p = 0;
        int ok = mkdir_if_needed(path);
        *p = '/';
        if (!ok) return 0;
    }
    return 1;
}

static int save_file(TorrentDownload *job, torrentfs *stream, const char *path,
                     int64_t offset, int64_t length) {
    FILE *output = fopen(path, "wb");
    if (!output) {
        set_error(job, "No se pudo escribir en la microSD");
        return 0;
    }
    char buffer[32768];
    int64_t written = 0;
    time_t last_data = time(NULL);
    while (written < length && !cancelled()) {
        int64_t request = length - written;
        if (request > (int64_t)sizeof buffer) request = sizeof buffer;
        int64_t n = torrentfs_read_timeout(stream, offset + written, buffer, request, 250);
        if (n == -2 && difftime(time(NULL), last_data) < 90) continue;
        if (n <= 0) {
            set_error(job, n == -2 ? "Sin piezas disponibles durante 90 s" : "Se interrumpio la lectura del torrent");
            break;
        }
        if (fwrite(buffer, 1, (size_t)n, output) != (size_t)n) {
            set_error(job, "Error de escritura o espacio insuficiente en la microSD");
            break;
        }
        written += n;
        atomic_fetch_add(&job->bytes_written, n);
        last_data = time(NULL);
    }
    int closed = fclose(output);
    if (closed && !job->error[0]) set_error(job, "No se pudo cerrar el archivo en la microSD");
    return !closed && written == length && !cancelled();
}

int torrent_transfer(TorrentDownload *job, const char *directory) {
    active_job = job;
    job->error[0] = 0;
    int selected = job->selected;
    int full = selected == FULL_TORRENT;
    int first = full ? 0 : selected;
    int end = full ? job->meta.file_count : selected + 1;
    if (first < 0 || end > job->meta.file_count || !validate_paths(job, selected)) {
        set_error(job, "El torrent contiene nombres invalidos o en conflicto");
        return 0;
    }
    torrent_file *files = malloc((size_t)(end - first) * sizeof(*files));
    if (!files) {
        set_error(job, "Memoria insuficiente");
        return 0;
    }
    memcpy(files, job->meta.files + first, (size_t)(end - first) * sizeof(*files));
    const char *slash = strrchr(files[0].path, '/');
    const char *name = full ? job->meta.name : (slash ? slash + 1 : files[0].path);
    char destination[768], stage[560], cache[560];
    snprintf(destination, sizeof destination, "%s/%s", directory, name);
    snprintf(stage, sizeof stage, "%s/payload", job->work);
    snprintf(cache, sizeof cache, "%s/cache", job->work);

    struct stat info;
    int ok = mkdir_if_needed(directory);
    if (!ok) set_error(job, "No se pudo crear el destino");
    if (ok && (!stat(destination, &info) || errno != ENOENT)) {
        set_error(job, "El destino ya existe o no esta disponible");
        ok = 0;
    }
    int64_t total = full ? job->meta.total_len : files[0].length;
    struct statvfs space;
    if (ok && !statvfs(directory, &space) && space.f_frsize &&
        (uint64_t)total / space.f_frsize + ((uint64_t)total % space.f_frsize != 0) > space.f_bavail) {
        set_error(job, "Espacio insuficiente en la microSD");
        ok = 0;
    }
    if (ok && full && !mkdir_if_needed(stage)) {
        set_error(job, "No se pudo preparar la carpeta");
        ok = 0;
    }

    torrentfs *stream = NULL;
    if (ok && total) {
        torrentfs_set_ram_stream(1);
        stream = torrentfs_open_meta(&job->meta, job->peers, job->peer_count,
                                     cache, selected, job->error, sizeof job->error);
        ok = stream != NULL;
    }
    for (int i = 0; ok && i < end - first; ++i) {
        char path[840];
        if (full) {
            snprintf(path, sizeof path, "%s/%s", stage, files[i].path);
            if (!prepare_parent_directories(path, strlen(stage) + 1)) {
                set_error(job, "No se pudo crear una subcarpeta");
                ok = 0;
                break;
            }
        } else snprintf(path, sizeof path, "%s", stage);
        ok = save_file(job, stream, path, full ? files[i].offset : 0, files[i].length);
    }
    torrentfs_close(stream);
    free(files);
    if (cancelled()) {
        set_error(job, "Descarga cancelada");
        return 0;
    }
    if (!ok) return 0;
    if (!stat(destination, &info) || errno != ENOENT || rename(stage, destination)) {
        set_error(job, "No se pudo finalizar la descarga en su destino");
        return 0;
    }
    return 1;
}

static void remove_tree(const char *directory) {
    DIR *dir = opendir(directory);
    if (!dir) {
        remove(directory);
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char child[845];
        int n = snprintf(child, sizeof child, "%s/%s", directory, entry->d_name);
        if (n >= 0 && n < (int)sizeof child) remove_tree(child);
    }
    closedir(dir);
    rmdir(directory);
}

void torrent_cleanup(TorrentDownload *job) {
    torrent_unload(&job->meta);
    if (job->work[0]) remove_tree(job->work);
}
