#ifndef NOVASHOP_UI_H
#define NOVASHOP_UI_H
#include <stdarg.h>

enum { W=1280, H=720 };
static Framebuffer ui_fb;
static uint32_t *pixels;
static unsigned pitch;
static int ui_live;
static char ui_message[256];
static const uint8_t font[64][7] = {
 ['A'-32]={0x0e,0x11,0x11,0x1f,0x11,0x11,0x11},
 ['B'-32]={0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e},
 ['C'-32]={0x0f,0x10,0x10,0x10,0x10,0x10,0x0f},
 ['D'-32]={0x1e,0x11,0x11,0x11,0x11,0x11,0x1e},
 ['E'-32]={0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f},
 ['F'-32]={0x1f,0x10,0x10,0x1e,0x10,0x10,0x10},
 ['G'-32]={0x0f,0x10,0x10,0x17,0x11,0x11,0x0f},
 ['H'-32]={0x11,0x11,0x11,0x1f,0x11,0x11,0x11},
 ['I'-32]={0x1f,0x04,0x04,0x04,0x04,0x04,0x1f},
 ['J'-32]={0x01,0x01,0x01,0x01,0x11,0x11,0x0e},
 ['K'-32]={0x11,0x12,0x14,0x18,0x14,0x12,0x11},
 ['L'-32]={0x10,0x10,0x10,0x10,0x10,0x10,0x1f},
 ['M'-32]={0x11,0x1b,0x15,0x15,0x11,0x11,0x11},
 ['N'-32]={0x11,0x19,0x19,0x15,0x13,0x13,0x11},
 ['O'-32]={0x0e,0x11,0x11,0x11,0x11,0x11,0x0e},
 ['P'-32]={0x1e,0x11,0x11,0x1e,0x10,0x10,0x10},
 ['Q'-32]={0x0e,0x11,0x11,0x11,0x15,0x12,0x0d},
 ['R'-32]={0x1e,0x11,0x11,0x1e,0x14,0x12,0x11},
 ['S'-32]={0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e},
 ['T'-32]={0x1f,0x04,0x04,0x04,0x04,0x04,0x04},
 ['U'-32]={0x11,0x11,0x11,0x11,0x11,0x11,0x0e},
 ['V'-32]={0x11,0x11,0x11,0x11,0x11,0x0a,0x04},
 ['W'-32]={0x11,0x11,0x11,0x15,0x15,0x15,0x0a},
 ['X'-32]={0x11,0x11,0x0a,0x04,0x0a,0x11,0x11},
 ['Y'-32]={0x11,0x11,0x0a,0x04,0x04,0x04,0x04},
 ['Z'-32]={0x1f,0x01,0x02,0x04,0x08,0x10,0x1f},
 ['0'-32]={0x0e,0x11,0x13,0x15,0x19,0x11,0x0e},
 ['1'-32]={0x04,0x0c,0x04,0x04,0x04,0x04,0x0e},
 ['2'-32]={0x0e,0x11,0x01,0x02,0x04,0x08,0x1f},
 ['3'-32]={0x1e,0x01,0x01,0x06,0x01,0x01,0x1e},
 ['4'-32]={0x02,0x06,0x0a,0x12,0x1f,0x02,0x02},
 ['5'-32]={0x1f,0x10,0x10,0x1e,0x01,0x01,0x1e},
 ['6'-32]={0x06,0x08,0x10,0x1e,0x11,0x11,0x0e},
 ['7'-32]={0x1f,0x01,0x02,0x04,0x08,0x08,0x08},
 ['8'-32]={0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e},
 ['9'-32]={0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c},
 ['.'-32]={0x00,0x00,0x00,0x00,0x00,0x0c,0x0c},
 [','-32]={0x00,0x00,0x00,0x00,0x00,0x0c,0x08},
 [':'-32]={0x00,0x0c,0x0c,0x00,0x0c,0x0c,0x00},
 ['/'-32]={0x01,0x01,0x02,0x04,0x08,0x10,0x10},
 ['-'-32]={0x00,0x00,0x00,0x1f,0x00,0x00,0x00},
 ['_'-32]={0x00,0x00,0x00,0x00,0x00,0x00,0x1f},
 ['+'-32]={0x00,0x04,0x04,0x1f,0x04,0x04,0x00},
 ['%'-32]={0x19,0x1a,0x02,0x04,0x08,0x0b,0x13},
 ['?'-32]={0x0e,0x11,0x01,0x02,0x04,0x00,0x04},
 ['('-32]={0x02,0x04,0x08,0x08,0x08,0x04,0x02},
 [')'-32]={0x08,0x04,0x02,0x02,0x02,0x04,0x08},
 ['&'-32]={0x0c,0x12,0x14,0x0c,0x15,0x12,0x0d},
 ['!'-32]={0x04,0x04,0x04,0x04,0x04,0x00,0x04},
};

static uint32_t ink(uint32_t c) {
    return 0xff000000u | ((c & 255u) << 16) | (c & 0x00ff00u) | ((c >> 16) & 255u);
}
static void box(int x,int y,int w,int h,uint32_t c) {
    int x1=x+w, y1=y+h;
    if(x<0)x=0;
    if(y<0)y=0;
    if(x1>W)x1=W;
    if(y1>H)y1=H;
    if(x>=x1 || y>=y1)return;
    c=ink(c);
    for(int j=y;j<y1;j++) {
        uint32_t *p=pixels+(unsigned)j*pitch+x;
        for(int i=x;i<x1;i++) *p++=c;
    }
}
static void rounded(int x,int y,int w,int h,uint32_t c) {
    box(x+8,y,w-16,h,c); box(x,y+8,w,h-16,c);
    box(x+3,y+3,w-6,h-6,c);
}
static unsigned read_char(const unsigned char **s) {
    unsigned c=*(*s)++;
    if(c<128)return c;
    if(c==0xc3 && **s>=0x80 && **s<=0xbf) {
        unsigned b=*(*s)++;
        if((b>=0x80&&b<=0x85)||(b>=0xa0&&b<=0xa5))return 'A';
        if((b>=0x88&&b<=0x8b)||(b>=0xa8&&b<=0xab))return 'E';
        if((b>=0x8c&&b<=0x8f)||(b>=0xac&&b<=0xaf))return 'I';
        if((b>=0x92&&b<=0x96)||(b>=0xb2&&b<=0xb6))return 'O';
        if((b>=0x99&&b<=0x9c)||(b>=0xb9&&b<=0xbc))return 'U';
        if(b==0x91||b==0xb1)return 'N';
        if(b==0x87||b==0xa7)return 'C';
        return '?';
    }
    while((**s & 0xc0)==0x80)++*s;
    return '?';
}
static void label(int x,int y,int scale,int maxw,const char *str,uint32_t c) {
    const unsigned char *s=(const unsigned char *)str;
    int right=x+maxw;
    while(*s && x+5*scale<=right) {
        unsigned ch=read_char(&s);
        if(ch>='a'&&ch<='z')ch-=32;
        if(ch<32||ch>95)ch='?';
        for(int row=0;row<7;row++)
            for(int col=0;col<5;col++)
                if(font[ch-32][row]&(16>>col)) box(x+col*scale,y+row*scale,scale,scale,c);
        x+=scale*6;
    }
}
static void ui_note(const char *fmt,...) {
    va_list a;
    va_start(a,fmt);
    vsnprintf(ui_message,sizeof ui_message,fmt,a);
    va_end(a);
}
static Result ui_open(void) {
    Result rc=framebufferCreate(&ui_fb,nwindowGetDefault(),W,H,PIXEL_FORMAT_RGBA_8888,2);
    if(R_FAILED(rc))return rc;
    rc=framebufferMakeLinear(&ui_fb);
    if(R_FAILED(rc))framebufferClose(&ui_fb);
    else ui_live=1;
    return rc;
}
static int ui_begin(const char *section) {
    if(!ui_live)return 0;
    u32 stride=0;
    pixels=framebufferBegin(&ui_fb,&stride);
    if(!pixels)return 0;
    pitch=stride/4;
    for(int y=0;y<H;y++)box(0,y,W,1,((18+y/70)<<16)|((11+y/180)<<8)|(34+y/21));
    rounded(44,32,52,52,0xa66aff);
    label(55,43,4,34,"N",0x160d26);
    label(114,34,4,500,"NOVASHOP",0xf7efff);
    label(116,68,2,530,"RESPALDOS PERSONALES / V0.5",0xc1acd8);
    rounded(902,38,334,40,0x352451);
    label(920,51,2,297,section,0xf2dfff);
    box(44,104,1192,2,0x61488b);
    return 1;
}
static void footer(const char *s) {
    box(44,650,1192,2,0x61488b);
    label(48,674,2,1180,s,0xe4d4fb);
}
static void tile(int x,int focus,const char *key,const char *title,const char *sub,const char *hint) {
    rounded(x,344,380,200,focus?0xcc9aff:0x493362);
    rounded(x+3,347,374,194,focus?0x573479:0x291d40);
    rounded(x+22,365,46,43,focus?0xdab6ff:0x493362);
    label(x+33,375,3,30,key,focus?0x241231:0xe8d6ff);
    label(x+22,430,3,344,title,0xfff7ff);
    label(x+22,465,2,344,sub,0xd8c9ec);
    label(x+22,508,2,344,hint,0xe9b8ff);
}
static void ui_home(int sel,const char *last_name,const char *last_status) {
    if(!ui_begin("01 / INICIO"))return;
    rounded(44,134,1192,184,0x3c235c);
    box(44,162,5,128,0xe1a4ff);
    label(75,158,2,810,"GESTOR DE DESCARGAS",0xe1a4ff);
    label(75,199,5,1100,"TU BIBLIOTECA, TU SERVIDOR",0xfff7ff);
    label(75,268,2,1100,"DESCARGA ARCHIVOS A SDMC:/SWITCHROM/",0xe8daff);
    tile(44,sel==0,"A","URL DIRECTA","PEGA UN ENLACE HTTP(S)","ABRIR TECLADO");
    tile(450,sel==1,"X","CATALOGO","EXPLORA TU LISTA LOCAL","VER ARCHIVOS");
    tile(856,sel==2,"Y","DESCARGAS",last_name[0]?last_name:"SIN DESCARGAS TODAVIA","VER ULTIMO ESTADO");
    rounded(44,572,1192,52,0x2c2044);
    label(65,589,2,1145,last_status[0]?last_status:"LISTO / ELIGE UNA TARJETA PARA EMPEZAR",0xe3d0ff);
    footer("CRUCETA: MOVER    A: ABRIR    X: CATALOGO    Y: DESCARGAS    +: SALIR");
    framebufferEnd(&ui_fb);
}
static void ui_catalog(char names[][240],int count,int sel) {
    if(!ui_begin("02 / CATALOGO"))return;
    char page[64];
    snprintf(page,sizeof page,"CATALOGO LOCAL / %d ARCHIVOS",count);
    label(46,139,3,1160,page,0xf4e8ff);
    const int visible=7;
    int start=sel/visible*visible;
    for(int i=start;i<count&&i<start+visible;i++) {
        int y=190+(i-start)*60;
        rounded(44,y,1192,52,sel==i?0x70449b:0x2c2044);
        rounded(57,y+8,50,36,sel==i?0xe9b8ff:0x523773);
        char index[12]; snprintf(index,sizeof index,"%02d",i+1);
        label(69,y+18,2,28,index,sel==i?0x201230:0xeedfff);
        label(125,y+18,2,1010,names[i],0xfff7ff);
        if(sel==i)label(1165,y+18,2,52,"A",0xfff7ff);
    }
    if(!count) {
        rounded(44,218,1192,140,0x2c2044);
        label(70,248,3,1120,ui_message,0xfff7ff);
        label(70,307,2,1120,"SDMC:/SWITCH/NOVASHOP/CATALOG.TSV",0xd7bee9);
    }
    footer("ARRIBA / ABAJO: ELEGIR    A: DESCARGAR    B: VOLVER");
    framebufferEnd(&ui_fb);
}
static void ui_transfer(const char *name,const char *status,curl_off_t now,curl_off_t total,double rate,int active) {
    if(!ui_begin("03 / DESCARGAS"))return;
    double p=total>0?(double)now/(double)total:0.0;
    if(p<0)p=0;
    if(p>1)p=1;
    char pct[24],mib[80],speed[48],eta[48];
    if(total>0) {
        snprintf(pct,sizeof pct,"%.0f%%",p*100);
        snprintf(mib,sizeof mib,"%.2f / %.2f MIB",(double)now/1048576.0,(double)total/1048576.0);
    }else {
        snprintf(pct,sizeof pct,"--");
        snprintf(mib,sizeof mib,"%.2f MIB / TOTAL DESCONOCIDO",(double)now/1048576.0);
    }
    snprintf(speed,sizeof speed,"%.2f MIB/S",rate/1048576.0);
    if(rate>0&&total>now)snprintf(eta,sizeof eta,"%.0f S",(double)(total-now)/rate);
    else snprintf(eta,sizeof eta,"--");
    rounded(44,136,1192,476,0x2d2046);
    rounded(72,163,145,34,0x533375);
    label(84,173,2,120,active?"EN CURSO":"ESTADO",0xf2dfff);
    label(74,221,4,1125,name[0]?name:"SIN DESCARGAS",0xfff7ff);
    label(74,280,2,1125,status,0xe8c8ff);
    rounded(74,339,1130,27,0x483365);
    int length=(int)(1130*p);
    if(length>=19)rounded(74,339,length,27,0xb97aff);
    else if(length>0)box(74,341,length,23,0xb97aff);
    label(74,386,2,920,mib,0xe4d5f1);
    label(1044,380,4,160,pct,0xf9edff);
    for(int i=0;i<3;i++)rounded(74+i*380,438,360,128,0x392852);
    label(95,464,2,318,"VELOCIDAD MEDIA",0xd9c0f2);
    label(95,506,3,318,speed,0xfff7ff);
    label(475,464,2,318,"TIEMPO RESTANTE",0xd9c0f2);
    label(475,506,3,318,eta,0xfff7ff);
    label(855,464,2,318,"DESTINO",0xd9c0f2);
    label(855,506,2,318,"SDMC:/SWITCHROM/",0xfff7ff);
    footer(active?"B: CANCELAR DESCARGA":"B: VOLVER");
    framebufferEnd(&ui_fb);
}
#endif
