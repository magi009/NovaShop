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
#include "ui.h"
static PadState pad;
typedef struct {const char *name; time_t start; time_t last_draw; int cancelled;} DownloadView;
typedef struct { FILE *stream; char prefix[512]; size_t prefix_len; int write_error; } DownloadFile;
static char last_name[240];
static curl_off_t last_now, last_total;
static double last_rate;
static int progress(void *p, curl_off_t total, curl_off_t now, curl_off_t u, curl_off_t v) {
    DownloadView *d=p;
    (void)u;
    (void)v;
    padUpdate(&pad);
    if (!appletMainLoop() || (padGetButtonsDown(&pad)&HidNpadButton_B)) {
        d->cancelled=1;
        return 1;
    }
    last_now=now;
    last_total=total;
    time_t t=time(NULL);
    if(t==d->last_draw)return 0;
    d->last_draw=t;
    double elapsed=difftime(t,d->start);
    last_rate=elapsed>0?(double)now/elapsed:0;
    ui_transfer(d->name,now?"DESCARGANDO":"CONECTANDO AL SERVIDOR",now,total,last_rate,1);
    return 0;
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
        ui_note("El archivo ya existe. No se sobrescribio.");
        return 0;
    }
    if (errno != ENOENT) {
        ui_note("No se pudo revisar el destino: %s", strerror(errno));
        return 0;
    }
    return 1;
}

static int keyboard(char *out,size_t size,const char *header){SwkbdConfig k;Result r=swkbdCreate(&k,0);if(R_FAILED(r))return 0;swkbdConfigMakePresetDefault(&k);swkbdConfigSetHeaderText(&k,header);r=swkbdShow(&k,out,size);swkbdClose(&k);return R_SUCCEEDED(r);}
static void download(const char *url, const char *name) {
    char dest[512];
    char part[] = "sdmc:/switchrom/.novashop-XXXXXX";
    snprintf(last_name,sizeof last_name,"%s",name);
    last_now=last_total=0;
    last_rate=0;
    if (!safe_name(name) || !supported_url(url)) {
        ui_note("URL o nombre invalido.");
        return;
    }
    snprintf(dest, sizeof dest, "sdmc:/switchrom/%s", name);
    if (!destination_available(dest)) return;

    int fd = mkstemp(part);
    if (fd < 0) {
        ui_note("No se pudo crear el archivo temporal: %s", strerror(errno));
        return;
    }
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        int saved = errno;
        close(fd);
        remove(part);
        ui_note("No se pudo abrir el archivo temporal: %s", strerror(saved));
        return;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(f);
        remove(part);
        ui_note("No se pudo iniciar la descarga.");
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
    ui_transfer(name,"CONECTANDO AL SERVIDOR",0,0,0,1);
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

    if (view.cancelled) ui_note("Descarga cancelada por el usuario.");
    else if (file.write_error || close_error)
        ui_note("No se pudo escribir en la microSD: %s", strerror(file.write_error ? file.write_error : close_error));
    else if (rc != CURLE_OK)
        ui_note("Descarga incompleta: %s (HTTP %ld)", curl_easy_strerror(rc), status);
    else if (status != 200) ui_note("El servidor no entrego el archivo: HTTP %ld.", status);
    else if (unexpected_html) ui_note("El servidor devolvio una pagina web, no el archivo solicitado.");
    else if (destination_available(dest)) {
        if (rename(part, dest) == 0) {
            if(last_total<=0)last_total=last_now;
            ui_note("Descarga completada.");
            return;
        }
        ui_note("No se pudo guardar el archivo final: %s", strerror(errno));
    }
    if (remove(part) != 0) {
        size_t used=strlen(ui_message);
        snprintf(ui_message+used,sizeof ui_message-used," / TEMPORAL NO ELIMINADO");
    }
}

static void transfer_result(void) {
    ui_transfer(last_name,ui_message[0]?ui_message:"NO HAY DESCARGAS EN ESTA SESION",last_now,last_total,last_rate,0);
    while(appletMainLoop()) {
        padUpdate(&pad);
        if(padGetButtonsDown(&pad)&HidNpadButton_B)break;
        svcSleepThread(16000000);
    }
}
static void catalog(void) {
    FILE *f=fopen("sdmc:/switch/NovaShop/catalog.tsv","r");
    static char names[64][240],urls[64][2048];
    char line[2400],saved[sizeof ui_message];
    memcpy(saved,ui_message,sizeof saved);
    int count=0,selected=0;
    const int has_catalog=f!=NULL;
    if(f) {
        while(count<64&&fgets(line,sizeof line,f)) {
            char *tab=strchr(line,'\t');
            if(!tab)continue;
            *tab++=0;
            tab[strcspn(tab,"\r\n")]=0;
            if(strlen(line)>=sizeof names[0]||strlen(tab)>=sizeof urls[0]||
                !safe_name(line)||!supported_url(tab))continue;
            strcpy(names[count],line);
            strcpy(urls[count],tab);
            ++count;
        }
        fclose(f);
    }
    if(!count)ui_note(has_catalog?"CATALOGO VACIO":"NO SE ENCONTRO EL CATALOGO");
    int dirty=1;
    while(appletMainLoop()) {
        if(dirty){ui_catalog(names,count,selected);dirty=0;}
        padUpdate(&pad);
        u64 buttons=padGetButtonsDown(&pad);
        if(buttons&HidNpadButton_B)break;
        if(count && buttons&HidNpadButton_Up){selected=(selected+count-1)%count;dirty=1;}
        if(count && buttons&HidNpadButton_Down){selected=(selected+1)%count;dirty=1;}
        if(count && buttons&HidNpadButton_A){
            download(urls[selected],names[selected]);
            transfer_result();
            dirty=1;
        }
        svcSleepThread(16000000);
    }
    if(!count)memcpy(ui_message,saved,sizeof saved);
}
static int startup_error(const char *msg) {
    ui_transfer("NOVASHOP",msg,0,0,0,0);
    while(appletMainLoop()){
        padUpdate(&pad);
        if(padGetButtonsDown(&pad)&(HidNpadButton_B|HidNpadButton_Plus))break;
        svcSleepThread(16000000);
    }
    framebufferClose(&ui_fb);
    return 1;
}
int main(void) {
    padConfigureInput(1,HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    Result r=ui_open();
    if(R_FAILED(r)){
        consoleInit(NULL);
        printf("NovaShop: no se pudo iniciar el video (%08x).\nB: salir\n",r);
        while(appletMainLoop()){
            padUpdate(&pad);
            if(padGetButtonsDown(&pad)&(HidNpadButton_B|HidNpadButton_Plus))break;
            consoleUpdate(NULL);
        }
        consoleExit(NULL);
        return 1;
    }
    r=socketInitializeDefault();
    if(R_FAILED(r)){
        ui_note("NO SE PUDO INICIAR LA RED (%08x)",r);
        return startup_error(ui_message);
    }
    if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK){
        socketExit();
        return startup_error("NO SE PUDO INICIAR EL DESCARGADOR");
    }
    if(mkdir("sdmc:/switchrom",0777)!=0&&errno!=EEXIST)
        ui_note("NO SE PUDO CREAR LA CARPETA: %s",strerror(errno));
    int dirty=1,sel=0;
    while(appletMainLoop()) {
        if(dirty){ui_home(sel,last_name,ui_message);dirty=0;}
        padUpdate(&pad);
        u64 buttons=padGetButtonsDown(&pad);
        if(buttons&HidNpadButton_Plus)break;
        if(buttons&HidNpadButton_Left){sel=(sel+2)%3;dirty=1;}
        if(buttons&HidNpadButton_Right){sel=(sel+1)%3;dirty=1;}
        if((buttons&HidNpadButton_X)||((buttons&HidNpadButton_A)&&sel==1)){
            catalog();dirty=1;
        } else if((buttons&HidNpadButton_Y)||((buttons&HidNpadButton_A)&&sel==2)){
            transfer_result();dirty=1;
        } else if((buttons&HidNpadButton_A)&&sel==0){
            char url[2048]={0},name[240]={0};
            if(keyboard(url,sizeof url,"URL del servidor personal")&&keyboard(name,sizeof name,"Nombre del archivo")){
                download(url,name);
                transfer_result();
            }
            dirty=1;
        }
        svcSleepThread(16000000);
    }
    curl_global_cleanup();
    socketExit();
    framebufferClose(&ui_fb);
    return 0;
}
