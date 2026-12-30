#include "../main/rfb.h"
#include <assert.h>
#include <stdio.h>
static uint16_t pixels[WIDTH*HEIGHT];
static const uint8_t *src;
static size_t left;
static int rects,limit_w=WIDTH,limit_h=HEIGHT;
static bool get(void *p,size_t n){
    if(n>left)return false;
    memcpy(p,src,n);src+=n;left-=n;return true;
}
static bool zlib_offered;
static uint8_t last_request[10];
static int requests;
static size_t unread;
static bool put(const void *p,size_t n){
    if(n>=8 && *(const uint8_t*)p==2)zlib_offered=((const uint8_t*)p)[7]==6;
    if(n==10){requests++;unread=left;memcpy(last_request,p,n);}
    return p && n;
}
static void draw(int x,int y,int w,int h){
    assert(x>=0 && y>=0 && x+w<=limit_w && y+h<=limit_h);rects++;
}
#define LOAD(a) do {src=a;left=sizeof a;} while(0)
static bool fake_zlib(int x,int y,int w,int h){return false;}
int main(void){
    Viewer v={.pixels=pixels,.read=get,.write=put,.dirty=draw};
    uint8_t hello[12+2+4+24]="RFB 003.008\n";
    hello[12]=1;hello[13]=1;hello[18]=5;hello[20]=2;hello[21]=208;
    LOAD(hello);assert(handshake(&v)&&!left&&v.w==1280&&v.h==720);
    v.zlib_rect=fake_zlib;LOAD(hello);assert(handshake(&v) && zlib_offered);
    uint8_t frame[]={
        0,0,0,3,
        0,0,0,0,0,2,0,2,0,0,0,0,1,0,2,0,3,0,4,0,
        0,0,0,1,0,2,0,2,0,0,0,1,0,0,0,0,
        0,4,0,0,0,4,0,4,0,0,0,5,14,5,0,6,0,1,0x11,0x11};
    LOAD(frame);assert(update(&v)&&!left&&rects==3);
    assert(pixels[WIDTH]==1&&pixels[2*WIDTH+1]==4&&pixels[4]==5&&pixels[WIDTH+5]==6);
    frame[sizeof frame-1]=0xff;LOAD(frame);assert(!update(&v));
    frame[4]=5;LOAD(frame);assert(!update(&v));
    LOAD(hello);left=13;assert(!handshake(&v));
    static uint16_t wide[3640*1920];
    memcpy(hello,"RFB 003.889",11);
    hello[18]=14;hello[19]=56;hello[20]=7;hello[21]=128;
    LOAD(hello);assert(!handshake(&v));
    v.capacity=3640*1920;v.pixels=wide;limit_w=3640;limit_h=1920;
    LOAD(hello);assert(handshake(&v) && v.w==3640 && v.h==1920);
    assert(!zlib_offered && v.zlib_rect==NULL);
    assert(be16(last_request+2)==0 && be16(last_request+4)==0);
    assert(be16(last_request+6)==3640 && be16(last_request+8)==1920);
    uint8_t bands[16+258]={0,0,0,1,4,56,0,0,0,1,0,129,0,0,0,0};
    rects=0;LOAD(bands);assert(update(&v)&&rects==2&&last_request[1]==1);
    assert(be16(last_request+2)==0 && be16(last_request+6)==3640 && v.rx==1080);
    uint8_t tiles[16+27]={0,0,0,1,4,56,0,0,0,1,0,129,0,0,0,5};
    for(int i=16;i<43;i+=3){tiles[i]=2;tiles[i+1]=23;}
    rects=0;LOAD(tiles);assert(update(&v)&&rects==2&&wide[128*3640+1080]==23);
    puts("PASS full Mac request and progressive Raw/Hextile");
    uint8_t edge[]={0,0,0,1,14,54,7,126,0,2,0,2,0,0,0,5,2,42,0};
    LOAD(edge);assert(update(&v) && wide[3640*1920-1]==42);
    v.pipeline=true;requests=0;
    LOAD(edge);assert(update(&v) && requests==1 && unread==sizeof edge-4);
    uint8_t bell[]={2};LOAD(bell);assert(update(&v) && requests==1);
    puts("PASS single early request and bell");
    edge[5]++;LOAD(edge);assert(!update(&v));
    puts("PASS Mac banner, 3640x1920, bottom-right tile and memory bounds");
    puts("PASS RFB 3.8, Raw, overlapping CopyRect, Hextile, bounds and truncation");
}
