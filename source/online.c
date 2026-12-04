#include "online.h"
#include "console_tls.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <curl/curl.h>
#include <expat.h>
#include <json-c/json.h>

const char *const online_sources[SOURCE_COUNT] = {"Knaben / RuTracker", "BT4G", "TorrentFunk"};

typedef struct {
    char *data;
    size_t size;
    size_t limit;
    int (*cancelled)(void);
} Response;

static size_t append_response(char *data, size_t size, size_t count, void *arg) {
    Response *body = arg;
    size_t bytes = size * count;
    if (bytes > body->limit - body->size) return 0;
    char *buffer = realloc(body->data, body->size + bytes + 1);
    if (!buffer) return 0;
    body->data = buffer;
    memcpy(buffer + body->size, data, bytes);
    body->size += bytes;
    buffer[body->size] = 0;
    return bytes;
}

static int transfer_control(void *arg, curl_off_t total, curl_off_t now,
                            curl_off_t up_total, curl_off_t up_now) {
    (void)total; (void)now; (void)up_total; (void)up_now;
    const Response *body = arg;
    return body->cancelled && body->cancelled();
}

static int get(CURL *curl, const char *url, Response *body, char *error, size_t error_size) {
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 18L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "NovaShop/0.4");
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
#ifdef NOVASHOP_CONSOLE
    CURLcode trust = novashop_curl_trust(curl);
    if (trust != CURLE_OK) {
        snprintf(error, error_size, "TLS: %s", curl_easy_strerror(trust));
        return 0;
    }
#endif
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append_response);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, transfer_control);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, body);
    CURLcode status = curl_easy_perform(curl);
    long http = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http);
    if (status == CURLE_OK && http == 200 && body->size) return 1;
    if (status == CURLE_OK) snprintf(error, error_size, "HTTP %ld", http);
    else snprintf(error, error_size, "%s", curl_easy_strerror(status));
    return 0;
}

static void copy_string(char *output, size_t capacity, const char *value) {
    snprintf(output, capacity, "%s", value ? value : "");
}

static void clean_title(char *text) {
    for (; *text; ++text) {
        if ((unsigned char)*text < 32 || (unsigned char)*text == 127) *text = ' ';
    }
}

static void add_result(OnlineResults *results, OnlineResult *item) {
    if (!item->title[0] || results->count == RESULT_LIMIT) return;
    if (strncmp(item->magnet, "magnet:?xt=urn:btih:", sizeof("magnet:?xt=urn:btih:") - 1)) item->magnet[0] = 0;
    if (strncmp(item->torrent_url, "https://", 8)) item->torrent_url[0] = 0;
    if (!item->magnet[0] && !item->torrent_url[0]) return;
    if (item->magnet[0] && !item->hash[0]) {
        const char *hash = item->magnet + strlen("magnet:?xt=urn:btih:");
        if (strspn(hash, "0123456789abcdefABCDEF") == 40) {
            memcpy(item->hash, hash, 40);
            item->hash[40] = 0;
        }
    }
    clean_title(item->title);
    clean_title(item->source);
    for (size_t i = 0; i < results->count; ++i) {
        OnlineResult *previous = &results->items[i];
        if (!item->hash[0] || strcasecmp(previous->hash, item->hash)) continue;
        if (!previous->torrent_url[0]) copy_string(previous->torrent_url, sizeof previous->torrent_url, item->torrent_url);
        if (previous->seeds < item->seeds) previous->seeds = item->seeds;
        if (!previous->bytes) previous->bytes = item->bytes;
        return;
    }
    results->items[results->count++] = *item;
}

static json_object *property(json_object *object, const char *key) {
    json_object *value = NULL;
    json_object_object_get_ex(object, key, &value);
    return value;
}

static const char *json_text(json_object *object, const char *key) {
    return json_object_get_string(property(object, key));
}

static int parse_json(const char *data, size_t source, OnlineResults *results) {
    json_object *root = json_tokener_parse(data);
    if (!root) return 0;
    int knaben = source == 0;
    json_object *items = property(root, knaben ? "hits" : "results");
    if (!items && knaben) items = property(root, "results");
    if (!items && knaben) items = property(property(root, "data"), "hits");
    int valid = json_object_is_type(items, json_type_array);
    if (valid) {
        for (size_t i = 0; i < json_object_array_length(items); ++i) {
            json_object *entry = json_object_array_get_idx(items, i);
            OnlineResult item = {.seeds = -1};
            copy_string(item.title, sizeof item.title, json_text(entry, knaben ? "title" : "name"));
            copy_string(item.hash, sizeof item.hash, json_text(entry, knaben ? "hash" : "infohash"));
            const char *tracker = knaben ? json_text(entry, "tracker") : NULL;
            copy_string(item.source, sizeof item.source, tracker ? tracker : online_sources[source]);
            const char *magnet = json_text(entry, knaben ? "magnetUrl" : "magnet");
            if (!magnet && knaben) magnet = json_text(entry, "magnet");
            if (magnet && strlen(magnet) < sizeof item.magnet)
                copy_string(item.magnet, sizeof item.magnet, magnet);
            copy_string(item.torrent_url, sizeof item.torrent_url, json_text(entry, "torrent_file"));
            item.bytes = json_object_get_int64(property(entry, knaben ? "bytes" : "size_bytes"));
            json_object *seeds = property(entry, knaben ? "seeders" : "seeds");
            if (seeds) item.seeds = json_object_get_int(seeds);
            add_result(results, &item);
        }
    }
    json_object_put(root);
    return valid;
}

typedef struct {
    OnlineResults *results;
    OnlineResult item;
    char *field;
    size_t capacity;
    size_t used;
    unsigned depth;
    int valid;
} Rss;

static void XMLCALL start_element(void *arg, const char *name, const char **attributes) {
    Rss *rss = arg;
    (void)attributes;
    ++rss->depth;
    if (rss->depth == 1) rss->valid = !strcmp(name, "rss");
    if (rss->depth == 3 && !strcmp(name, "item")) {
        rss->item = (OnlineResult){.source = "BT4G", .seeds = -1};
        rss->capacity = 0;
    }
    if (rss->depth != 4) return;
    rss->field = NULL;
    if (!strcmp(name, "title")) {
        rss->field = rss->item.title;
        rss->capacity = sizeof rss->item.title;
    } else if (!strcmp(name, "link")) {
        rss->field = rss->item.magnet;
        rss->capacity = sizeof rss->item.magnet;
    }
    rss->used = 0;
}

static void XMLCALL end_element(void *arg, const char *name) {
    Rss *rss = arg;
    if (rss->depth == 4) rss->field = NULL;
    if (rss->depth == 3 && !strcmp(name, "item") && rss->valid)
        add_result(rss->results, &rss->item);
    --rss->depth;
}

static void XMLCALL text_element(void *arg, const char *text, int length) {
    Rss *rss = arg;
    if (!rss->field) return;
    if ((size_t)length >= rss->capacity - rss->used) {
        rss->field[0] = 0;
        rss->field = NULL;
        return;
    }
    memcpy(rss->field + rss->used, text, (size_t)length);
    rss->used += (size_t)length;
    rss->field[rss->used] = 0;
}

static int parse_rss(Response *body, OnlineResults *results) {
    XML_Parser parser = XML_ParserCreate(NULL);
    if (!parser) return 0;
    size_t previous_count = results->count;
    Rss rss = {.results = results};
    XML_SetUserData(parser, &rss);
    XML_SetElementHandler(parser, start_element, end_element);
    XML_SetCharacterDataHandler(parser, text_element);
    int valid = XML_Parse(parser, body->data, (int)body->size, 1) == XML_STATUS_OK && rss.valid;
    XML_ParserFree(parser);
    if (!valid) results->count = previous_count;
    return valid;
}

int online_search(size_t source, const char *query, OnlineResults *results,
                  int (*cancelled)(void), char *error, size_t error_size) {
    static const char *const endpoints[SOURCE_COUNT] = {
        "https://api.knaben.org/v2/search?q=%s&c=7009000&s=25",
        "https://bt4gprx.com/search?q=%s&orderby=relevance&category=all&p=1&page=rss",
        "https://www.torrentfunk.com/api/search.json?q=%s&category=games&limit=25"
    };
    CURL *curl = curl_easy_init();
    if (!curl) {
        snprintf(error, error_size, "No se pudo iniciar la conexion");
        return 0;
    }
    char *escaped = curl_easy_escape(curl, query, 0);
    char url[512];
    int length = escaped && source < SOURCE_COUNT
        ? snprintf(url, sizeof url, endpoints[source], escaped) : -1;
    curl_free(escaped);
    if (length < 0 || (size_t)length >= sizeof url) {
        curl_easy_cleanup(curl);
        snprintf(error, error_size, "Busqueda invalida");
        return 0;
    }
    Response body = {.limit = 1024 * 1024, .cancelled = cancelled};
    int fetched = get(curl, url, &body, error, error_size);
    curl_easy_cleanup(curl);
    int parsed = fetched && (source == 1 ? parse_rss(&body, results) : parse_json(body.data, source, results));
    if (fetched && !parsed) snprintf(error, error_size, "Respuesta de catalogo inesperada");
    free(body.data);
    return parsed;
}

int online_get_torrent(const char *url, const char *path, int (*cancelled)(void),
                       char *error, size_t error_size) {
    CURL *curl = curl_easy_init();
    if (!curl) {
        snprintf(error, error_size, "No se pudo iniciar la conexion");
        return 0;
    }
    Response body = {.limit = 16 * 1024 * 1024, .cancelled = cancelled};
    int ok = get(curl, url, &body, error, error_size);
    curl_easy_cleanup(curl);
    if (ok && (body.data[0] != 'd' || body.data[body.size - 1] != 'e')) {
        snprintf(error, error_size, "La URL no devolvio un archivo .torrent");
        ok = 0;
    }
    if (ok) {
        FILE *file = fopen(path, "wb");
        if (file) {
            ok = fwrite(body.data, 1, body.size, file) == body.size;
            if (fclose(file)) ok = 0;
            if (!ok) remove(path);
        } else ok = 0;
        if (!ok) snprintf(error, error_size, "No se pudo guardar el .torrent temporal");
    }
    free(body.data);
    return ok;
}
