#include "online_ui.h"
#include "online.h"
#include "torrent_download.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifdef NOVASHOP_S2
#define DOWNLOAD_DIRECTORY "sdmc:/switchrom/Switch2"
#else
#define DOWNLOAD_DIRECTORY "sdmc:/switchrom/Switch1"
#endif

static PadState *menu_pad;
static int interrupted;

static u64 buttons(void) {
    padUpdate(menu_pad);
    return padGetButtonsDown(menu_pad);
}

static int search_cancelled(void) {
    if (!appletMainLoop() || (buttons() & HidNpadButton_B)) interrupted = 1;
    consoleUpdate(NULL);
    return interrupted;
}

static void wait_back(void) {
    puts("\nB: volver");
    while (appletMainLoop()) {
        if (buttons() & HidNpadButton_B) break;
        consoleUpdate(NULL);
    }
}

typedef struct {
    TorrentDownload *job;
    int transfer;
    int success;
} Worker;

static void run_worker(void *arg) {
    Worker *worker = arg;
    worker->success = worker->transfer ? torrent_transfer(worker->job, DOWNLOAD_DIRECTORY)
                                      : torrent_prepare(worker->job);
    atomic_store(&worker->job->done, 1);
}

static int run_job(TorrentDownload *job, int transfer, int64_t total) {
    Worker worker = {.job = job, .transfer = transfer};
    Thread thread;
    atomic_store(&job->cancel, 0);
    atomic_store(&job->done, 0);
    if (R_FAILED(threadCreate(&thread, run_worker, &worker, NULL, 0x40000, 0x2C, -2))) {
        snprintf(job->error, sizeof job->error, "No se pudo crear el hilo de descarga");
        return 0;
    }
    if (R_FAILED(threadStart(&thread))) {
        threadClose(&thread);
        snprintf(job->error, sizeof job->error, "No se pudo iniciar el hilo de descarga");
        return 0;
    }
    time_t start = time(NULL), last_draw = (time_t)-1;
    while (!atomic_load(&job->done)) {
        if (!appletMainLoop() || (buttons() & HidNpadButton_B)) atomic_store(&job->cancel, 1);
        time_t now = time(NULL);
        if (now != last_draw) {
            consoleClear();
            printf("NovaShop | %s\n\n%.70s\n", transfer ? "Descarga BitTorrent" : "Leyendo contenido", job->result->title);
            int64_t written = atomic_load(&job->bytes_written);
            double elapsed = difftime(now, start);
            if (transfer) {
                double rate = elapsed > 0 ? written / elapsed : 0;
                double percent = total > 0 ? 100.0 * written / total : 0;
                printf("\n%.1f%% | %.1f / %.1f MiB | %.2f MiB/s\n",
                       percent, written / 1048576.0, total / 1048576.0, rate / 1048576.0);
                if (rate > 0 && total > written)
                    printf("Tiempo restante estimado: %.0f s\n", (total - written) / rate);
                printf("Destino: %s\n", DOWNLOAD_DIRECTORY);
            }
            puts(atomic_load(&job->cancel) ? "Terminando la operacion..." : "B: cancelar");
            last_draw = now;
        }
        consoleUpdate(NULL);
        svcSleepThread(16000000);
    }
    threadWaitForExit(&thread);
    threadClose(&thread);
    if (atomic_load(&job->cancel) && !(transfer && worker.success)) {
        snprintf(job->error, sizeof job->error, "Operacion cancelada");
        return 0;
    }
    return worker.success;
}

static int is_nup(const char *name) {
    size_t n = strlen(name);
    return n >= 4 && !strcasecmp(name + n - 4, ".nup");
}

static int choose_file(const torrent_meta *meta) {
    int cursor = 0, filtered = 0, redraw = 1;
    while (appletMainLoop()) {
        int indices[MAX_FILES], count = 0;
        for (int i = 0; i < meta->file_count; ++i)
            if (!filtered || is_nup(meta->files[i].path)) indices[count++] = i;
        if (redraw) {
            consoleClear();
            printf("NovaShop | Contenido de %.65s\n\n", meta->name);
            printf("%s | %d archivo(s)\n\n", filtered ? "Solo .nup" : "Todos los formatos", count);
            int start = cursor / 12 * 12;
            for (int row = start; row < count && row < start + 12; ++row) {
                const torrent_file *file = &meta->files[indices[row]];
                printf("%c %.60s | %.1f MiB\n", row == cursor ? '>' : ' ',
                       file->path, file->length / 1048576.0);
            }
            if (!count) puts("El torrent no contiene archivos .nup.");
            if (meta->file_count > 1)
                puts("\nA: descargar archivo | X: carpeta completa | Y: filtro NUP | B: atras");
            else puts("\nA: descargar archivo | Y: filtro NUP | B: atras");
            redraw = 0;
        }

        u64 input = buttons();
        if (input & HidNpadButton_B) return -1;
        if ((input & HidNpadButton_X) && meta->file_count > 1) return -2;
        if ((input & HidNpadButton_A) && count) return indices[cursor];
        if (input & HidNpadButton_Y) {
            filtered = !filtered;
            cursor = 0;
            redraw = 1;
        } else if (count && (input & (HidNpadButton_Up | HidNpadButton_Down))) {
            cursor = (cursor + count + ((input & HidNpadButton_Up) ? -1 : 1)) % count;
            redraw = 1;
        }
        consoleUpdate(NULL);
    }
    return -1;
}

static void open_result(const OnlineResult *result) {
    TorrentDownload *job = calloc(1, sizeof(*job));
    if (!job) {
        consoleClear();
        puts("Memoria insuficiente.");
        wait_back();
        return;
    }
    atomic_init(&job->cancel, 0);
    atomic_init(&job->done, 0);
    atomic_init(&job->bytes_written, 0);
    job->result = result;
    if (!run_job(job, 0, 0)) {
        consoleClear();
        printf("No se pudo obtener el torrent.\n%s\n", job->error);
        wait_back();
    } else {
        int selected = choose_file(&job->meta);
        if (selected != -1) {
            job->selected = selected;
            int64_t size = selected == -2 ? job->meta.total_len : job->meta.files[selected].length;
            int ok = run_job(job, 1, size);
            consoleClear();
            if (ok) printf("Descarga completada.\n%s\n", DOWNLOAD_DIRECTORY);
            else printf("Descarga incompleta.\n%s\n", job->error);
            wait_back();
        }
    }
    torrent_cleanup(job);
    free(job);
}

static void browse_results(OnlineResults *results, const char *query,
                           char errors[SOURCE_COUNT][128]) {
    size_t cursor = 0;
    int redraw = 1;
    while (appletMainLoop()) {
        if (redraw) {
            consoleClear();
            printf("NovaShop | %.66s (%zu)\n\n", query, results->count);
            for (size_t i = 0; i < SOURCE_COUNT; ++i)
                if (errors[i][0]) printf("%s: %s\n", online_sources[i], errors[i]);
            if (!results->count) puts("\nNo se encontraron resultados disponibles.");
            size_t start = cursor / 8 * 8;
            for (size_t i = start; i < results->count && i < start + 8; ++i) {
                const OnlineResult *item = &results->items[i];
                printf("%c %.70s\n   %.40s", i == cursor ? '>' : ' ', item->title, item->source);
                if (item->bytes > 0) printf(" | %.2f GiB", item->bytes / 1073741824.0);
                if (item->seeds >= 0) printf(" | %d seeders", item->seeds);
                puts("");
            }
            puts(results->count ? "\nA: abrir contenido | B: atras" : "\nB: atras");
            redraw = 0;
        }
        u64 input = buttons();
        if (input & HidNpadButton_B) break;
        if (results->count && (input & HidNpadButton_Up)) {
            cursor = (cursor + results->count - 1) % results->count;
            redraw = 1;
        }
        if (results->count && (input & HidNpadButton_Down)) {
            cursor = (cursor + 1) % results->count;
            redraw = 1;
        }
        if (results->count && (input & HidNpadButton_A)) {
            open_result(&results->items[cursor]);
            redraw = 1;
        }
        consoleUpdate(NULL);
    }
}

void online_menu(PadState *pad) {
    menu_pad = pad;
    char query[101] = {0};
    if (!nova_keyboard(query, sizeof query, "Buscar por titulo, formato o Title ID") ||
        query[strspn(query, " \t")] == 0) return;
    OnlineResults *results = calloc(1, sizeof(*results));
    if (!results) {
        consoleClear();
        puts("Memoria insuficiente.");
        wait_back();
        return;
    }
    interrupted = 0;
    char errors[SOURCE_COUNT][128] = {{0}};
    for (size_t i = 0; i < SOURCE_COUNT && !interrupted; ++i) {
        consoleClear();
        printf("Buscando en %s...\nB: cancelar\n", online_sources[i]);
        consoleUpdate(NULL);
        online_search(i, query, results, search_cancelled, errors[i], sizeof errors[i]);
    }
    if (!interrupted) browse_results(results, query, errors);
    free(results);
}

void online_import(PadState *pad, const char *url) {
    menu_pad = pad;
    OnlineResult item = {.title = "Enlace importado"};
    if (!strncmp(url, "magnet:", 7))
        snprintf(item.magnet, sizeof item.magnet, "%s", url);
    else
        snprintf(item.torrent_url, sizeof item.torrent_url, "%s", url);
    open_result(&item);
}
