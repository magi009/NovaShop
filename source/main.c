#include <switch.h>
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <time.h>
#include <stdint.h>
static PadState pad;
typedef struct {const char *name; time_t start; time_t last_draw; int cancelled;} DownloadView;
typedef struct { FILE *stream; char prefix[512]; size_t prefix_len; int write_error; } DownloadFile;
static int progress(void *p,curl_off_t total,curl_off_t now,curl_off_t u,curl_off_t v){
 DownloadView *d=p;(void)u;(void)v; padUpdate(&pad);
 if(!appletMainLoop() || (padGetButtonsDown(&pad)&HidNpadButton_B)){d->cancelled=1;return 1;}
 time_t t=time(NULL);if(t==d->last_draw)return 0;d->last_draw=t;
 double elapsed=difftime(t,d->start),rate=elapsed>0?(double)now/elapsed:0;
 double pct=total>0?100.0*(double)now/(double)total:0;if(pct>100)pct=100;if(pct<0)pct=0;
 consoleClear();printf("NovaShop | Descarga activa\n\n%s\n\n",d->name);
 if(total>0){printf("[");for(int i=0;i<40;i++)putchar(i<(int)(pct*0.4)?'#':'-');printf("] %.1f%%\n",pct);printf("%.2f / %.2f MiB\n",(double)now/1048576,(double)total/1048576);}
 else printf("%.2f MiB recibidos | Total desconocido\n",(double)now/1048576);
 printf("Velocidad media: %.2f MiB/s\n",rate/1048576);
 if(rate>0&&total>now)printf("Tiempo restante estimado: %.0f s\n",(double)(total-now)/rate);else puts("Tiempo restante: --");
 puts("Destino: sdmc:/switchrom/\nB: cancelar");consoleUpdate(NULL);return 0;
}
static size_t writer(char *ptr, size_t size, size_t count, void *userdata) {
    DownloadFile *file = userdata;
    if (size && count > SIZE_MAX / size) return 0;
    size_t bytes = size * count;
    size_t copied = sizeof file->prefix - file->prefix_len;
    if (copied > bytes) copied = bytes;
    memcpy(file->prefix + file->prefix_len, ptr, copied);
    file->prefix_len += copied;
    size_t written = fwrite(ptr, 1, bytes, file->stream);
    if (written != bytes) file->write_error = errno ? errno : EIO;
    return written;
}

static int safe_name(const char *name) {
    size_t n = strlen(name);
    if (!n || n >= 240 || name[0] == '.' || name[0] == ' ' ||
        name[n - 1] == '.' || name[n - 1] == ' ') return 0;
    const unsigned char *s = (const unsigned char *)name;
    while (*s) {
        unsigned c = *s++;
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7f || strchr("\"*/:<>?\\|", c)) return 0;
            continue;
        }
        unsigned cp, min, tails;
        if (c >= 0xc2 && c <= 0xdf) { cp = c & 0x1f; min = 0x80; tails = 1; }
        else if (c >= 0xe0 && c <= 0xef) { cp = c & 0x0f; min = 0x800; tails = 2; }
        else if (c >= 0xf0 && c <= 0xf4) { cp = c & 0x07; min = 0x10000; tails = 3; }
        else return 0;
        while (tails--) {
            unsigned next = *s++;
            if ((next & 0xc0) != 0x80) return 0;
            cp = (cp << 6) | (next & 0x3f);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) ||
            (cp >= 0x80 && cp <= 0x9f)) return 0;
    }
    return 1;
}

static int supported_url(const char *url) {
    return !strncmp(url, "https://", 8) || !strncmp(url, "http://", 7);
}

static int html_name(const char *name) {
    const char *ext = strrchr(name, '.');
    return ext && (!strcasecmp(ext, ".html") || !strcasecmp(ext, ".htm") ||
                   !strcasecmp(ext, ".xhtml"));
}

static int html_type(const char *type) {
    if (!type) return 0;
    while (*type == ' ' || *type == '\t') ++type;
    size_t n = strcspn(type, "; \t");
    return (n == sizeof "text/html" - 1 && !strncasecmp(type, "text/html", n)) ||
           (n == sizeof "application/xhtml+xml" - 1 && !strncasecmp(type, "application/xhtml+xml", n));
}

static int html_prefix(const DownloadFile *file) {
    const char *p = file->prefix;
    size_t n = file->prefix_len;
    if (n >= 3 && !memcmp(p, "\xef\xbb\xbf", 3)) { p += 3; n -= 3; }
    while (n && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) { ++p; --n; }
    static const char *const tags[] = {"<!doctype html", "<html", "<head", "<body"};
    for (size_t i = 0; i < sizeof tags / sizeof *tags; ++i) {
        size_t len = strlen(tags[i]);
        if (n > len && !strncasecmp(p, tags[i], len) &&
            strchr(" \t\r\n>", p[len]) && p[len]) return 1;
    }
    return 0;
}

static int destination_available(const char *dest) {
    struct stat st;
    if (stat(dest, &st) == 0) {
        puts("El archivo ya existe. No se sobrescribio.");
        return 0;
    }
    if (errno != ENOENT) {
        printf("No se pudo revisar el destino: %s\n", strerror(errno));
        return 0;
    }
    return 1;
}

static int keyboard(char *out,size_t size,const char *header){SwkbdConfig k;Result r=swkbdCreate(&k,0);if(R_FAILED(r))return 0;swkbdConfigMakePresetDefault(&k);swkbdConfigSetHeaderText(&k,header);r=swkbdShow(&k,out,size);swkbdClose(&k);return R_SUCCEEDED(r);}
static void download(const char *url, const char *name) {
    char dest[512];
    char part[] = "sdmc:/switchrom/.novashop-XXXXXX";
    if (!safe_name(name) || !supported_url(url)) {
        puts("URL o nombre invalido.");
        return;
    }
    snprintf(dest, sizeof dest, "sdmc:/switchrom/%s", name);
    if (!destination_available(dest)) return;

    int fd = mkstemp(part);
    if (fd < 0) {
        printf("No se pudo crear el archivo temporal: %s\n", strerror(errno));
        return;
    }
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        int saved = errno;
        close(fd);
        remove(part);
        printf("No se pudo abrir el archivo temporal: %s\n", strerror(saved));
        return;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(f);
        remove(part);
        puts("No se pudo iniciar la descarga.");
        return;
    }
    DownloadFile file = {.stream = f};
    DownloadView view = {.name = name, .start = time(NULL), .last_draw = (time_t)-1};
    int https = !strncmp(url, "https://", 8);
    CURLcode rc;
#define SETOPT(option, value) do { \
    rc = curl_easy_setopt(curl, option, value); \
    if (rc != CURLE_OK) goto finish; \
} while (0)
    SETOPT(CURLOPT_URL, url);
    SETOPT(CURLOPT_WRITEFUNCTION, writer);
    SETOPT(CURLOPT_WRITEDATA, &file);
    SETOPT(CURLOPT_FAILONERROR, 1L);
    SETOPT(CURLOPT_FOLLOWLOCATION, 1L);
    SETOPT(CURLOPT_MAXREDIRS, 5L);
#if LIBCURL_VERSION_NUM >= 0x075500
    SETOPT(CURLOPT_PROTOCOLS_STR, "http,https");
    SETOPT(CURLOPT_REDIR_PROTOCOLS_STR, https ? "https" : "http,https");
#else
    SETOPT(CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    SETOPT(CURLOPT_REDIR_PROTOCOLS, (long)(https ? CURLPROTO_HTTPS : CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    SETOPT(CURLOPT_CONNECTTIMEOUT, 20L);
    SETOPT(CURLOPT_LOW_SPEED_LIMIT, 1L);
    SETOPT(CURLOPT_LOW_SPEED_TIME, 45L);
    SETOPT(CURLOPT_NOPROGRESS, 0L);
    SETOPT(CURLOPT_XFERINFOFUNCTION, progress);
    SETOPT(CURLOPT_XFERINFODATA, &view);
    SETOPT(CURLOPT_SSL_VERIFYPEER, 1L);
    SETOPT(CURLOPT_SSL_VERIFYHOST, 2L);
    rc = curl_easy_perform(curl);
#undef SETOPT

finish:
    ;
    long status = 0;
    char *mime = NULL;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &mime);
    int unexpected_html = !html_name(name) && (html_type(mime) || html_prefix(&file));
    curl_easy_cleanup(curl);
    int close_error = fclose(f) == 0 ? 0 : (errno ? errno : EIO);
    puts("");

    if (view.cancelled) puts("Descarga cancelada por el usuario.");
    else if (file.write_error || close_error)
        printf("No se pudo escribir en la microSD: %s\n", strerror(file.write_error ? file.write_error : close_error));
    else if (rc != CURLE_OK)
        printf("Descarga incompleta: %s (HTTP %ld)\n", curl_easy_strerror(rc), status);
    else if (status != 200) printf("El servidor no entrego el archivo: HTTP %ld.\n", status);
    else if (unexpected_html) puts("El servidor devolvio una pagina web, no el archivo solicitado.");
    else if (destination_available(dest)) {
        if (rename(part, dest) == 0) {
            puts("Descarga completada.");
            return;
        }
        printf("No se pudo guardar el archivo final: %s\n", strerror(errno));
    }
    if (remove(part) != 0) printf("No se pudo limpiar el temporal: %s\n", strerror(errno));
}

static void catalog(void){
 FILE *f=fopen("sdmc:/switch/NovaShop/catalog.tsv","r");if(!f){puts("No existe catalog.tsv");return;}
 static char names[64][240],urls[64][2048];char line[2400];int count=0,selected=0;
 while(count<64&&fgets(line,sizeof line,f)){char *tab=strchr(line,'\t');if(!tab)continue;*tab++=0;tab[strcspn(tab,"\r\n")]=0;
 if (strlen(line) >= sizeof names[0] || strlen(tab) >= sizeof urls[0] ||
     !safe_name(line) || !supported_url(tab)) continue;
 strcpy(names[count], line);
 strcpy(urls[count], tab);
 ++count;
 }
 fclose(f);if(!count){puts("Catalogo vacio");return;}
 int redraw=1;while(appletMainLoop()){if(redraw){consoleClear();printf("NovaShop | Catalogo personal (%d)\n\n",count);int start=selected/12*12;for(int i=start;i<count&&i<start+12;i++)printf("%s %s\n",i==selected?">":" ",names[i]);puts("\nA: descargar | B: volver");redraw=0;}
 padUpdate(&pad);u64 b=padGetButtonsDown(&pad);if(b&HidNpadButton_B)break;if(b&HidNpadButton_Up){selected=(selected+count-1)%count;redraw=1;}if(b&HidNpadButton_Down){selected=(selected+1)%count;redraw=1;}if(b&HidNpadButton_A){consoleClear();download(urls[selected],names[selected]);puts("A: volver al catalogo");while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_A)break;consoleUpdate(NULL);}redraw=1;}consoleUpdate(NULL);}
 consoleClear();
}
int main(void){consoleInit(NULL);padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);Result r=socketInitializeDefault();if(R_FAILED(r)){printf("Socket: %08x\n",r);while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(NULL);}consoleExit(NULL);return 1;}
 if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK){socketExit();consoleExit(NULL);return 1;}
 if(mkdir("sdmc:/switchrom",0777)!=0&&errno!=EEXIST)perror("Carpeta");
 puts("NovaShop v0.4 - backups personales\nA: descargar URL directa | X: catalogo | +: salir\nB: cancelar descarga");while(appletMainLoop()){padUpdate(&pad);u64 b=padGetButtonsDown(&pad);if(b&HidNpadButton_Plus)break;if(b&HidNpadButton_X){catalog();puts("A: URL | X: catalogo | +: salir");}if(b&HidNpadButton_A){char url[2048]={0},name[240]={0};if(keyboard(url,sizeof url,"URL del servidor personal")&&keyboard(name,sizeof name,"Nombre del archivo"))download(url,name);puts("A: otra descarga | +: salir");}consoleUpdate(NULL);}curl_global_cleanup();socketExit();consoleExit(NULL);return 0;}
