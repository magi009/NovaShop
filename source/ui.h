#ifndef NOVASHOP_UI_H
#define NOVASHOP_UI_H
#include <stdarg.h>
#include "font.h"

enum { W=1280,H=720 };
#ifdef __SWITCH2__
enum { FW=1920,FH=1080 };
#else
enum { FW=1280,FH=720 };
#endif
static Framebuffer ui_fb;
static int ui_live;
static int ui_retry_download;
static uint32_t *px;
static unsigned pitch;
static char ui_message[256];
static char ui_destination[120]="sdmc:/switchrom/";
static uint8_t atlas[GLYPH_W*GLYPH_H*GLYPH_N];
static const uint32_t fg=0xf0f2fb, muted=0x9ca4bf, line=0x282e49, panel=0x161b30, hi=0x301f59, accent=0xbb8bff;

static uint32_t ink(uint32_t c){return 0xff000000u|((c&255u)<<16)|(c&0xff00u)|((c>>16)&255u);}
static uint32_t grad(uint32_t c,uint32_t d,int a,int b){
    unsigned r=(((c>>16)&255)*(b-a)+((d>>16)&255)*a)/b;
    unsigned g=(((c>>8)&255)*(b-a)+((d>>8)&255)*a)/b;
    unsigned bl=((c&255)*(b-a)+(d&255)*a)/b;
    return (r<<16)|(g<<8)|bl;
}
static void box(int x,int y,int w,int h,uint32_t c){
    int l=x*FW/W,t=y*FH/H,r=(x+w)*FW/W,b=(y+h)*FH/H;
    if(l<0)l=0;
    if(t<0)t=0;
    if(r>FW)r=FW;
    if(b>FH)b=FH;
    for(int j=t;j<b;j++){
        uint32_t *row=px+(size_t)j*pitch;
        for(int i=l;i<r;i++)row[i]=ink(c);
    }
}
static void fill(int x,int y,int w,int h,uint32_t from,uint32_t to){
    for(int i=0;i<h;i++)box(x,y+i,w,1,grad(from,to,i,h));
}
static void frame(int x,int y,int w,int h,uint32_t color,uint32_t border){
    box(x,y,w,h,border);
    box(x+1,y+1,w-2,h-2,color);
}
static int unpack(void){
    static uint8_t compressed[sizeof glyph_packed];
    size_t n=0;
    unsigned bits=0,acc=0;
    for(const unsigned char *p=(const unsigned char*)glyph_packed;*p&&*p!='=';p++){
        unsigned c=*p;
        unsigned v=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:c=='+'?62:63;
        acc=(acc<<6)|v;
        bits+=6;
        if(bits>=8){bits-=8;compressed[n++]=(uint8_t)(acc>>bits);}
    }
    uLongf size=sizeof atlas;
    return uncompress(atlas,&size,compressed,n)==Z_OK&&size==sizeof atlas;
}
static unsigned next_char(const unsigned char **p){
    unsigned v=*(*p)++;
    if(v<0x80)return v;
    unsigned tails=v>=0xf0?3:v>=0xe0?2:v>=0xc0?1:0;
    unsigned c=v&((1u<<(6-tails))-1);
    if(!tails)return '?';
    while(tails--){
        unsigned b=**p;
        if((b&0xc0)!=0x80)return '?';
        ++*p;c=(c<<6)|(b&63);
    }
    return c;
}
static unsigned glyph_id(unsigned c){
    if(c>=32&&c<127)return c-32;
    for(unsigned i=0;i<sizeof glyph_unicode/sizeof *glyph_unicode;i++)if(glyph_unicode[i]==c)return 95+i;
    return '?' - 32;
}
static void text(int x,int y,int size,int maxw,const char *s,uint32_t color){
    const unsigned char *p=(const unsigned char *)s;
    uint32_t c=ink(color);
    int xx=x*FW/W,top=y*FH/H,limit=(x+maxw)*FW/W;
    int scale=size*FW/W, end=top+GLYPH_H*scale/32;
    if(scale<1)return;
    while(*p&&xx<limit){
        unsigned g=glyph_id(next_char(&p));
        int advance=(glyph_width[g]*scale+16)/32;
        int glyphend=xx+GLYPH_W*scale/32;
        if(xx+advance>limit)break;
        if(glyphend>limit)glyphend=limit;
        if(glyphend>FW)glyphend=FW;
        for(int yy=top;yy<end&&yy<FH;yy++) {
            if(yy<0)continue;
            const uint8_t *mask=atlas+g*GLYPH_W*GLYPH_H+((yy-top)*32/scale)*GLYPH_W;
            uint32_t *row=px+(size_t)yy*pitch;
            for(int i=xx;i<glyphend;i++){
                if(i<0)continue;
                unsigned a=mask[(i-xx)*32/scale],b=255-a;
                if(a==255)row[i]=c;
                else if(a){
                    uint32_t old=row[i];
                    unsigned rr=((c&255)*a+(old&255)*b)/255;
                    unsigned gg=(((c>>8)&255)*a+((old>>8)&255)*b)/255;
                    unsigned bb=(((c>>16)&255)*a+((old>>16)&255)*b)/255;
                    row[i]=0xff000000u|(bb<<16)|(gg<<8)|rr;
                }
            }
        }
        xx+=advance;
    }
}
static void ui_note(const char *fmt,...){
    va_list a;va_start(a,fmt);vsnprintf(ui_message,sizeof ui_message,fmt,a);va_end(a);
}
static Result ui_open(void){
    if(!unpack())return MAKERESULT(Module_Libnx,LibnxError_BadInput);
    Result r=framebufferCreate(&ui_fb,nwindowGetDefault(),FW,FH,PIXEL_FORMAT_RGBA_8888,2);
    if(R_FAILED(r))return r;
    r=framebufferMakeLinear(&ui_fb);
    if(R_FAILED(r))framebufferClose(&ui_fb);
    else ui_live=1;
    return r;
}
static const char *const tabs[]={"Inicio","Catálogo","Servidores","Descargas","Explorador","Ajustes"};
static const char *const tab_icon[]={"H","C","+","V","SD","*"};
enum { N_TABS=6 };
static int ui_begin(int tab,const char *heading,const char *subtitle){
    if(!ui_live)return 0;
    u32 stride=0;
    px=framebufferBegin(&ui_fb,&stride);
    if(!px)return 0;
    pitch=stride/4;
    fill(0,0,W,H,0x111424,0x0b0d19);
    box(0,0,236,H,0x101222);
    box(235,0,1,H,line);
    fill(26,27,40,40,0x884bea,0x5525a7);
    text(36,30,25,25,"N",fg);
    text(76,25,27,153,"NovaShop",fg);
    text(78,58,12,141,"BIBLIOTECA PERSONAL",muted);
    for(int i=0;i<N_TABS;i++){
        int y=121+i*56;
        if(i==tab){box(14,y,208,45,hi);box(14,y,3,45,accent);}
        text(26,y+9,16,32,tab_icon[i],i==tab?accent:muted);
        text(65,y+7,20,145,tabs[i],i==tab?fg:muted);
    }
#ifdef __SWITCH2__
    text(24,666,14,193,"Switch 2 · 1080p",muted);
#else
    text(24,666,14,193,"Switch · 720p",muted);
#endif
    text(265,26,38,954,heading,fg);
    text(267,80,18,936,subtitle,muted);
    box(265,113,980,1,line);
    return 1;
}
static void ui_foot(const char *help){
    box(265,656,980,1,line);
    text(267,670,16,978,help,muted);
    framebufferEnd(&ui_fb);
}
enum { CAT_ALL,CAT_SWITCH,CAT_UPDATES,CAT_HOME,CAT_COMP,CAT_OTHER,CAT_COUNT };
static const char *const cats[]={"Todo","Respaldos","Actualizaciones","Homebrew","Comprimidos","Otros"};
static const char *const reasons[]={"Catálogo completo","Switch 1 y Switch 2","Parches NUP","Aplicaciones NRO","ZIP / RAR / 7Z","Cualquier otro formato"};
static const uint32_t category_color[]={0x7350d5,0xc03967,0x248663,0x5253d6,0x9c632e,0x326b99};
static const char *extension(const char *name){
    const char *p=strrchr(name,'.');return p&&p[1]?p+1:"Archivo";
}
static int kind(const char *name){
    const char *e=extension(name);
    if(!strcasecmp(e,"xci")||!strcasecmp(e,"nsp")||!strcasecmp(e,"nsz")||!strcasecmp(e,"xcz")||!strcasecmp(e,"nsp2")||!strcasecmp(e,"xci2"))return CAT_SWITCH;
    if(!strcasecmp(e,"nup"))return CAT_UPDATES;
    if(!strcasecmp(e,"nro")||!strcasecmp(e,"nacp")||!strcasecmp(e,"elf"))return CAT_HOME;
    if(!strcasecmp(e,"zip")||!strcasecmp(e,"rar")||!strcasecmp(e,"7z")||!strcasecmp(e,"tar")||!strcasecmp(e,"gz"))return CAT_COMP;
    return CAT_OTHER;
}
static void ui_home(int sel,const char *status){
    if(!ui_begin(0,"Tu biblioteca","Organiza y descarga desde tus fuentes personales."))return;
    fill(266,137,978,160,0x25294e,0x291a4b);
    for(int i=0;i<9;i++)box(1120+i*12,163+i*8,3,56,0x5f49a2);
    text(289,150,15,680,"NOVASHOP  /  EDICIÓN 0.9",0xd6bdff);
    text(287,180,39,886,"Tus archivos en un solo lugar",fg);
    text(290,240,19,870,status&&*status?status:"Homebrew público y archivo de prueba listos, sin configurar fuentes.",0xd3cce7);
    for(int i=0;i<CAT_COUNT;i++){
        int x=266+i%3*330,y=322+i/3*151;
        int on=sel==i;
        uint32_t cc=category_color[i];
        frame(x,y,318,129,on?0x28213d:panel,on?accent:line);
        fill(x+14,y+14,49,38,cc,grad(cc,0x100e20,1,3));
        char n[4];snprintf(n,sizeof n,"%02u",(unsigned)i+1);
        text(x+22,y+18,18,34,n,fg);
        text(x+14,y+61,23,290,cats[i],fg);
        text(x+16,y+97,15,286,reasons[i],muted);
    }
    ui_foot("L / R  Sección    A  Abrir    ZL  Probar descarga    X  URL directa    Y  Descargas    +  Salir");
}
static unsigned le16(const uint8_t *b){return b[0]|((unsigned)b[1]<<8);}
static uint32_t le32(const uint8_t *b){return b[0]|((uint32_t)b[1]<<8)|((uint32_t)b[2]<<16)|((uint32_t)b[3]<<24);}
static int cover(const char *name,int x,int y,int w,int h){
    if(strpbrk(name,"/\\:"))return 0;
    // Optional BMPs use the complete filename, e.g. covers/backup.zip.bmp.
    if(strchr(name,'/')||strchr(name,'\\')||strchr(name,':')||name[0]=='.')return 0;
    char path[300];int n=snprintf(path,sizeof path,"sdmc:/switch/NovaShop/covers/%s.bmp",name);
    if(n<0||(size_t)n>=sizeof path)return 0;
    FILE *f=fopen(path,"rb");
    if(!f){
        const char *suffix=strrchr(name,'.');
        if(suffix&&(!strcasecmp(suffix,".rar")||!strcasecmp(suffix,".zip"))){
            int prefix=(int)(suffix-name);
            snprintf(path,sizeof path,"sdmc:/switch/NovaShop/covers/%.*s.bmp",prefix,name);
            f=fopen(path,"rb");
        }
    }
    if(!f)return 0;
    uint8_t hdr[54],row[3072];
    int ok=fread(hdr,1,sizeof hdr,f)==sizeof hdr;
    if(!ok||hdr[0]!='B'||hdr[1]!='M'||le32(hdr+14)<40||le16(hdr+26)!=1||le16(hdr+28)!=24||le32(hdr+30)!=0){fclose(f);return 0;}
    uint32_t sw=le32(hdr+18),raw=le32(hdr+22),off=le32(hdr+10);
    int top=raw>0x7fffffffu;
    uint32_t sh=top?0u-raw:raw;
    if(sw<1||sw>1024||sh<1||sh>1024||off<54||off>1048576){fclose(f);return 0;}
    uint32_t srcstride=(sw*3+3)&~3u;
    int left=x*FW/W,right=(x+w)*FW/W,y0=y*FH/H,y1=(y+h)*FH/H;
    uint32_t dw=(uint32_t)(right-left),dh=(uint32_t)(y1-y0),last=UINT32_MAX;
    uint32_t cropw=sw,croph=sh;
    if(sw*dh>sh*dw)cropw=sh*dw/dh;
    else croph=sw*dh/dw;
    if(!cropw)cropw=1;
    if(!croph)croph=1;
    for(int j=y0;j<y1;j++){
        uint32_t sy=(sh-croph)/2+(uint32_t)(j-y0)*croph/dh;
        if(!top)sy=sh-1-sy;
        if(last!=sy){
            if(fseek(f,off+sy*srcstride,SEEK_SET)||fread(row,1,srcstride,f)!=srcstride){fclose(f);return 0;}
            last=sy;
        }
        for(int i=left;i<right;i++){
            uint32_t sx=(sw-cropw)/2+(uint32_t)(i-left)*cropw/dw;
            uint8_t *p=row+sx*3;
            px[(size_t)j*pitch+i]=0xff000000u|((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2];
        }
    }
    fclose(f);return 1;
}
static void ui_catalog(char names[][240],const int *items,int count,int sel,int cat,const char *query,const char *status,const char *const *sources){
    char sub[260];snprintf(sub,sizeof sub,"%s  ·  %d archivos%s%s",cats[cat],count,*query?"  ·  Buscar: ":"",query);
    if(!ui_begin(1,"Catálogo",sub))return;
    int start=sel/8*8;
    for(int i=start;i<count&&i<start+8;i++){
        const char *name=names[items[i]];
        int j=i-start,x=266+j%4*247,y=136+j/4*249;
        const char *source=sources[items[i]];
        int k=source?CAT_SWITCH:kind(name);
        uint32_t cc=category_color[k];
        frame(x,y,235,230,i==sel?0x29213e:panel,i==sel?accent:line);
        if(!cover(name,x+7,y+7,221,145)){
            fill(x+7,y+7,221,145,cc,grad(cc,0x0c1020,3,4));
            box(x+22,y+25,34,43,0xf3e9ff);
            box(x+27,y+30,24,33,cc);
            box(x+31,y+51,16,2,fg);
            text(x+22,y+106,20,175,source?"BitTorrent":extension(name),fg);
        }
        text(x+12,y+162,18,211,name,fg);
        text(x+12,y+199,14,212,source?source:cats[k],muted);
    }
    if(!count){
        frame(266,136,979,169,panel,line);
        text(288,157,24,912,"No hay archivos para mostrar",fg);
        text(288,208,17,916,*query?"Sin coincidencias en las fuentes disponibles. Pulsa − para ver el estado web.":"Busca un nombre o añade una fuente en Servidores.",muted);
    }
    if(status&&*status)text(267,640,12,975,status,muted);
    ui_foot("L / R  Sección     A  Abrir     X  Buscar     Y  Categoría     ZR  Actualizar     −  Fuentes     B  Inicio");
}
static void ui_transfer(const char *name,const char *status,curl_off_t now,curl_off_t total,double rate,int active){
    if(!ui_begin(3,"Descargas",active?"Transferencia activa":"Última transferencia de esta sesión"))return;
    double p=total>0?(double)now/(double)total:0;
    if(p<0)p=0;
    if(p>1)p=1;
    frame(266,141,978,457,panel,line);
    int mode=name[0]?kind(name):CAT_OTHER;
    if(!name[0]||!cover(name,289,166,226,310)){
        fill(289,166,226,310,category_color[mode],0x10142a);
        text(310,406,28,185,name[0]?extension(name):"NovaShop",fg);
    }
    text(545,167,34,667,name[0]?name:"Sin descargas",fg);
    text(547,225,18,668,status,accent);
    char v[100],size[100],eta[60];
    int gib=now>=1073741824LL||total>=1073741824LL;
    double unit=gib?1073741824.0:1048576.0;
    const char *unit_label=gib?"GiB":"MiB";
    if(total>0)snprintf(size,sizeof size,"%.*f de %.*f %s     ·     %.0f%%",gib?3:2,(double)now/unit,gib?3:2,(double)total/unit,unit_label,p*100);
    else snprintf(size,sizeof size,"%.2f %s     ·     Tamaño desconocido",(double)now/unit,unit_label);
    snprintf(v,sizeof v,"%.2f MiB/s",rate/1048576.);
    double secs=rate>0&&total>now?(double)(total-now)/rate:0;
    if(secs>=3600&&secs<8640000){int n=(int)secs;snprintf(eta,sizeof eta,"%d h %02d min",n/3600,n/60%60);}
    else if(secs>=60&&secs<3600){int n=(int)secs;snprintf(eta,sizeof eta,"%d min %02d s",n/60,n%60);}
    else if(secs>0&&secs<60)snprintf(eta,sizeof eta,"%.0f s",secs);
    else strcpy(eta,"–");
    box(547,289,658,11,0x343750);
    if(p>0)box(547,289,(int)(658*p),11,accent);
    text(547,307,19,653,size,fg);
    const char *labels[]={"Velocidad media","Tiempo restante","Destino"};
    const char *values[]={v,eta,ui_destination};
    for(int i=0;i<3;i++){
        int x=547+i*220;
        frame(x,369,212,108,0x1b2138,line);
        text(x+12,382,15,184,labels[i],muted);
        text(x+12,422,i==2?12:19,190,values[i],fg);
    }
    text(289,514,16,891,active?"El avance verificable de una descarga puede quedar guardado.":"Vuelve a seleccionar el mismo archivo para continuar una descarga pausada.",muted);
    ui_foot(active?"B  Detener":ui_retry_download?"Y  Reintentar / reanudar     L / R  Sección     B  Atrás":"L / R  Sección     B  Atrás");
}
static void ui_info(int tab,const char *subtitle,const char *const *title,const char *const *detail,int count,int sel,const char *help){
    if(!ui_begin(tab,tabs[tab],subtitle))return;
    int start=sel<0?0:sel/7*7;
    for(int i=start;i<count&&i<start+7;i++){
        int y=137+(i-start)*70;
        frame(266,y,978,62,sel==i?hi:panel,sel==i?accent:line);
        text(280,y+3,19,948,title[i],fg);
        text(282,y+32,14,937,detail[i],muted);
    }
    ui_foot(help);
}
static void ui_explorer(const char *folder,char names[][240],char details[][80],const int *folders,int count,int sel){
    if(!ui_begin(4,"Explorador",folder))return;
    if(!count){
        frame(266,136,979,142,panel,line);
        text(286,156,26,927,"Carpeta vacía o no disponible",fg);
        text(288,220,17,935,"Las descargas guardadas aparecerán aquí.",muted);
    }else{
        int start=sel/7*7;
        for(int i=start;i<count&&i<start+7;i++){
            int y=136+(i-start)*70;
            frame(266,y,650,62,sel==i?hi:panel,sel==i?accent:line);
            text(283,y+4,19,618,names[i],fg);
            text(284,y+33,14,609,details[i],muted);
        }
        frame(932,136,313,476,panel,line);
        const char *name=names[sel];
        uint32_t cc=folders[sel]?category_color[CAT_OTHER]:category_color[kind(name)];
        if(folders[sel]||!cover(name,946,150,285,326)){
            fill(946,150,285,326,cc,0x161b30);
            text(963,405,28,252,folders[sel]?"Carpeta":extension(name),fg);
        }
        text(947,496,20,281,name,fg);
        text(947,552,15,281,folders[sel]?"A  Abrir carpeta":"A  Ver archivo u opciones",muted);
    }
    ui_foot("L / R  Sección     Cruceta  Mover     A  Abrir     B  Subir");
}
#endif
