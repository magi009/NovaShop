#ifndef NOVASHOP_RESUME_H
#define NOVASHOP_RESUME_H

/* One hidden partial per URL, destination and set of verification metadata.
 * The final file is never used as a partial. */
struct Partial {
    char part[128],meta[128],etag[256],endpoint[4096];
    uint64_t bytes;
};

static void partial_paths(Partial *p,const char *dir,const char *url,const char *name,const DownloadExpected *expected){
    Sha256Context c;
    unsigned char digest[32];
    char key[65];
    sha256ContextCreate(&c);
    sha256ContextUpdate(&c,url,strlen(url)+1);
    sha256ContextUpdate(&c,name,strlen(name)+1);
    if(expected&&expected->has_size)sha256ContextUpdate(&c,&expected->size,sizeof expected->size);
    if(expected&&expected->has_hash)sha256ContextUpdate(&c,expected->sha,sizeof expected->sha);
    sha256ContextGetHash(&c,digest);
    for(size_t i=0;i<sizeof digest;i++)snprintf(key+2*i,3,"%02x",digest[i]);
    snprintf(p->part,sizeof p->part,"%s/.ns-%s.part",dir,key);
    snprintf(p->meta,sizeof p->meta,"%s/.ns-%s.meta",dir,key);
}
static int partial_remove(const char *path){
    return remove(path)==0||errno==ENOENT;
}
static int partial_clear(const Partial *p){
    int ok=partial_remove(p->part);
    return partial_remove(p->meta)&&ok;
}
static int partial_line(char *line,size_t cap,FILE *fp){
    if(!fgets(line,cap,fp))return 0;
    size_t n=strlen(line);
    if(!n||line[n-1]!='\n')return 0;
    line[n-1]=0;return 1;
}
static int partial_find(Partial *p,const DownloadExpected *expected){
    struct stat st;
    if(stat(p->part,&st)!=0)return 0;
    if(!S_ISREG(st.st_mode)||st.st_size<=0)return 0;
    p->bytes=(uint64_t)st.st_size;
    if(p->bytes>INT64_MAX||(expected&&expected->has_size&&
       (p->bytes>expected->size||(p->bytes==expected->size&&!expected->has_hash))))return 0;
    if(expected&&expected->has_hash)return 1;
    FILE *fp=fopen(p->meta,"r");
    if(!fp)return 0;
    int ok=partial_line(p->etag,sizeof p->etag,fp)&&strong_etag(p->etag,strlen(p->etag))&&
           partial_line(p->endpoint,sizeof p->endpoint,fp)&&supported_url(p->endpoint);
    fclose(fp);
    return ok;
}
static int partial_marker(const Partial *partial,const char *first,const char *endpoint){
    char temp[160];
    snprintf(temp,sizeof temp,"%s.tmp",partial->meta);
    FILE *fp=fopen(temp,"w");
    if(!fp)return 0;
    int ok=fprintf(fp,"%s\n",first)>0;
    if(ok&&endpoint)ok=fprintf(fp,"%s\n",endpoint)>0;
    if(ok&&(fflush(fp)!=0||fsync(fileno(fp))!=0))ok=0;
    if(fclose(fp)!=0)ok=0;
    if(ok&&rename(temp,partial->meta)==0)return 1;
    partial_remove(temp);
    return 0;
}

static void checkpoint_start(DownloadFile *file){
    file->checkpoint_checked=1;
    if(file->expected&&file->expected->has_hash){
        file->checkpointed=1;
        return;
    }
    char *endpoint=NULL;
    if(!*file->etag||curl_easy_getinfo(file->curl,CURLINFO_EFFECTIVE_URL,&endpoint)!=CURLE_OK||
       !endpoint||strlen(endpoint)>=sizeof file->partial->endpoint-1||strpbrk(endpoint,"\r\n")){
        partial_marker(file->partial,"pending",NULL);
        return;
    }
    file->checkpointed=partial_marker(file->partial,file->etag,endpoint);
}

/* Seed the full-file hash (and the existing HTML check) without buffering the file. */
static int partial_seed(const Partial *p,DownloadFile *file){
    FILE *fp=fopen(p->part,"rb");
    if(!fp)return 0;
    file->prefix_len=fread(file->prefix,1,sizeof file->prefix,fp);
    int ok=!ferror(fp)&&file->prefix_len<=p->bytes;
    if(ok&&file->expected&&file->expected->has_hash){
        unsigned char block[32768];
        uint64_t left=p->bytes-file->prefix_len;
        sha256ContextUpdate(&file->hash,file->prefix,file->prefix_len);
        while(left){
            size_t want=left>sizeof block?sizeof block:(size_t)left;
            if(fread(block,1,want,fp)!=want){ok=0;break;}
            sha256ContextUpdate(&file->hash,block,want);
            left-=want;
            padUpdate(&pad);
            if(!appletMainLoop()||(padGetButtonsDown(&pad)&HidNpadButton_B)){ok=-1;break;}
        }
    }
    if(fclose(fp)!=0&&ok>0)ok=0;
    return ok;
}

static void clean_interrupted_temporaries(const char *directory){
    DIR *dir=opendir(directory);
    if(!dir)return;
    struct dirent *entry;
    while((entry=readdir(dir))){
        const char *name=entry->d_name;
        size_t len=strlen(name);
        int legacy=len==16&&!strncmp(name,".novashop-",10)&&
            strspn(name+10,"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz")==6;
        int ours=len>=73&&!strncmp(name,".ns-",4)&&strspn(name+4,"0123456789abcdef")==64;
        if(!legacy&&(!ours||(strcmp(name+68,".part")&&strcmp(name+68,".meta")&&
                            strcmp(name+68,".meta.tmp"))))continue;
        char path[160];
        snprintf(path,sizeof path,"%s/%s",directory,name);
        struct stat st;
        if(stat(path,&st)!=0||!S_ISREG(st.st_mode))continue;
        if(legacy||!strcmp(name+68,".meta.tmp")||(!strcmp(name+68,".part")&&st.st_size==0)){
            partial_remove(path);
        }else if(!strcmp(name+68,".meta")){
            char data[160];
            snprintf(data,sizeof data,"%s/%.68s.part",directory,name);
            if(stat(data,&st)!=0){
                if(errno==ENOENT)partial_remove(path);
                continue;
            }
            FILE *fp=fopen(path,"r");
            if(!fp)continue;
            char marker[256];
            int pending=partial_line(marker,sizeof marker,fp)&&!strcmp(marker,"pending");
            fclose(fp);
            if(pending&&partial_remove(data))partial_remove(path);
        }
    }
    closedir(dir);
}

#endif
