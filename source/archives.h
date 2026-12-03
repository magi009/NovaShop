#ifndef NOVASHOP_ARCHIVES_H
#define NOVASHOP_ARCHIVES_H
#include <archive.h>
#include <archive_entry.h>

static int archive_name(const char *n){
    const char *e=extension(n);
    return !strcasecmp(e,"zip")||!strcasecmp(e,"rar");
}
static int is_rar(const char *n){return !strcasecmp(extension(n),"rar");}
static void secret_clear(char *p,size_t n){volatile char *v=p;while(n--)*v++=0;}
static int password_input(char *out,size_t size){
    SwkbdConfig k;
    Result r=swkbdCreate(&k,0);
    if(R_FAILED(r))return 0;
    swkbdConfigMakePresetDefault(&k);
    swkbdConfigSetHeaderText(&k,"Contraseña del archivo (no se guarda)");
    swkbdConfigSetPasswordFlag(&k,true);
    r=swkbdShow(&k,out,size);
    swkbdClose(&k);
    return R_SUCCEEDED(r)&&*out;
}
static int archive_safe_path(const char *src,char *out,size_t cap){
    if(!src||!*src||*src=='/'||*src=='\\')return 0;
    size_t len=strlen(src);unsigned depth=0;
    while(len&&src[len-1]=='/')--len;
    if(!len||len>=cap)return 0;
    memcpy(out,src,len);out[len]=0;
    const char *p=out;
    for(;;){
        const char *end=strchr(p,'/');
        size_t n=end?(size_t)(end-p):strlen(p);
        char seg[240];
        if(!n||n>=sizeof seg||++depth>16)return 0;
        memcpy(seg,p,n);seg[n]=0;
        if(!safe_name(seg))return 0;
        if(!end)return 1;
        p=end+1;
    }
}
static int create_tree_dirs(char *p,size_t rootlen,int folder){
    for(char *q=p+rootlen+1;*q;q++){
        if(*q!='/')continue;
        *q=0;
        struct stat st;
        int ok=mkdir(p,0777)==0||(errno==EEXIST&&stat(p,&st)==0&&S_ISDIR(st.st_mode));
        *q='/';
        if(!ok)return 0;
    }
    if(folder){
        struct stat st;
        return mkdir(p,0777)==0||(errno==EEXIST&&stat(p,&st)==0&&S_ISDIR(st.st_mode));
    }
    return 1;
}
static int purge_staging(const char *base){
    DIR *d=opendir(base);
    if(!d)return 0;
    struct dirent *e;int ok=1;
    while((e=readdir(d))){
        if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
        char p[768];
        int n=snprintf(p,sizeof p,"%s/%s",base,e->d_name);
        if(n<0||(size_t)n>=sizeof p){ok=0;continue;}
        struct stat st;
        if(stat(p,&st)!=0)ok=0;
        else if(S_ISDIR(st.st_mode)){if(!purge_staging(p))ok=0;}
        else if(remove(p)!=0)ok=0;
    }
    closedir(d);
    return rmdir(base)==0&&ok;
}
enum { AR_OK,AR_BAD,AR_SECRET,AR_CANCEL };
static int status_needs_secret(const char *err){
    return err&&(contains(err,"passphrase")||contains(err,"password")||contains(err,"encrypted")||contains(err,"encryption"));
}
static struct archive *open_zip_rar(const char *path,const char *secret){
    struct archive *a=archive_read_new();
    if(!a)return NULL;
    archive_read_support_format_zip(a);
    archive_read_support_format_rar(a);
    archive_read_support_format_rar5(a);
    if(secret&&*secret)archive_read_add_passphrase(a,secret);
    (void)archive_read_open_filename(a,path,64*1024);
    return a;
}
static char ar_names[128][300],ar_details[128][75];
static const char *ar_titles[128],*ar_subtitles[128];
static int ar_count;
static int archive_process(const char *parent,const char *name,const char *secret,int extract){
    char path[720],dest[720],staging[640],why[160]="No se pudo abrir el archivo.";
    if(!safe_name(name)||!archive_name(name))return AR_BAD;
    snprintf(path,sizeof path,"%s/%s",parent,name);
    snprintf(dest,sizeof dest,"%s/%s_extraido",parent,name);
    snprintf(staging,sizeof staging,"%s/.novashop-extract-XXXXXX",parent);
    uint64_t ceiling=128ULL*1024*1024*1024,bytes=0;
    struct statvfs st;
    if(extract&&statvfs(parent,&st)==0){
       uint64_t unit=st.f_frsize?st.f_frsize:st.f_bsize;
       if(unit&&st.f_bavail<=UINT64_MAX/unit&&st.f_bavail*unit<ceiling)ceiling=st.f_bavail*unit;
    }
    if(extract&&!destination_available(dest))return AR_BAD;
    struct archive *a=open_zip_rar(path,secret);
    if(!a){ui_note("%s",why);return AR_BAD;}
    int result=AR_BAD,staged=0,encrypted=0;
    int n=0,rc=ARCHIVE_FATAL;
    struct archive_entry *entry;
    time_t last_draw=0;
    ar_count=0;
    if(extract){
        if(!mkdtemp(staging)){snprintf(why,sizeof why,"No se pudo crear el temporal: %s",strerror(errno));goto done;}
        staged=1;
        ui_transfer(name,"Extrayendo · X o B para cancelar",0,0,0,1);
    }
    while((rc=archive_read_next_header(a,&entry))==ARCHIVE_OK){
        padUpdate(&pad);
        if(!appletMainLoop()||(padGetButtonsDown(&pad)&(HidNpadButton_X|HidNpadButton_B))){
            result=AR_CANCEL;snprintf(why,sizeof why,"Operación cancelada.");goto done;
        }
        if(++n>10000){snprintf(why,sizeof why,"El comprimido tiene demasiadas entradas.");goto done;}
        int locked=archive_entry_is_encrypted(entry)>0;
        if(locked)encrypted=1;
        const char *rel=archive_entry_pathname_utf8(entry);
        if(!rel)rel=archive_entry_pathname(entry);
        la_int64_t size=archive_entry_size(entry);
        mode_t kind=archive_entry_filetype(entry);
        if(!extract){
            if(ar_count<128){
                int j=ar_count++;
                snprintf(ar_names[j],sizeof ar_names[j],"%s",rel?rel:"Entrada sin nombre");
                snprintf(ar_details[j],sizeof ar_details[j],"%s · %.2f MiB",locked?"Protegido":kind==AE_IFDIR?"Carpeta":"Archivo",size<0?0:(double)size/1048576.0);
                ar_titles[j]=ar_names[j];ar_subtitles[j]=ar_details[j];
            }
            rc=archive_read_data_skip(a);
            if(rc<ARCHIVE_OK)break;
            continue;
        }
        if(locked&&is_rar(name)){snprintf(why,sizeof why,"Este lector no admite RAR cifrados.");goto done;}
        if(locked&&(!secret||!*secret)){result=AR_SECRET;snprintf(why,sizeof why,"El ZIP requiere contraseña.");goto done;}
        char clean[360],target[768];
        if(!archive_safe_path(rel,clean,sizeof clean)||archive_entry_symlink(entry)||archive_entry_hardlink(entry)||
           (kind!=AE_IFDIR&&kind!=AE_IFREG)){
            snprintf(why,sizeof why,"El comprimido contiene una ruta o entrada no permitida.");goto done;
        }
        int len=snprintf(target,sizeof target,"%s/%s",staging,clean);
        if(len<0||(size_t)len>=sizeof target||!create_tree_dirs(target,strlen(staging),kind==AE_IFDIR)){
            snprintf(why,sizeof why,"No se pudo preparar la carpeta de extracción.");goto done;
        }
        if(kind==AE_IFDIR)continue;
        if(size>0&&(uint64_t)size>ceiling-bytes){
            snprintf(why,sizeof why,"Espacio insuficiente o tamaño por encima del límite.");goto done;
        }
        int fd=open(target,O_WRONLY|O_CREAT|O_EXCL,0666);
        if(fd<0){snprintf(why,sizeof why,"No se pudo crear el archivo extraído: %s",strerror(errno));goto done;}
        unsigned char chunk[32768];
        la_ssize_t r;
        int bad=0;
        while((r=archive_read_data(a,chunk,sizeof chunk))>0){
            padUpdate(&pad);
            if(!appletMainLoop()||(padGetButtonsDown(&pad)&(HidNpadButton_X|HidNpadButton_B))){
                result=AR_CANCEL;snprintf(why,sizeof why,"Extracción cancelada.");bad=1;break;
            }
            if((uint64_t)r>ceiling-bytes||write(fd,chunk,(size_t)r)!=r){
                snprintf(why,sizeof why,"Sin espacio o error de escritura en microSD.");bad=1;break;
            }
            bytes+=(uint64_t)r;
            time_t now=time(NULL);
            if(now!=last_draw){
                last_draw=now;
                ui_transfer(name,"Extrayendo · X o B para cancelar",(curl_off_t)bytes,0,0,1);
            }
        }
        int e=close(fd);
        if(bad)goto done;
        if(r<0){
            const char *err=archive_error_string(a);
            if(!is_rar(name)&&status_needs_secret(err)&&(!secret||!*secret))result=AR_SECRET;
            snprintf(why,sizeof why,"No se pudo extraer: %s",err?err:"archivo dañado o cifrado no compatible.");
            goto done;
        }
        if(e!=0){snprintf(why,sizeof why,"Error al cerrar el archivo extraído.");goto done;}
    }
    if(rc!=ARCHIVE_EOF){
        const char *err=archive_error_string(a);
        if(!is_rar(name)&&status_needs_secret(err)&&(!secret||!*secret))result=AR_SECRET;
        if(is_rar(name)&&(status_needs_secret(err)||encrypted))snprintf(why,sizeof why,"Este lector no admite RAR cifrados.");
        else snprintf(why,sizeof why,"%s",err?err:"El comprimido no se pudo leer.");
        goto done;
    }
    if(!n){snprintf(why,sizeof why,"El comprimido no contiene archivos.");goto done;}
    if(extract){
        if(!destination_available(dest)||rename(staging,dest)!=0){
            snprintf(why,sizeof why,"No se pudo guardar la carpeta extraída sin sobrescribir.");goto done;
        }
        staged=0;snprintf(why,sizeof why,"Extracción completada. Se conservó el comprimido.");
    }else snprintf(why,sizeof why,"%d entradas%s",n,encrypted?" · contenido protegido":"");
    result=AR_OK;
done:
    archive_read_free(a);
    if(staged&&!purge_staging(staging))ui_note("%s No se pudo limpiar el temporal.",why);
    else ui_note("%s",why);
    return result;
}

static void archive_menu(const char *parent,const char *name){
    char path[720],sub[300],password[180]={0};
    snprintf(path,sizeof path,"%s/%s",parent,name);
    snprintf(sub,sizeof sub,"%s · %s",name,is_rar(name)?"RAR":"ZIP");
    const char *heads[]={"Abrir comprimido","Descomprimir","Borrar comprimido"};
    const char *details[]={"Ver los archivos dentro del ZIP o RAR sin extraerlos.","Extraer a una carpeta nueva y conservar el comprimido.","Eliminar solo el comprimido; requiere confirmación."};
    int selected=0,dirty=1,mode=0,item=0;
    while(appletMainLoop()){
        if(dirty){
            if(mode==0)ui_info(3,sub,heads,details,3,selected,"A  Elegir     B  Volver");
            else if(mode==1)ui_info(3,ui_message,ar_titles,ar_subtitles,ar_count,item,"Cruceta  Mover     B  Opciones");
            else if(mode==2){
                const char *h[]={"¿Borrar el comprimido?"};const char *d[]={name};
                ui_info(3,"Confirma antes de borrar",h,d,1,-1,"X  Confirmar borrado     B  Cancelar");
            }else ui_transfer(name,ui_message,0,0,0,0);
            dirty=0;
        }
        padUpdate(&pad);u64 b=padGetButtonsDown(&pad);
        if(b&HidNpadButton_B){if(!mode)break;mode=0;dirty=1;}
        else if(mode==2&&(b&HidNpadButton_X)){
            if(remove(path)==0){ui_note("Comprimido borrado.");break;}
            ui_note("No se pudo borrar: %s",strerror(errno));mode=3;dirty=1;
        }else if(mode==1&&ar_count){
            if(b&HidNpadButton_Up){item=(item+ar_count-1)%ar_count;dirty=1;}
            if(b&HidNpadButton_Down){item=(item+1)%ar_count;dirty=1;}
        }else if(mode==0){
            if(b&HidNpadButton_Up){selected=(selected+2)%3;dirty=1;}
            if(b&HidNpadButton_Down){selected=(selected+1)%3;dirty=1;}
            if(b&HidNpadButton_A){
                if(selected==2)mode=2;
                else{
                    int rc=archive_process(parent,name,NULL,selected==1);
                    if(rc==AR_SECRET){
                        if(password_input(password,sizeof password))rc=archive_process(parent,name,password,selected==1);
                        else ui_note("No se indicó contraseña.");
                        secret_clear(password,sizeof password);
                    }
                    if(selected==0&&rc==AR_OK){mode=1;item=0;}
                    else mode=3;
                }
                dirty=1;
            }
        }
        svcSleepThread(16000000);
    }
    secret_clear(password,sizeof password);
}
#endif
