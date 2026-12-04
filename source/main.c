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
#include <dirent.h>
#include <fcntl.h>
#include <sys/statvfs.h>
#include "ui.h"
#include "console_tls.h"
static PadState pad;
typedef struct {const char *name; time_t start; time_t last_draw; int cancelled; uint64_t base;} DownloadView;
typedef struct { uint64_t size; int has_size,has_hash,conflict; unsigned char sha[32]; } DownloadExpected;
enum { STOP_NONE,STOP_SPACE,STOP_LENGTH,STOP_HEADER,STOP_RESTART };
typedef struct Partial Partial;
typedef struct {
    FILE *stream;
    char prefix[512];
    size_t prefix_len;
    int write_error, stopped, has_free, has_length, response, encoded;
    uint64_t accepted, free_bytes, length, base, wire_length;
    uint64_t range_first, range_end, range_total;
    int has_wire_length, has_range, body_ok;
    char etag[256];
    const char *if_range, *prior_url;
    CURL *curl;
    const DownloadExpected *expected;
    const Partial *partial;
    uint64_t flushed;
    int checkpointed,checkpoint_checked;
    Sha256Context hash;
} DownloadFile;
static int parse_size(const char *p,size_t n,uint64_t *out){
    while(n&&(*p==' '||*p=='\t')){++p;--n;}
    while(n&&(p[n-1]=='\r'||p[n-1]=='\n'||p[n-1]==' '||p[n-1]=='\t'))--n;
    if(!n)return 0;
    uint64_t x=0;
    for(size_t i=0;i<n;i++){
        if(p[i]<'0'||p[i]>'9')return 0;
        unsigned d=(unsigned)(p[i]-'0');
        if(x>((uint64_t)INT64_MAX-d)/10)return 0;
        x=x*10+d;
    }
    *out=x;return 1;
}
static int hex_digit(unsigned char c){
    if(c>='0'&&c<='9')return c-'0';
    if(c>='A'&&c<='F')return c-'A'+10;
    if(c>='a'&&c<='f')return c-'a'+10;
    return -1;
}
static int parse_hash(const char *p,unsigned char out[32]){
    if(!p||strlen(p)!=64)return 0;
    for(unsigned i=0;i<32;i++){
        int a=hex_digit((unsigned char)p[i*2]),b=hex_digit((unsigned char)p[i*2+1]);
        if(a<0||b<0)return 0;
        out[i]=(unsigned char)((a<<4)|b);
    }
    return 1;
}
static int download_space(const char *mount,uint64_t *bytes){
    struct statvfs v;
    if(statvfs(mount,&v)!=0)return 0;
    uint64_t unit=v.f_frsize?v.f_frsize:v.f_bsize;
    if(!unit||v.f_bavail>UINT64_MAX/unit)return 0;
    *bytes=v.f_bavail*unit;
    return 1;
}
static int permitted_bytes(DownloadFile *f,uint64_t total){
    if(f->has_free&&total-f->base>f->free_bytes){f->stopped=STOP_SPACE;return 0;}
    if(f->expected&&f->expected->has_size&&total>f->expected->size){f->stopped=STOP_LENGTH;return 0;}
    if(f->has_length&&total>f->length){f->stopped=STOP_LENGTH;return 0;}
    return 1;
}
static int strong_etag(const char *p,size_t n){
    if(n<2||n>=256||p[0]!='"'||p[n-1]!='"')return 0;
    for(size_t i=1;i+1<n;i++)if((unsigned char)p[i]<0x21||
        (unsigned char)p[i]>0x7e||p[i]=='"')return 0;
    return 1;
}
static int parse_range(const char *p,size_t n,DownloadFile *f){
    while(n&&(*p==' '||*p=='\t')){++p;--n;}
    if(n<6||strncasecmp(p,"bytes ",6))return 0;
    p+=6;n-=6;
    const char *dash=memchr(p,'-',n),*end=p+n;
    if(!dash)return 0;
    const char *slash=memchr(dash+1,'/',end-(dash+1));
    if(!slash)return 0;
    return parse_size(p,dash-p,&f->range_first)&&
           parse_size(dash+1,slash-(dash+1),&f->range_end)&&
           parse_size(slash+1,end-(slash+1),&f->range_total)&&
           f->range_first<=f->range_end&&f->range_end<f->range_total;
}
static size_t response_header(char *p,size_t unit,size_t count,void *arg){
    DownloadFile *f=arg;
    if(unit&&count>SIZE_MAX/unit)return 0;
    size_t n=unit*count;
    if(n>=9&&!memcmp(p,"HTTP/",5)){
        const char *space=memchr(p,' ',n);
        f->response=0;f->has_length=0;f->encoded=0;f->has_wire_length=0;
        f->has_range=0;f->body_ok=0;*f->etag=0;
        if(space&&p+n-space>=4&&space[1]>='0'&&space[1]<='9'&&space[2]>='0'&&space[2]<='9'&&space[3]>='0'&&space[3]<='9')
            f->response=(space[1]-'0')*100+(space[2]-'0')*10+space[3]-'0';
        return n;
    }
    if(f->response!=200&&f->response!=206)return n;
    /* Ignore trailing fields after the response headers. */
    if(f->body_ok)return n;
    if(n>15&&!strncasecmp(p,"Content-Length:",15)){
        uint64_t len;
        if(!parse_size(p+15,n-15,&len)||(f->has_wire_length&&f->wire_length!=len)){
            f->stopped=STOP_HEADER;return 0;
        }
        f->wire_length=len;f->has_wire_length=1;
    }else if(n>18&&!strncasecmp(p,"Transfer-Encoding:",18)){
        f->encoded=1;
    }else if(n>14&&!strncasecmp(p,"Content-Range:",14)){
        if(f->has_range||!parse_range(p+14,n-14,f)){
            f->stopped=f->base?STOP_RESTART:STOP_HEADER;return 0;
        }
        f->has_range=1;
    }else if(n>5&&!strncasecmp(p,"ETag:",5)){
        const char *v=p+5,*e=p+n;
        while(v<e&&(*v==' '||*v=='\t'))++v;
        while(v<e&&(e[-1]==' '||e[-1]=='\t'||e[-1]=='\r'||e[-1]=='\n'))--e;
        if(strong_etag(v,e-v)){memcpy(f->etag,v,e-v);f->etag[e-v]=0;}
    }else if((n==2&&p[0]=='\r'&&p[1]=='\n')||(n==1&&p[0]=='\n')){
        if(f->base){
            char *effective=NULL;
            curl_easy_getinfo(f->curl,CURLINFO_EFFECTIVE_URL,&effective);
            if(f->response!=206||!f->has_range||f->range_first!=f->base||
               f->range_end!=f->range_total-1||
               (!f->encoded&&f->has_wire_length&&f->wire_length!=f->range_total-f->base)||
               (f->prior_url&&(!effective||strcmp(effective,f->prior_url)))||
               (f->if_range&&*f->etag&&strcmp(f->if_range,f->etag))){
                f->stopped=STOP_RESTART;return 0;
            }
            f->length=f->range_total;f->has_length=1;
        }else{
            if(f->response!=200||f->has_range){f->stopped=STOP_HEADER;return 0;}
            if(!f->encoded&&f->has_wire_length){f->length=f->wire_length;f->has_length=1;}
        }
        if(f->has_length){
            if(f->expected&&f->expected->has_size&&f->length!=f->expected->size){
                f->stopped=f->base?STOP_RESTART:STOP_LENGTH;return 0;
            }
            if(!permitted_bytes(f,f->length))return 0;
        }
        f->body_ok=1;
    }
    return n;
}

static char last_name[240];
static const char *const platform_path[]={"sdmc:/switchrom","sdmc:/switchrom/Switch 1","sdmc:/switchrom/Switch 2"};
static int active_platform,last_success;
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
    if(now<0||total<0||(uint64_t)now>(uint64_t)INT64_MAX-d->base||
       (uint64_t)total>(uint64_t)INT64_MAX-d->base)return 1;
    last_now=(curl_off_t)d->base+now;
    last_total=total?(curl_off_t)d->base+total:0;
    time_t t=time(NULL);
    if(t==d->last_draw)return 0;
    d->last_draw=t;
    double elapsed=difftime(t,d->start);
    last_rate=elapsed>0?(double)now/elapsed:0;
    ui_transfer(d->name,d->base?"REANUDANDO":now?"DESCARGANDO":"CONECTANDO AL SERVIDOR",last_now,last_total,last_rate,1);
    return 0;
}
static void checkpoint_start(DownloadFile *file);

static size_t writer(char *ptr, size_t size, size_t count, void *userdata) {
    DownloadFile *file = userdata;
    if (size && count > SIZE_MAX / size) return 0;
    size_t bytes = size * count;
    if(!file->body_ok)return bytes;
    if(bytes>(uint64_t)INT64_MAX-file->accepted){file->stopped=STOP_LENGTH;return 0;}
    if(!permitted_bytes(file,file->accepted+bytes))return 0;
    if(!file->checkpoint_checked)checkpoint_start(file);
    size_t copied = sizeof file->prefix - file->prefix_len;
    if (copied > bytes) copied = bytes;
    memcpy(file->prefix + file->prefix_len, ptr, copied);
    file->prefix_len += copied;
    size_t written = fwrite(ptr, 1, bytes, file->stream);
    file->accepted+=written;
    if (written != bytes) file->write_error = errno ? errno : EIO;
    if(written&&file->expected&&file->expected->has_hash)sha256ContextUpdate(&file->hash,ptr,written);
    uint64_t interval=file->flushed==file->base?64*1024:8ULL*1024*1024;
    if(file->checkpointed&&file->accepted-file->flushed>=interval){
        if(fflush(file->stream)!=0||fsync(fileno(file->stream))!=0){file->write_error=errno?errno:EIO;return 0;}
        file->flushed=file->accepted;
    }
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
#include "resume.h"

static void download_attempt(const char *url,const char *name,const DownloadExpected *expected,int allow_resume){
    char dest[512],range[32],if_range[280];
    last_success=0;
    snprintf(ui_destination,sizeof ui_destination,"%s/",platform_path[active_platform]);
    snprintf(last_name,sizeof last_name,"%s",name);
    last_now=last_total=0;
    last_rate=0;
    if(expected&&expected->conflict){ui_note("El tamaño o SHA-256 difiere entre fuentes.");return;}
    if(!safe_name(name)||!supported_url(url)){ui_note("URL o nombre inválido.");return;}
    snprintf(dest,sizeof dest,"%s/%s",platform_path[active_platform],name);
    if(!destination_available(dest))return;

    Partial partial={0};
    partial_paths(&partial,platform_path[active_platform],url,name,expected);
    int resumed=allow_resume&&partial_find(&partial,expected);
    DownloadFile file={.expected=expected,.partial=&partial,.checkpointed=resumed,
                       .checkpoint_checked=resumed,.base=resumed?partial.bytes:0,
                       .accepted=resumed?partial.bytes:0,.flushed=resumed?partial.bytes:0};
    file.has_free=download_space(platform_path[active_platform],&file.free_bytes);
    if(expected&&expected->has_size&&file.has_free&&expected->size-file.base>file.free_bytes){
        ui_note("No hay espacio suficiente en microSD para los datos pendientes.");
        return;
    }
    if(expected&&expected->has_hash)sha256ContextCreate(&file.hash);
    FILE *f=NULL;
    if(resumed){
        ui_transfer(name,"COMPROBANDO DESCARGA GUARDADA",file.base,0,0,1);
        int seed=partial_seed(&partial,&file);
        if(seed<0){ui_note("Cancelado. Se conservó el avance guardado.");return;}
        if(!seed){ui_note("No se pudo leer la descarga guardada.");return;}
        if(expected&&expected->has_hash){
            Sha256Context complete=file.hash;
            unsigned char digest[32];
            sha256ContextGetHash(&complete,digest);
            if((!expected->has_size||expected->size==file.base)&&!memcmp(digest,expected->sha,sizeof digest)){
                if(!destination_available(dest))return;
                if(rename(partial.part,dest)!=0){ui_note("No se pudo recuperar el archivo: %s",strerror(errno));return;}
                partial_remove(partial.meta);
                last_now=last_total=(curl_off_t)file.base;
                last_success=1;
                ui_note("Descarga recuperada · SHA-256 verificado.");
                return;
            }
            if(expected->has_size&&file.base==expected->size){
                if(!partial_clear(&partial)){ui_note("No se pudo retirar el parcial inválido.");return;}
                download_attempt(url,name,expected,0);
                return;
            }
        }
        f=fopen(partial.part,"ab");
        if(!f){ui_note("No se pudo continuar: %s",strerror(errno));return;}
    }else{
        if(!partial_clear(&partial)){ui_note("No se pudo limpiar una descarga anterior.");return;}
        int fd=open(partial.part,O_WRONLY|O_CREAT|O_EXCL,0600);
        if(fd<0){ui_note("No se pudo crear el temporal: %s",strerror(errno));return;}
        f=fdopen(fd,"wb");
        if(!f){
            int saved=errno;close(fd);partial_clear(&partial);
            ui_note("No se pudo abrir el temporal: %s",strerror(saved));return;
        }
    }
    CURL *curl=curl_easy_init();
    if(!curl){
        fclose(f);
        if(!resumed)partial_clear(&partial);
        ui_note("No se pudo iniciar la descarga.");return;
    }
    file.stream=f;file.curl=curl;
    struct curl_slist *request_headers=NULL;
    DownloadView view={.name=name,.start=time(NULL),.last_draw=(time_t)-1,.base=file.base};
    int https = !strncmp(url, "https://", 8);
    CURLcode rc;
#define SETOPT(option, value) do { \
    rc = curl_easy_setopt(curl, option, value); \
    if (rc != CURLE_OK) goto finish; \
} while (0)
    SETOPT(CURLOPT_URL, url);
    SETOPT(CURLOPT_WRITEFUNCTION, writer);
    SETOPT(CURLOPT_WRITEDATA, &file);
    SETOPT(CURLOPT_HEADERFUNCTION, response_header);
    SETOPT(CURLOPT_HEADERDATA, &file);
    SETOPT(CURLOPT_FAILONERROR, 1L);
#if LIBCURL_VERSION_NUM >= 0x073600
    SETOPT(CURLOPT_SUPPRESS_CONNECT_HEADERS,1L);
#endif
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
#ifdef NOVASHOP_CONSOLE
    rc=novashop_curl_trust(curl);
    if(rc!=CURLE_OK)goto finish;
#endif
    SETOPT(CURLOPT_SSL_VERIFYPEER, 1L);
    SETOPT(CURLOPT_SSL_VERIFYHOST, 2L);
    if(resumed){
        snprintf(range,sizeof range,"%llu-",(unsigned long long)file.base);
        SETOPT(CURLOPT_RANGE,range);
        if(*partial.etag){
            file.if_range=partial.etag;file.prior_url=partial.endpoint;
            snprintf(if_range,sizeof if_range,"If-Range: %s",partial.etag);
            request_headers=curl_slist_append(NULL,if_range);
            if(!request_headers){rc=CURLE_OUT_OF_MEMORY;goto finish;}
            SETOPT(CURLOPT_HTTPHEADER,request_headers);
        }
    }
    ui_transfer(name,resumed?"REANUDANDO":"CONECTANDO AL SERVIDOR",file.base,0,0,1);
    rc = curl_easy_perform(curl);
#undef SETOPT

finish:
    ;
    long status = 0;
    char *mime = NULL;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &mime);
    int unexpected_html = !html_name(name) && (html_type(mime) || html_prefix(&file));
    if(file.checkpointed&&file.accepted>file.flushed&&!file.write_error&&
       (fflush(f)!=0||fsync(fileno(f))!=0))file.write_error=errno?errno:EIO;
    int close_error = fclose(f) == 0 ? 0 : (errno ? errno : EIO);
    unsigned char calculated[32];
    int hash_bad=0;
    if(rc==CURLE_OK&&expected&&expected->has_hash){
        sha256ContextGetHash(&file.hash,calculated);
        hash_bad=memcmp(calculated,expected->sha,sizeof calculated)!=0;
    }
    int error=file.write_error?file.write_error:close_error;
    last_now=(curl_off_t)file.accepted;
    if(file.has_length)last_total=(curl_off_t)file.length;
    else if(expected&&expected->has_size)last_total=(curl_off_t)expected->size;

    int interrupted=view.cancelled||rc==CURLE_PARTIAL_FILE||rc==CURLE_OPERATION_TIMEDOUT||
        rc==CURLE_RECV_ERROR||rc==CURLE_SEND_ERROR||rc==CURLE_GOT_NOTHING||
        rc==CURLE_COULDNT_CONNECT||rc==CURLE_COULDNT_RESOLVE_HOST||rc==CURLE_HTTP2
#if LIBCURL_VERSION_NUM >= 0x073100
        ||rc==CURLE_HTTP2_STREAM
#endif
        ;
    int restart=resumed&&(file.stopped==STOP_RESTART||status==416);
    int retryable_http=status==408||status==429||(status>=500&&status<=599);
    int valid_partial=file.checkpointed&&file.accepted>0&&(!file.body_ok||!unexpected_html);
    int saved=!restart&&!error&&valid_partial&&
        (interrupted||retryable_http||file.stopped==STOP_SPACE)&&
        (file.stopped==STOP_NONE||file.stopped==STOP_SPACE);
    curl_easy_cleanup(curl);
    curl_slist_free_all(request_headers);
    if(restart){
        if(!partial_clear(&partial)){ui_note("No se pudo quitar el parcial anterior.");return;}
        ui_transfer(name,"EL SERVIDOR NO PERMITIÓ REANUDAR · REINICIANDO",0,0,0,1);
        download_attempt(url,name,expected,0);
        return;
    }
    if(view.cancelled)ui_note(saved?"Descarga pausada. Selecciona el mismo archivo para continuar.":"Descarga cancelada. No había avance verificable para guardar.");
    else if(file.stopped==STOP_SPACE||error==ENOSPC)ui_note(saved?"Falta espacio. Se conservó el avance de la descarga.":"No hay espacio suficiente en la microSD.");
    else if(file.stopped==STOP_LENGTH)ui_note("El tamaño servido no coincide con el tamaño esperado.");
    else if(file.stopped==STOP_HEADER)ui_note("El servidor publicó un tamaño o rango inválido.");
    else if(error==EFBIG||(error==EIO&&file.accepted>=UINT64_C(4293918720)&&file.accepted<UINT64_C(4296015872)))
        ui_note("La microSD rechazó la escritura. Si usa FAT32, el límite es 4 GiB por archivo.");
    else if(error)ui_note("No se pudo escribir en la microSD: %s",strerror(error));
    else if(rc!=CURLE_OK)
        ui_note(saved?"Avance guardado · %s. Selecciona el mismo archivo para continuar.":"Descarga incompleta: %s (HTTP %ld)",curl_easy_strerror(rc),status);
    else if(status!=(resumed?206:200)||!file.body_ok)ui_note("El servidor no entregó el archivo: HTTP %ld.",status);
    else if(unexpected_html)ui_note("El servidor devolvió una página web, no el archivo solicitado.");
    else if((file.has_length&&file.accepted!=file.length)||(expected&&expected->has_size&&file.accepted!=expected->size))
        ui_note("El archivo recibido no coincide en tamaño. No se guardó.");
    else if(hash_bad)ui_note("El SHA-256 no coincide. No se guardó el archivo.");
    else if(destination_available(dest)){
        if(rename(partial.part,dest)==0){
            partial_remove(partial.meta);
            if(last_total<=0)last_total=last_now;
            last_success=1;
            ui_note(expected&&expected->has_hash?"Descarga completada · SHA-256 verificado.":"Descarga completada.");
            return;
        }
        ui_note("No se pudo guardar el archivo final: %s",strerror(errno));
    }
    if(!saved&&!partial_clear(&partial)){
        size_t used=strlen(ui_message);
        snprintf(ui_message+used,sizeof ui_message-used," / TEMPORAL NO ELIMINADO");
    }
}
static void download(const char *url,const char *name,const DownloadExpected *expected){
    download_attempt(url,name,expected,1);
}

static char last_status[256];
enum { ENTRY_MAX=256, CATALOG_LINE_MAX=2600 };
static char names[ENTRY_MAX][240],urls[ENTRY_MAX][2048],query[160];
static int total_entries,shown,visible[ENTRY_MAX],platform[ENTRY_MAX],cat,selected,results_limited;
static DownloadExpected expectations[ENTRY_MAX];
static int query_matches(const char *name,const char *alias,const char *key);
typedef struct {
    char *name,*url,*title;
    int platform;
    DownloadExpected expected;
} CatalogRow;

static int parse_catalog_row(char *row,CatalogRow *entry){
    if(!strncmp(row,"\xef\xbb\xbf",3))row+=3;
    row[strcspn(row,"\r\n")]=0;
    if(!*row||*row=='#')return 0;
    *entry=(CatalogRow){.name=row,.title=""};
    char *v=strchr(row,'\t');
    if(!v)return -1;
    *v++=0;
    entry->url=v;
    char *target=strchr(v,'\t');
    if(target){
        *target++=0;
        char *title=strchr(target,'\t');
        if(title){*title++=0;entry->title=title;}
        if(!strcasecmp(target,"switch1")||!strcasecmp(target,"switch 1"))entry->platform=1;
        else if(!strcasecmp(target,"switch2")||!strcasecmp(target,"switch 2"))entry->platform=2;
        else if(*target)return -1;
        if(title){
            char *size=strchr(title,'\t');
            if(size){
                *size++=0;
                char *hash=strchr(size,'\t');
                if(hash)*hash++=0;
                if(*size){
                    if(!parse_size(size,strlen(size),&entry->expected.size))return -1;
                    entry->expected.has_size=1;
                }
                if(hash&&*hash){
                    if(!parse_hash(hash,entry->expected.sha))return -1;
                    entry->expected.has_hash=1;
                }
            }
        }
    }
    if(strlen(v)>=sizeof urls[0]||!safe_name(row)||!supported_url(v)||strpbrk(v," \t"))return -1;
    return 1;
}

static void merge_expected(DownloadExpected *old,const DownloadExpected *fresh){
    if(fresh->has_size){
        if(old->has_size&&old->size!=fresh->size)old->conflict=1;
        else {old->has_size=1;old->size=fresh->size;}
    }
    if(fresh->has_hash){
        if(old->has_hash&&memcmp(old->sha,fresh->sha,sizeof old->sha))old->conflict=1;
        else {old->has_hash=1;memcpy(old->sha,fresh->sha,sizeof old->sha);}
    }
}

static void add_catalog_line(char *linebuf,const char *key,int merge_only){
    CatalogRow row;
    if(parse_catalog_row(linebuf,&row)!=1)return;
    if(cat!=CAT_ALL&&cat!=kind(row.name))return;
    if(!merge_only&&!query_matches(row.name,row.title,key))return;
    for(int i=0;i<total_entries;i++){
        if(platform[i]!=row.platform||strcmp(names[i],row.name)||strcmp(urls[i],row.url))continue;
        merge_expected(&expectations[i],&row.expected);
        return;
    }
    if(merge_only)return;
    if(total_entries>=ENTRY_MAX){results_limited=1;return;}
    strcpy(names[total_entries],row.name);
    strcpy(urls[total_entries],row.url);
    expectations[total_entries]=row.expected;
    platform[total_entries++]=row.platform;
}
#define NOVA_TEST_NAME "Prueba_NovaShop.txt"
#define NOVA_TEST_URL "https://raw.githubusercontent.com/magi009/NovaShop/a6290149595789d323c77984b2177815716f46a7/README.md"
#define NOVA_TEST_SHA "0b7d860558664abfb1d728d2576e9cfcb1600637e83c72089cf2cf650d825cf9"
#define NOVA_TEST_SIZE "3069"
#ifdef __SWITCH2__
#define NOVA_TEST_PLATFORM 2
#define NOVA_TEST_LABEL "switch2"
#else
#define NOVA_TEST_PLATFORM 1
#define NOVA_TEST_LABEL "switch1"
#endif
static const char *const built_in[]={
    NOVA_TEST_NAME "\t" NOVA_TEST_URL "\t" NOVA_TEST_LABEL "\tPrueba NovaShop conexión diagnóstico\t" NOVA_TEST_SIZE "\t" NOVA_TEST_SHA,
    "Moonlight-Switch.nro\thttps://github.com/XITRIX/Moonlight-Switch/releases/download/v1.5.0/Moonlight-Switch.nro\tswitch1\tMoonlight transmisión streaming\t17677907\t594167a17b587d3bf828ea3477afbe71c114b4ef5d25940ea4ca831788d0af69",
    "NX-Shell.nro\thttps://github.com/joel16/NX-Shell/releases/download/4.01/NX-Shell.nro\tswitch1\tNX Shell explorador archivos\t8575621",
    "JKSV.nro\thttps://github.com/J-D-K/JKSV/releases/download/12/02/2025/JKSV.nro\tswitch1\tJKSV respaldo partidas\t10130471\ta2b7f6372a4b81f3c3194aa6f96f2824bdea853b9a8ebf8c4a008d0d865a0cbf",
    "NXMP-0.9.3.zip\thttps://github.com/proconsule/nxmp/releases/download/v0.9.3/nxmp-0.9.3.zip\tswitch1\tNXMP reproductor multimedia\t45558017\t9a1dec7af9721ca6ad9f83788f9df0721f5be35017e719f08ff5bac0839d1b3f",
};
static void read_catalog(const char *key,int merge_only){
    for(size_t i=0;i<sizeof built_in/sizeof *built_in;i++){
        char row[CATALOG_LINE_MAX];
        snprintf(row,sizeof row,"%s",built_in[i]);
        add_catalog_line(row,key,merge_only);
    }
    FILE *f=fopen("sdmc:/switch/NovaShop/catalog.tsv","r");
    if(f){
        char row[CATALOG_LINE_MAX];
        while(fgets(row,sizeof row,f)){
            if(!strchr(row,'\n')&&!feof(f)){
                int c;while((c=fgetc(f))!=EOF&&c!='\n'){}
                continue;
            }
            add_catalog_line(row,key,merge_only);
        }
        fclose(f);
    }
}
enum { INDEX_LIMIT=1024*1024,MAX_SOURCES=8 };
static char online_status[256],catalog_status[256];
typedef struct {char *body;size_t length;char url[2048];int stale,valid;} CatalogIndex;
static CatalogIndex indexes[MAX_SOURCES];
static int index_count,sources_checked;
typedef struct {char *body;size_t used,cap;int cancel,html,too_large,invalid;long code;CURLcode error;} IndexRead;
static size_t index_write(char *bytes,size_t size,size_t n,void *arg){
    IndexRead *b=arg;
    if(size&&n>(INDEX_LIMIT-b->used)/size){b->too_large=1;return 0;}
    size_t len=size*n;
    size_t need=b->used+len;
    if(need>b->cap){
        size_t cap=b->cap?b->cap:4096;
        while(cap<need)cap*=2;
        char *body=realloc(b->body,cap);
        if(!body)return 0;
        b->body=body;b->cap=cap;
    }
    if(len)memcpy(b->body+b->used,bytes,len);
    b->used+=len;
    return len;
}
static int index_progress(void *arg,curl_off_t total,curl_off_t now,curl_off_t u,curl_off_t v){
    (void)total;(void)now;(void)u;(void)v;
    IndexRead *b=arg;
    padUpdate(&pad);
    if(!appletMainLoop()||(padGetButtonsDown(&pad)&HidNpadButton_B)){b->cancel=1;return 1;}
    return 0;
}
static int catalog_body_valid(const char *body,size_t bytes){
    while(bytes){
        const char *end=memchr(body,'\n',bytes);
        size_t len=end?(size_t)(end-body):bytes;
        char row[CATALOG_LINE_MAX];
        if(len>=sizeof row||memchr(body,0,len))return 0;
        memcpy(row,body,len);row[len]=0;
        CatalogRow item;
        if(parse_catalog_row(row,&item)<0)return 0;
        size_t consumed=len+(end!=NULL);
        body+=consumed;bytes-=consumed;
    }
    return 1;
}
static int read_online(const char *url,IndexRead *b){
    *b=(IndexRead){0};
    CURL *c=curl_easy_init();if(!c){b->error=CURLE_FAILED_INIT;return 0;}
    const int https=!strncmp(url,"https://",8);
    curl_easy_setopt(c,CURLOPT_URL,url);
    curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,index_write);
    curl_easy_setopt(c,CURLOPT_WRITEDATA,b);
    curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
    curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,index_progress);
    curl_easy_setopt(c,CURLOPT_XFERINFODATA,b);
    curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,7L);
    curl_easy_setopt(c,CURLOPT_TIMEOUT,15L);
    curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,1L);
    curl_easy_setopt(c,CURLOPT_MAXREDIRS,3L);
    curl_easy_setopt(c,CURLOPT_FAILONERROR,1L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c,CURLOPT_PROTOCOLS_STR,"http,https");
    curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS_STR,https?"https":"http,https");
#else
    curl_easy_setopt(c,CURLOPT_PROTOCOLS,(long)(CURLPROTO_HTTP|CURLPROTO_HTTPS));
    curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS,(long)(https?CURLPROTO_HTTPS:(CURLPROTO_HTTP|CURLPROTO_HTTPS)));
#endif
#ifdef NOVASHOP_CONSOLE
    b->error=novashop_curl_trust(c);
    if(b->error!=CURLE_OK){curl_easy_cleanup(c);return 0;}
#endif
    b->error=curl_easy_perform(c);
    curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&b->code);
    char *type=NULL;
    curl_easy_getinfo(c,CURLINFO_CONTENT_TYPE,&type);
    b->html=html_type(type);
    curl_easy_cleanup(c);
    if(b->error!=CURLE_OK||b->code!=200||b->html)return 0;
    b->invalid=!catalog_body_valid(b->body,b->used);
    return !b->invalid;
}

static int sync_catalogs(void){
    sources_checked=1;
    FILE *f=fopen("sdmc:/switch/NovaShop/servers.tsv","r");
    if(!f){
        int missing=errno==ENOENT;
        if(missing){
            for(int i=0;i<index_count;i++)free(indexes[i].body);
            index_count=0;
        }
        snprintf(online_status,sizeof online_status,"%s",
                 missing?"Catálogo incluido · no hay fuentes adicionales.":"No se pudo abrir servers.tsv.");
        return 1;
    }
    CatalogIndex fresh[MAX_SOURCES]={0};
    int reused[MAX_SOURCES]={0};
    char url[2048],failure[96]="";
    int tried=0,ok=0,stale=0,cancel=0;
    while(tried<MAX_SOURCES&&fgets(url,sizeof url,f)){
        if(!strchr(url,'\n')&&!feof(f)){
            int c;while((c=fgetc(f))!=EOF&&c!='\n'){}
            continue;
        }
        url[strcspn(url,"\r\n")]=0;
        if(!supported_url(url))continue;
        CatalogIndex *next=&fresh[tried];
        int duplicate=0;
        for(int i=0;i<tried;i++)if(!strcmp(fresh[i].url,url))duplicate=1;
        if(duplicate)continue;
        snprintf(next->url,sizeof next->url,"%s",url);
        ++tried;
        ui_transfer("Catálogo online","Consultando tus fuentes · B para cancelar",0,0,0,1);
        IndexRead b;
        if(read_online(url,&b)){
            next->body=b.body;next->length=b.used;next->valid=1;
            ++ok;
        }else{
            free(b.body);
            if(b.cancel){cancel=1;break;}
            for(int i=0;i<index_count;i++){
                if(strcmp(indexes[i].url,url))continue;
                *next=indexes[i];next->stale=1;reused[i]=1;++stale;
                break;
            }
            if(b.too_large)snprintf(failure,sizeof failure,"alguna supera 1 MiB");
            else if(b.html||b.invalid)snprintf(failure,sizeof failure,"alguna devolvió un TSV inválido");
            else if(b.code>=400)snprintf(failure,sizeof failure,"último error HTTP %ld",b.code);
            else snprintf(failure,sizeof failure,"%.91s",curl_easy_strerror(b.error));
        }
    }
    if(ferror(f))cancel=1;
    fclose(f);
    if(cancel){
        for(int i=0;i<tried;i++)if(!fresh[i].stale)free(fresh[i].body);
        snprintf(online_status,sizeof online_status,"Actualización incompleta · ZR para reintentar.");
        return 0;
    }
    for(int i=0;i<index_count;i++)if(!reused[i])free(indexes[i].body);
    index_count=0;
    for(int i=0;i<tried;i++)if(fresh[i].valid)indexes[index_count++]=fresh[i];
    if(!tried)snprintf(online_status,sizeof online_status,"Catálogo incluido · no hay fuentes adicionales válidas.");
    else snprintf(online_status,sizeof online_status,"%d de %d fuentes consultadas%s%s%s",
                  ok,tried,stale?" · se conservó la copia anterior":"",
                  failure[0]?" · ":"",failure);
    return 1;
}
static int add_source(const char *url){
    static const char *const path="sdmc:/switch/NovaShop/servers.tsv";
    if(!supported_url(url)||strpbrk(url,"\r\n\t ")){
        snprintf(online_status,sizeof online_status,"Pega una URL directa a un catálogo TSV, sin espacios.");return 0;
    }
    (void)mkdir("sdmc:/switch",0777);
    (void)mkdir("sdmc:/switch/NovaShop",0777);
    FILE *f=fopen(path,"a+");
    if(!f){snprintf(online_status,sizeof online_status,"No se pudo guardar la fuente en la microSD.");return 0;}
    char row[2048];unsigned count=0;
    rewind(f);
    while(fgets(row,sizeof row,f)){
        row[strcspn(row,"\r\n")]=0;
        if(!supported_url(row))continue;
        if(!strcmp(row,url)){fclose(f);return 1;}
        ++count;
    }
    if(ferror(f)){fclose(f);snprintf(online_status,sizeof online_status,"No se pudo leer la lista de fuentes.");return 0;}
    if(count>=MAX_SOURCES){
        fclose(f);snprintf(online_status,sizeof online_status,"Ya hay ocho fuentes guardadas. Edita servers.tsv para quitar una.");return 0;
    }
    int failed=fprintf(f,"\n%s\n",url)<0;
    if(fclose(f)!=0)failed=1;
    if(failed){snprintf(online_status,sizeof online_status,"No se pudo guardar la fuente.");return 0;}
    return 1;
}
static int contains(const char *s,const char *needle){
    size_t n=strlen(needle);
    if(!n)return 1;
    for(;*s;s++)if(!strncasecmp(s,needle,n))return 1;
    return 0;
}
#include "archives.h"
static unsigned fold_char(unsigned c){
    if(c>='A'&&c<='Z')return c+32;
    if((c>=0xc0&&c<=0xc5)||(c>=0xe0&&c<=0xe5))return 'a';
    if((c>=0xc8&&c<=0xcb)||(c>=0xe8&&c<=0xeb))return 'e';
    if((c>=0xcc&&c<=0xcf)||(c>=0xec&&c<=0xef))return 'i';
    if((c>=0xd2&&c<=0xd6)||(c>=0xf2&&c<=0xf6))return 'o';
    if((c>=0xd9&&c<=0xdc)||(c>=0xf9&&c<=0xfc))return 'u';
    if(c==0xd1||c==0xf1)return 'n';
    if(c==0xc7||c==0xe7)return 'c';
    return c;
}
static void search_key(const char *source,char *out,size_t cap){
    const unsigned char *p=(const unsigned char*)source;
    size_t used=0;int space=0;
    while(*p&&used+1<cap){
        const unsigned char *start=p;
        unsigned c=fold_char(next_char(&p));
        if(c>=0x300&&c<=0x36f)continue;
        if((c>='a'&&c<='z')||(c>='0'&&c<='9')||(c>=0x80&&c!=0xbf&&c!=0xa1)){
            if(space&&used){if(used+2>=cap)break;out[used++]=' ';}
            space=0;
            if(c<0x80)out[used++]=(char)c;
            else{size_t n=p-start;if(n>=cap-used)break;memcpy(out+used,start,n);used+=n;}
        }else space=1;
    }
    out[used]=0;
}
static int query_matches(const char *name,const char *alias,const char *key){
    if(!*key)return 1;
    char filename[255],title[255],tokens[160];
    search_key(name,filename,sizeof filename);
    search_key(alias,title,sizeof title);
    snprintf(tokens,sizeof tokens,"%s",key);
    char *state=NULL;
    for(char *part=strtok_r(tokens," ",&state);part;part=strtok_r(NULL," ",&state))
        if(!strstr(filename,part)&&!strstr(title,part))return 0;
    return 1;
}
static void scan_catalogs(const char *key,int merge_only){
    read_catalog(key,merge_only);
    for(int i=0;i<index_count;i++){
        const char *p=indexes[i].body;
        size_t left=indexes[i].length;
        while(left){
            const char *end=memchr(p,'\n',left);
            size_t len=end?(size_t)(end-p):left;
            char row[CATALOG_LINE_MAX];
            if(len<sizeof row){
                memcpy(row,p,len);row[len]=0;
                add_catalog_line(row,key,merge_only);
            }
            size_t consumed=len+(end!=NULL);
            p+=consumed;left-=consumed;
        }
    }
}

#ifdef NOVASHOP_CONSOLE
#include "providers.h"
#endif

static void filter(void){
    selected=total_entries=results_limited=0;
    char key[sizeof query];search_key(query,key,sizeof key);
    scan_catalogs(key,0);
    if(*key&&total_entries)scan_catalogs(key,1);
#ifdef NOVASHOP_CONSOLE
    append_provider_matches();
#endif
    shown=total_entries;
    for(int i=0;i<shown;i++)visible[i]=i;
    snprintf(catalog_status,sizeof catalog_status,"%s%.180s",
        results_limited?"Primeros 256 resultados · acota tu búsqueda. ":"",
        *online_status?online_status:"Catálogo incluido · listo para buscar.");
#ifdef NOVASHOP_CONSOLE
    if(*query&&*provider_status){
        size_t used=strlen(catalog_status);
        snprintf(catalog_status+used,sizeof catalog_status-used," | %s",provider_status);
    }
#endif
}
static void remember_result(void){
    snprintf(last_status,sizeof last_status,"%s",ui_message);
}
static int choose_platform(void){
    const char *h[]={"Switch 1","Switch 2"};
    const char *d[]={"Guardar en switchrom/Switch 1/","Guardar en switchrom/Switch 2/"};
#ifdef __SWITCH2__
    int sel=1;
#else
    int sel=0;
#endif
    int dirty=1;
    while(appletMainLoop()){
        if(dirty){ui_info(3,"Elige la carpeta de destino",h,d,2,sel,"A  Confirmar     B  Cancelar");dirty=0;}
        padUpdate(&pad);u64 b=padGetButtonsDown(&pad);
        if(b&HidNpadButton_B)return 0;
        if(b&HidNpadButton_A)return sel+1;
        if(b&(HidNpadButton_Up|HidNpadButton_Down)){sel=1-sel;dirty=1;}
        svcSleepThread(16000000);
    }
    return 0;
}
static char retry_url[2048],retry_name[240];
static DownloadExpected retry_expected;
static int retry_platform,retry_verified;
static int start_download(const char *url,const char *name,int plat,const DownloadExpected *expected){
    if(!plat)plat=choose_platform();
    if(!plat)return 0;
    if(url!=retry_url){
        snprintf(retry_url,sizeof retry_url,"%s",url);
        snprintf(retry_name,sizeof retry_name,"%s",name);
        retry_platform=plat;
        retry_verified=expected!=NULL;
        if(expected)retry_expected=*expected;
    }
    active_platform=plat;
    download(url,name,expected);
    ui_retry_download=!last_success;
    remember_result();
    if(last_success&&archive_name(name)){
        archive_menu(platform_path[plat],name);
        remember_result();
    }
    return 1;
}
static int direct(void){
    char url[2048]={0},name[240]={0};
    if(!keyboard(url,sizeof url,"Enlace HTTP, HTTPS, .torrent o magnet"))return 0;
    size_t pathlen=strcspn(url,"?#");
    int magnet=!strncmp(url,"magnet:",7);
    int torrent=!strncmp(url,"https://",8)&&pathlen>=8&&!strncasecmp(url+pathlen-8,".torrent",8);
    if(magnet||torrent){
        OnlineResult imported={.title="Torrent importado"};
        if(magnet)snprintf(imported.magnet,sizeof imported.magnet,"%s",url);
        else snprintf(imported.torrent_url,sizeof imported.torrent_url,"%s",url);
        int opened=open_provider_result(&imported);
        if(opened)remember_result();
        return opened;
    }
    if(!keyboard(name,sizeof name,"Nombre del archivo"))return 0;
    return start_download(url,name,0,NULL);
}
#define SD_ROOT "sdmc:/switchrom"
static char folder[440]=SD_ROOT, sd_names[128][240], sd_details[128][80];
static int isdir[128],sd_count,sd_selected;
static void list_sd(void){
    sd_count=sd_selected=0;
    DIR *d=opendir(folder);
    if(!d)return;
    struct dirent *ent;
    while(sd_count<128&&(ent=readdir(d))){
        const char *n=ent->d_name;
        if(!safe_name(n))continue;
        char path[720];int len=snprintf(path,sizeof path,"%s/%s",folder,n);
        struct stat st;
        if(len<0||(size_t)len>=sizeof path||stat(path,&st)!=0)continue;
        int j=sd_count++;
        memcpy(sd_names[j],n,strlen(n)+1);
        isdir[j]=S_ISDIR(st.st_mode);
        if(isdir[j]) snprintf(sd_details[j],sizeof sd_details[j],"Carpeta");
        else snprintf(sd_details[j],sizeof sd_details[j],"Archivo · %.2f MiB",(double)st.st_size/1048576);
    }
    closedir(d);
}
static void sd_parent(void){
    if(strlen(folder)<=sizeof SD_ROOT-1)return;
    char *p=strrchr(folder,'/');if(p)*p=0;
    list_sd();
}
static void sd_open(void){
    if(!sd_count||!isdir[sd_selected])return;
    size_t len=strlen(folder),entry=strlen(sd_names[sd_selected]);
    if(len+entry+2>sizeof folder)return;
    folder[len]='/';memcpy(folder+len+1,sd_names[sd_selected],entry+1);list_sd();
}
static void settings(void){
    char storage[100],display[100];
    struct statvfs st;
    if(statvfs("sdmc:/",&st)==0){
        double block=(double)(st.f_frsize?st.f_frsize:st.f_bsize);
        snprintf(storage,sizeof storage,"%.1f GiB disponibles de %.1f GiB",st.f_bavail*block/1073741824.,st.f_blocks*block/1073741824.);
    }else snprintf(storage,sizeof storage,"No se pudo consultar la microSD.");
    snprintf(display,sizeof display,"%d × %d · Horizontal 16:9",FW,FH);
    const char *heads[]={"Pantalla","Espacio en microSD","Carpeta de descarga","Seguridad de descarga","Acerca de"};
    const char *detail[]={display,storage,"sdmc:/switchrom/","Conserva archivos existentes; no instala ni convierte.","NovaShop 0.9 · Consulta de configuración"};
    ui_info(5,"Pantalla, almacenamiento y configuración actual",heads,detail,5,-1,"L / R  Sección     B  Inicio");
}
static void servers(int index){
    const char *heads[]={"URL directa · HTTP / HTTPS","Actualizar catálogos online","Añadir catálogo TSV","Google Drive"};
    const char *detail[]={"Pega el enlace de un archivo de tu servidor o NAS.","Consultar los índices de tus fuentes guardadas.","Pega la URL directa de un índice de tu servidor o NAS.","Integración pendiente · no disponible en esta versión."};
    ui_info(2,"Fuentes personales",heads,detail,4,index,"L / R  Sección     A  Abrir fuente     B  Inicio");
}
static int startup_error(const char *msg){
    const char *titles[]={"Error al iniciar NovaShop"};
    const char *details[]={msg};
    ui_info(0,"Inicio",titles,details,1,-1,"B / +  Salir");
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
        ui_note("No se pudo iniciar la red (%08x)",r);
        return startup_error(ui_message);
    }
    if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK){
        socketExit();
        return startup_error("No se pudo iniciar el descargador.");
    }
    if(mkdir(SD_ROOT,0777)!=0&&errno!=EEXIST)ui_note("No se pudo crear la carpeta: %s",strerror(errno));
    if(mkdir(platform_path[1],0777)!=0&&errno!=EEXIST)ui_note("No se pudo crear Switch 1.");
    if(mkdir(platform_path[2],0777)!=0&&errno!=EEXIST)ui_note("No se pudo crear Switch 2.");
    for(size_t i=0;i<sizeof platform_path/sizeof *platform_path;i++)clean_interrupted_temporaries(platform_path[i]);
    filter();
    int dirty=1,tab=0,home_sel=0,server_sel=0,back=0;
    while(appletMainLoop()){
        if(dirty){
            switch(tab){
            case 0:ui_home(home_sel,last_status);break;
            case 1:
                ui_catalog(names,visible,shown,selected,cat,query,catalog_status,catalog_sources);break;
            case 2:servers(server_sel);break;
            case 3:ui_transfer(last_name,*last_status?last_status:"Tu próxima descarga aparecerá aquí.",last_now,last_total,last_rate,0);break;
            case 4:ui_explorer(folder,sd_names,sd_details,isdir,sd_count,sd_selected);break;
            case 5:settings();break;
            }
            dirty=0;
        }
        padUpdate(&pad);
        u64 b=padGetButtonsDown(&pad);
        if(b&HidNpadButton_Plus)break;
        if(b&(HidNpadButton_L|HidNpadButton_R)){
            tab=(tab+(b&HidNpadButton_L?N_TABS-1:1))%N_TABS;
            if(tab==4)list_sd();
            if(tab==1)filter();
            back=0;dirty=1;
        }else if(b&HidNpadButton_B){
            if(tab==4&&strlen(folder)>sizeof SD_ROOT-1)sd_parent();
            else {tab=tab==3?back:0;back=0;}
            dirty=1;
        }else if(tab==0){
            if(b&HidNpadButton_Left){home_sel=(home_sel+CAT_COUNT-1)%CAT_COUNT;dirty=1;}
            if(b&HidNpadButton_Right){home_sel=(home_sel+1)%CAT_COUNT;dirty=1;}
            if(b&(HidNpadButton_Up|HidNpadButton_Down)){home_sel=(home_sel+3)%CAT_COUNT;dirty=1;}
            if(b&HidNpadButton_A){cat=home_sel;*query=0;filter();tab=1;dirty=1;}
            else if(b&HidNpadButton_X){if(direct()){back=0;tab=3;}dirty=1;}
            else if(b&HidNpadButton_ZL){
                char sample[100];
                DownloadExpected test={.has_size=1,.has_hash=1};
                (void)parse_size(NOVA_TEST_SIZE,sizeof NOVA_TEST_SIZE-1,&test.size);
                (void)parse_hash(NOVA_TEST_SHA,test.sha);
                snprintf(sample,sizeof sample,"Prueba_NovaShop_%lld.txt",(long long)time(NULL));
                if(start_download(NOVA_TEST_URL,sample,NOVA_TEST_PLATFORM,&test)){back=0;tab=3;}
                dirty=1;
            }else if(b&HidNpadButton_Y){back=0;tab=3;dirty=1;}
        }else if(tab==1){
            if(shown&&(b&HidNpadButton_Left)){selected=(selected+shown-1)%shown;dirty=1;}
            if(shown&&(b&HidNpadButton_Right)){selected=(selected+1)%shown;dirty=1;}
            if(shown&&(b&HidNpadButton_Up)){selected=selected>=4?selected-4:selected;dirty=1;}
            if(shown&&(b&HidNpadButton_Down)){if(selected+4<shown)selected+=4;dirty=1;}
            if(b&HidNpadButton_Y){cat=(cat+1)%CAT_COUNT;filter();dirty=1;}
            if(b&HidNpadButton_ZR){if(sync_catalogs())search_providers(query);filter();dirty=1;}
            if(b&HidNpadButton_Minus){provider_details();dirty=1;}
            if(b&HidNpadButton_X){
                char q[sizeof query]={0};
                if(keyboard(q,sizeof q,"Buscar por nombre o Title ID")){
                    strcpy(query,q);
                    cat=CAT_ALL;
                    if(!*query||sources_checked||sync_catalogs())search_providers(query);
                    else {provider_results.count=0;provider_status[0]=0;}
                    filter();
                }
                dirty=1;
            }
            if(shown&&(b&HidNpadButton_A)){
                int i=visible[selected];
                if(catalog_sources[i]){
                    if(open_provider_result(&provider_results.items[provider_index[i]])){
                        remember_result();back=1;tab=3;
                    }
                }else if(start_download(urls[i],names[i],platform[i],&expectations[i])){back=1;tab=3;}
                dirty=1;
            }
        }else if(tab==2){
            if(b&HidNpadButton_Up){server_sel=(server_sel+3)%4;dirty=1;}
            if(b&HidNpadButton_Down){server_sel=(server_sel+1)%4;dirty=1;}
            if((b&HidNpadButton_A)&&server_sel==0){if(direct()){back=2;tab=3;}dirty=1;}
            else if((b&HidNpadButton_A)&&server_sel==1){sync_catalogs();filter();tab=1;dirty=1;}
            else if((b&HidNpadButton_A)&&server_sel==2){
                char url[2048]={0};
                if(keyboard(url,sizeof url,"URL directa de tu catálogo TSV")){
                    if(add_source(url))sync_catalogs();
                    cat=CAT_ALL;*query=0;filter();tab=1;
                }
                dirty=1;
            }
        }else if(tab==3){
            if((b&HidNpadButton_Y)&&ui_retry_download&&*retry_url){
                start_download(retry_url,retry_name,retry_platform,retry_verified?&retry_expected:NULL);
                dirty=1;
            }
        }else if(tab==4){
            if(sd_count&&(b&HidNpadButton_Up)){sd_selected=(sd_selected+sd_count-1)%sd_count;dirty=1;}
            if(sd_count&&(b&HidNpadButton_Down)){sd_selected=(sd_selected+1)%sd_count;dirty=1;}
            if((b&HidNpadButton_A)&&sd_count){
                if(isdir[sd_selected])sd_open();
                else if(archive_name(sd_names[sd_selected])){
                    archive_menu(folder,sd_names[sd_selected]);list_sd();
                }else{
                    ui_transfer(sd_names[sd_selected],"Archivo encontrado · no se ejecuta desde NovaShop",0,0,0,0);
                    while(appletMainLoop()){
                        padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_B)break;
                        svcSleepThread(16000000);
                    }
                }
                dirty=1;
            }
        }
        svcSleepThread(16000000);
    }
    for(int i=0;i<index_count;i++)free(indexes[i].body);
    curl_global_cleanup();
    socketExit();
    framebufferClose(&ui_fb);
    return 0;
}
