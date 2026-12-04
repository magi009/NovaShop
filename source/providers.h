#ifndef NOVASHOP_PROVIDERS_H
#define NOVASHOP_PROVIDERS_H

#include "online.h"
#include "torrent_download.h"

static OnlineResults provider_results;
static char provider_errors[SOURCE_COUNT][96],provider_status[96];
static int provider_cancelled;
static int provider_index[ENTRY_MAX];
static const char *catalog_sources[ENTRY_MAX];

static int choose_platform(void);

static int stop_provider_search(void){
    padUpdate(&pad);
    if(!appletMainLoop()||(padGetButtonsDown(&pad)&HidNpadButton_B))provider_cancelled=1;
    return provider_cancelled;
}

static void search_providers(const char *title){
    provider_results.count=0;
    provider_status[0]=0;
    memset(provider_errors,0,sizeof provider_errors);
    char key[sizeof query];search_key(title,key,sizeof key);
    if(!*key)return;
    provider_cancelled=0;
    int successful=0;
    for(size_t i=0;i<SOURCE_COUNT&&!provider_cancelled;i++){
        ui_transfer(online_sources[i],"Buscando en internet · B para cancelar",0,0,0,1);
        successful+=online_search(i,title,&provider_results,stop_provider_search,
                                  provider_errors[i],sizeof provider_errors[i]);
    }
    if(provider_cancelled)snprintf(provider_status,sizeof provider_status,"Búsqueda web cancelada");
    else snprintf(provider_status,sizeof provider_status,"Web: %d/%d fuentes · %zu resultados%s",
                  successful,SOURCE_COUNT,provider_results.count,successful<SOURCE_COUNT?" · − para ver errores":"");
}

static int provider_kind(const char *title){
    if(contains(title,"[nup]")||contains(title,".nup"))return CAT_UPDATES;
    if(contains(title,"[nro]")||contains(title,".nro"))return CAT_HOME;
    if(contains(title,".zip")||contains(title,".rar")||contains(title,".7z"))return CAT_COMP;
    return CAT_SWITCH;
}

static void append_provider_matches(void){
    memset(catalog_sources,0,sizeof catalog_sources);
    if(!*query)return;
    char key[sizeof query];search_key(query,key,sizeof key);
    for(int exact=1;exact>=0;exact--){
        for(size_t i=0;i<provider_results.count;i++){
            const OnlineResult *item=&provider_results.items[i];
            if(query_matches(item->title,"",key)!=exact)continue;
            if(cat!=CAT_ALL&&cat!=provider_kind(item->title))continue;
            if(total_entries>=ENTRY_MAX){results_limited=1;return;}
            snprintf(names[total_entries],sizeof names[0],"%.239s",item->title);
            catalog_sources[total_entries]=item->source;
            provider_index[total_entries++]=(int)i;
        }
    }
}

static void provider_details(void){
    const char *titles[SOURCE_COUNT+MAX_SOURCES],*detail[SOURCE_COUNT+MAX_SOURCES];
    char hosts[MAX_SOURCES][96];
    for(int i=0;i<SOURCE_COUNT;i++){
        titles[i]=online_sources[i];
        detail[i]=provider_errors[i][0]?provider_errors[i]:"Sin error registrado";
    }
    for(int i=0;i<index_count;i++){
        const char *host=strstr(indexes[i].url,"://")+3;
        size_t len=strcspn(host,"/?#");
        const char *user=memchr(host,'@',len);
        if(user){len-=user+1-host;host=user+1;}
        if(len>=sizeof hosts[i])len=sizeof hosts[i]-1;
        snprintf(hosts[i],sizeof hosts[i],"%.*s",(int)len,host);
        titles[SOURCE_COUNT+i]=indexes[i].stale?"TSV · copia anterior":"TSV · actualizado";
        detail[SOURCE_COUNT+i]=hosts[i];
    }
    int cursor=0,dirty=1,count=SOURCE_COUNT+index_count;
    while(appletMainLoop()){
        if(dirty){
            ui_info(1,provider_status[0]?provider_status:"Estado de las fuentes",titles,detail,
                    count,cursor,"Cruceta  Mover    B  Volver");
            dirty=0;
        }
        padUpdate(&pad);
        u64 b=padGetButtonsDown(&pad);
        if(b&HidNpadButton_B)break;
        if(b&(HidNpadButton_Up|HidNpadButton_Down)){
            cursor=(cursor+count+((b&HidNpadButton_Up)?-1:1))%count;
            dirty=1;
        }
        svcSleepThread(16000000);
    }
}

typedef struct {
    TorrentDownload *job;
    const char *directory;
    int success;
} TorrentWorker;

static void torrent_worker(void *arg){
    TorrentWorker *worker=arg;
    worker->success=worker->directory?torrent_transfer(worker->job,worker->directory):torrent_prepare(worker->job);
    atomic_store(&worker->job->done,1);
}

static int run_torrent_job(TorrentDownload *job,const char *directory,int64_t total){
    TorrentWorker worker={.job=job,.directory=directory};
    Thread thread;
    atomic_store(&job->cancel,0);
    atomic_store(&job->done,0);
    if(R_FAILED(threadCreate(&thread,torrent_worker,&worker,NULL,0x40000,0x2C,-2))){
        snprintf(job->error,sizeof job->error,"No se pudo preparar la tarea.");
        return 0;
    }
    if(R_FAILED(threadStart(&thread))){
        threadClose(&thread);
        snprintf(job->error,sizeof job->error,"No se pudo iniciar la tarea.");
        return 0;
    }
    time_t start=time(NULL),last=(time_t)-1;
    while(!atomic_load(&job->done)){
        padUpdate(&pad);
        if(!appletMainLoop()||(padGetButtonsDown(&pad)&HidNpadButton_B))atomic_store(&job->cancel,1);
        time_t now=time(NULL);
        if(now!=last){
            last_now=atomic_load(&job->bytes_written);
            last_total=total;
            double elapsed=difftime(now,start);
            last_rate=elapsed>0?last_now/elapsed:0;
            const char *status=atomic_load(&job->cancel)?"Cancelando…":directory?"Descargando por BitTorrent":"Leyendo contenido del torrent";
            ui_transfer(job->result->title,status,last_now,last_total,last_rate,1);
            last=now;
        }
        svcSleepThread(16000000);
    }
    threadWaitForExit(&thread);
    threadClose(&thread);
    last_now=atomic_load(&job->bytes_written);
    last_total=total;
    if(atomic_load(&job->cancel)&&!(directory&&worker.success)){
        snprintf(job->error,sizeof job->error,"Operación cancelada.");
        return 0;
    }
    return worker.success;
}

static int select_torrent_file(const torrent_meta *meta){
    const char *titles[MAX_FILES],*detail[MAX_FILES];
    char sizes[MAX_FILES][40];
    int map[MAX_FILES],count=0,cursor=0,nup=0,dirty=1;
    while(appletMainLoop()){
        if(dirty){
            count=0;
            for(int i=0;i<meta->file_count;i++){
                const torrent_file *file=&meta->files[i];
                if(nup&&strcasecmp(extension(file->path),"nup"))continue;
                titles[count]=file->path;
                snprintf(sizes[count],sizeof sizes[count],"%.2f MiB",file->length/1048576.0);
                detail[count]=sizes[count];map[count++]=i;
            }
            ui_info(3,count?meta->name:"Sin archivos .nup",titles,detail,count,cursor,
                    meta->file_count>1?"A  Descargar archivo    X  Carpeta completa    Y  Filtro NUP    B  Volver":
                    "A  Descargar archivo    Y  Filtro NUP    B  Volver");
            dirty=0;
        }
        padUpdate(&pad);
        u64 b=padGetButtonsDown(&pad);
        if(b&HidNpadButton_B)return -1;
        if((b&HidNpadButton_X)&&meta->file_count>1)return -2;
        if((b&HidNpadButton_A)&&count)return map[cursor];
        if(b&HidNpadButton_Y){nup=!nup;cursor=0;dirty=1;}
        else if(count&&(b&(HidNpadButton_Up|HidNpadButton_Down))){
            cursor=(cursor+count+((b&HidNpadButton_Up)?-1:1))%count;
            dirty=1;
        }
        svcSleepThread(16000000);
    }
    return -1;
}

static int open_provider_result(const OnlineResult *result){
    TorrentDownload *job=calloc(1,sizeof *job);
    if(!job){ui_note("Memoria insuficiente.");return 1;}
    atomic_init(&job->cancel,0);
    atomic_init(&job->done,0);
    atomic_init(&job->bytes_written,0);
    job->result=result;
    last_success=0;
    last_now=last_total=0;last_rate=0;
    ui_retry_download=0;
    snprintf(last_name,sizeof last_name,"%.239s",result->title);
    snprintf(ui_destination,sizeof ui_destination,"%s/",platform_path[0]);
    if(!torrent_create_workspace(job,platform_path[0]))ui_note("%s",job->error);
    else if(!run_torrent_job(job,NULL,0))ui_note("No se pudo abrir el torrent · %s",job->error);
    else{
        job->selected=select_torrent_file(&job->meta);
        int target=job->selected==-1?0:choose_platform();
        if(!target){
            torrent_cleanup(job);
            free(job);
            return 0;
        }
        const char *directory=platform_path[target];
        snprintf(ui_destination,sizeof ui_destination,"%s/",directory);
        int64_t total=job->selected==-2?job->meta.total_len:job->meta.files[job->selected].length;
        char downloaded[256]="";
        if(job->selected>=0){
            const char *path=job->meta.files[job->selected].path;
            const char *slash=strrchr(path,'/');
            snprintf(downloaded,sizeof downloaded,"%s",slash?slash+1:path);
        }
        last_success=run_torrent_job(job,directory,total);
        if(last_success){
            ui_note("Descarga BitTorrent completada.");
            if(*downloaded&&archive_name(downloaded))archive_menu(directory,downloaded);
        }else ui_note("Descarga BitTorrent incompleta · %s",job->error);
    }
    torrent_cleanup(job);
    free(job);
    return 1;
}

#endif
