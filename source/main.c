#include <switch.h>
#include "online_ui.h"
#include <strings.h>
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <time.h>
#include <stdint.h>
static PadState pad;
typedef struct {const char *name; clock_t last; time_t start; time_t last_draw; int cancelled;} DownloadView;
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
static size_t writer(char *ptr,size_t s,size_t n,void *fp){return fwrite(ptr,1,s*n,(FILE*)fp);}
static int safe_name(const char *s){if(!*s || s[0]=='.')return 0;for(;*s;s++)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||strchr("._- ",*s)))return 0;return 1;}
int nova_keyboard(char *out,size_t size,const char *header){SwkbdConfig k;Result r=swkbdCreate(&k,0);if(R_FAILED(r))return 0;swkbdConfigMakePresetDefault(&k);swkbdConfigSetHeaderText(&k,header);r=swkbdShow(&k,out,size);swkbdClose(&k);return R_SUCCEEDED(r);}
static void download(const char *url,const char *name){
 char dest[512],part[520];if(!safe_name(name)||(strncmp(url,"https://",8)&&strncmp(url,"http://",7))){puts("URL o nombre invalido");return;}
 snprintf(dest,sizeof dest,"sdmc:/switchrom/%s",name);snprintf(part,sizeof part,"%s.part",dest);
 struct stat st;if(stat(dest,&st)==0){puts("El archivo ya existe");return;}
 FILE *f=fopen(part,"wb");if(!f){perror("Archivo");return;}CURL *c=curl_easy_init();if(!c){fclose(f);remove(part);return;}
 curl_easy_setopt(c,CURLOPT_URL,url);curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,writer);curl_easy_setopt(c,CURLOPT_WRITEDATA,f);curl_easy_setopt(c,CURLOPT_FAILONERROR,1L);curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,1L);curl_easy_setopt(c,CURLOPT_MAXREDIRS,5L);curl_easy_setopt(c,CURLOPT_PROTOCOLS,(long)(CURLPROTO_HTTP|CURLPROTO_HTTPS));curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS,(long)CURLPROTO_HTTPS);curl_easy_setopt(c,CURLOPT_CAINFO,"romfs:/cacert.pem");curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,20L);curl_easy_setopt(c,CURLOPT_LOW_SPEED_LIMIT,1L);curl_easy_setopt(c,CURLOPT_LOW_SPEED_TIME,45L);curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,progress);curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);
 DownloadView view={.name=name,.start=time(NULL),.last_draw=(time_t)-1};curl_easy_setopt(c,CURLOPT_XFERINFODATA,&view);CURLcode rc=curl_easy_perform(c);long status=0;curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);char *type=NULL;curl_easy_getinfo(c,CURLINFO_CONTENT_TYPE,&type);int html=type&&(!strncasecmp(type,"text/html",9)||!strncasecmp(type,"application/xhtml+xml",21));curl_easy_cleanup(c);int closed=fclose(f);puts("");
 if(view.cancelled)puts("Descarga cancelada por el usuario.");
 if(rc==CURLE_OK&&status==200&&closed==0&&!html&&rename(part,dest)==0)
  puts("Descarga completada.");
 else {
  if(html) puts("El servidor devolvio una pagina web. Usa una URL directa al archivo.");
  else if(!view.cancelled) printf("Descarga incompleta: %s HTTP %ld\n",curl_easy_strerror(rc),status);
  remove(part);
 }
}
static void catalog(void){
 FILE *f=fopen("sdmc:/switch/NovaShop/catalog.tsv","r");if(!f){puts("No existe catalog.tsv");return;}
 static char names[64][240],urls[64][2048];char line[2400];int count=0,selected=0;
 while(count<64&&fgets(line,sizeof line,f)){char *tab=strchr(line,'\t');if(!tab)continue;*tab++=0;tab[strcspn(tab,"\r\n")]=0;
 if(strlen(line)>=sizeof names[0]||strlen(tab)>=sizeof urls[0]||!safe_name(line))continue;
 if(strncmp(tab,"https://",8)&&strncmp(tab,"http://",7))continue;
 strcpy(names[count],line);strcpy(urls[count],tab);count++;}
 fclose(f);if(!count){puts("Catalogo vacio");return;}
 int redraw=1;while(appletMainLoop()){if(redraw){consoleClear();printf("NovaShop | Catalogo personal (%d)\n\n",count);int start=selected/12*12;for(int i=start;i<count&&i<start+12;i++)printf("%s %s\n",i==selected?">":" ",names[i]);puts("\nA: descargar | B: volver");redraw=0;}
 padUpdate(&pad);u64 b=padGetButtonsDown(&pad);if(b&HidNpadButton_B)break;if(b&HidNpadButton_Up){selected=(selected+count-1)%count;redraw=1;}if(b&HidNpadButton_Down){selected=(selected+1)%count;redraw=1;}if(b&HidNpadButton_A){consoleClear();download(urls[selected],names[selected]);puts("A: volver al catalogo");while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_A)break;consoleUpdate(NULL);}redraw=1;}consoleUpdate(NULL);}
 consoleClear();
}
static int is_torrent_url(const char *url) {
    size_t length = strcspn(url, "?#");
    return length >= 8 && !strncasecmp(url + length - 8, ".torrent", 8);
}

static void main_menu(void) {
    consoleClear();
    puts("NovaShop\n\nY: buscar en internet\nA: pegar URL o magnet\nX: catalogo local\n+: salir");
}

int main(void) {
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    if (R_FAILED(socketInitializeDefault())) {
        consoleExit(NULL);
        return 1;
    }
    if (R_FAILED(romfsInit())) {
        socketExit();
        consoleExit(NULL);
        return 1;
    }
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        romfsExit();
        socketExit();
        consoleExit(NULL);
        return 1;
    }
    int root_error = mkdir("sdmc:/switchrom", 0777) && errno != EEXIST;
    main_menu();
    if (root_error) perror("Carpeta de descargas");
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 b = padGetButtonsDown(&pad);
        if (b & HidNpadButton_Plus) break;
        if (b & HidNpadButton_X) {
            catalog();
            main_menu();
        } else if (b & HidNpadButton_Y) {
            online_menu(&pad);
            main_menu();
        } else if (b & HidNpadButton_A) {
            char url[4096] = {0}, name[240] = {0};
            if (!nova_keyboard(url, sizeof url, "URL directa, .torrent o magnet")) continue;
            if (!strncmp(url, "magnet:", 7) ||
                (!strncmp(url, "https://", 8) && is_torrent_url(url))) {
                online_import(&pad, url);
                main_menu();
            } else if (nova_keyboard(name, sizeof name, "Nombre del archivo")) {
                download(url, name);
                puts("A: otra descarga | Y: buscar | X: catalogo | +: salir");
            }
        }
        consoleUpdate(NULL);
    }
    curl_global_cleanup();
    romfsExit();
    socketExit();
    consoleExit(NULL);
    return 0;
}
