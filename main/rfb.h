// RFB 3.3/3.7/3.8, little-endian RGB565. All callbacks run on one task.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#define WIDTH 1280
#define HEIGHT 720
typedef struct {
    int w,h;
    int rx,ry,rw,rh,encoding;
    bool pipeline;
    bool (*zlib_rect)(int,int,int,int);
    size_t capacity;
    const char *reason;
    uint16_t *pixels;
    bool (*read)(void *,size_t);
    bool (*write)(const void *,size_t);
    bool (*auth)(uint8_t *);
    void (*dirty)(int,int,int,int);
} Viewer;
static int be16(const uint8_t *b){return 256*b[0]+b[1];}
#define CHECK(x) do {if(!(x)) return false;} while(0)
static bool skip_bytes(Viewer *v,const uint8_t *p){
    uint8_t tmp[256];
    CHECK(!p[0] && p[1]<16);
    int n=p[1]*65536+be16(p+2);
    while(n>0){CHECK(v->read(tmp,n>256?256:n));n-=256;}
    return true;
}
static bool request(Viewer *v,bool incremental){
    // Request the entire framebuffer; crop locally. macOS may stop serving
    // incremental updates for a nonzero origin in a multi-display session.
    uint8_t b[]={3,incremental,0,0,0,0,v->w>>8,v->w,v->h>>8,v->h};
    return v->write(b,sizeof b);
}
static bool handshake(Viewer *v){
    uint8_t b[256];
    v->reason="Invalid RFB greeting";
    CHECK(v->read(b,12) && !memcmp(b,"RFB 003.",8));
    int ver=(b[8]=='0' && b[9]=='0' && b[10]=='7')?7:
        (memcmp(b+8,"008",3)>=0?8:3);
    memcpy(b,"RFB 003.008\n",12); b[10]='0'+ver;
    CHECK(v->write(b,12));
    uint8_t type=v->auth?2:1;
    v->reason=v->auth?"VNC password auth unavailable":"Enter VNC password";
    if(ver==3){
        CHECK(v->read(b,4) && !be16(b) && be16(b+2)==type);
    }else{
        CHECK(v->read(b,1));
        int n=b[0];
        CHECK(n && v->read(b,n) && memchr(b,type,n) && v->write(&type,1));
    }
    v->reason="VNC authentication failed";
    if(type==2) CHECK(v->read(b,16) && v->auth(b) && v->write(b,16));
    if(type==2 || ver==8) CHECK(v->read(b,4) && !be16(b) && !be16(b+2));
    v->reason="Server initialization failed";
    uint8_t shared=1;
    CHECK(v->write(&shared,1) && v->read(b,24));
    v->w=be16(b); v->h=be16(b+2);
    CHECK(v->w && v->h && skip_bytes(v,b+20));
    v->reason="Desktop exceeds memory limit";
    CHECK((size_t)v->w*v->h <= (v->capacity?v->capacity:WIDTH*HEIGHT));
    v->rx=v->ry=0;v->rw=v->w;v->rh=v->h;
    if(v->w==3640 && v->h==1920){v->rx=1080;v->rw=2560;v->rh=1440;}
    if(v->w==2360 && v->h==1920){v->rx=1080;v->rw=1280;v->rh=720;}
    if(v->w==1820 && v->h==960){v->rx=540;v->rw=1280;v->rh=720;}
    v->reason="Pixel format negotiation failed";
    uint8_t fmt[]={0,0,0,0,16,16,0,1,0,31,0,63,0,31,11,5,0,0,0,0};
    if(v->w>WIDTH || v->h>HEIGHT)v->zlib_rect=NULL;
    uint8_t enc[]={2,0,0,4,0,0,0,6,0,0,0,1,0,0,0,5,0,0,0,0};
    if(!v->zlib_rect){enc[3]=3;memmove(enc+4,enc+8,12);}
    return v->write(fmt,sizeof fmt)&&v->write(enc,4+4*enc[3])&&request(v,false);
}
static bool raw(Viewer *v,uint16_t *dst,int w,int h){
    for(int i=0;i<h;i++) CHECK(v->read(dst+i*v->w,w*2));
    return true;
}
static void fill(Viewer *v,uint16_t *dst,int w,int h,uint16_t color){
    for(int y=0;y<h;y++)for(int x=0;x<w;x++)dst[y*v->w+x]=color;
}
static bool hextile(Viewer *v,uint16_t *dst,int w,int h){
    uint16_t bg=0,fg=0;
    int start=dst-v->pixels;
    for(int y=0;y<h;y+=16){
      for(int x=0;x<w;x+=16){
        int a=w-x<16?w-x:16,b=h-y<16?h-y:16;
        uint16_t *tile=dst+y*v->w+x;
        uint8_t flags,n,xy[2];
        CHECK(v->read(&flags,1));
        if(flags&1){CHECK(raw(v,tile,a,b));continue;}
        if(flags&2)CHECK(v->read(&bg,2));
        if(flags&4)CHECK(v->read(&fg,2));
        fill(v,tile,a,b,bg);
        if(!(flags&8))continue;
        CHECK(v->read(&n,1));
        for(int i=0;i<n;i++){
            if(flags&16)CHECK(v->read(&fg,2));
            CHECK(v->read(xy,2));
            int u=xy[0]>>4,t=xy[0]&15,r=1+(xy[1]>>4),s=1+(xy[1]&15);
            CHECK(u+r<=a && t+s<=b);
            fill(v,tile+t*v->w+u,r,s,fg);
        }
      }
      if((y+16)%128==0 || y+16>=h){
          int row=y/128*128;
          v->dirty(start%v->w,start/v->w+row,w,h-row<128?h-row:128);
      }
    }
    return true;
}
static bool update(Viewer *v){
    uint8_t b[12];
    v->reason="Server disconnected";
    CHECK(v->read(b,1));
    v->reason="Unsupported server message";
    if(b[0]==2)return true;
    if(b[0]==3)return v->read(b,7)&&skip_bytes(v,b+3);
    CHECK(!b[0] && v->read(b,3));
    int count=be16(b+1);
    // One successor per update, overlapping server capture with receive/decode.
    bool early=v->pipeline && count>0;
    if(early && !request(v,true))return false;
    while(count--){
        v->reason="Invalid rectangle header";
        CHECK(v->read(b,12));
        if(be16(b+8)==65535 && be16(b+10)==65312)break;
        CHECK(!be16(b+8));
        int x=be16(b),y=be16(b+2),w=be16(b+4),h=be16(b+6),e=be16(b+10);
        v->reason="Desktop bounds changed";
        if(!w || !h){CHECK(e==0);continue;}
        CHECK(x+w<=v->w && y+h<=v->h);
        uint16_t *dst=v->pixels+y*v->w+x;
        v->reason="Frame decode failed";
        v->encoding=e;
        if(e==0){
            for(int row=0;row<h;row+=128){
                int rows=h-row<128?h-row:128;
                CHECK(raw(v,dst+row*v->w,w,rows));
                v->dirty(x,y+row,w,rows);
            }
            continue;
        }
        else if(e==5){CHECK(hextile(v,dst,w,h));continue;}
        else if(e==6 && v->zlib_rect){CHECK(v->zlib_rect(x,y,w,h));continue;}
        else if(e==1){
            CHECK(v->read(b,4));
            int sx=be16(b),sy=be16(b+2);
            CHECK(sx+w<=v->w && sy+h<=v->h);
            for(int i=0;i<h;i++){
                int row=y>sy?h-1-i:i;
                memmove(dst+row*v->w,v->pixels+(sy+row)*v->w+sx,w*2);
            }
        }else return false;
        v->dirty(x,y,w,h);
    }
    return early || request(v,true);
}
#undef CHECK
