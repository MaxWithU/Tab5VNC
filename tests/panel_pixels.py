"""Exercise actual Turbo tile/CopyRect code in both panel formats.
Host zlib provides the raw DEFLATE stream in place of the ESP ROM decoder.
"""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
root=Path(__file__).resolve().parents[1]
shared=(root/'tests/direct24.c').read_text().split('int main(void)')[0]
shared=shared.replace("PanelPixel scanout[WIDTH*HEIGHT],","PanelPixel backing[WIDTH*HEIGHT],*scanout=backing,")
frame=(root/'main/turbo_frame.h').read_text()
src=shared+r'''
#include <zlib.h>
#include <stdlib.h>
typedef int tinfl_status;
#define TINFL_STATUS_DONE 0
#define TINFL_STATUS_HAS_MORE_OUTPUT 2
static struct {z_stream state;uint8_t dict[32768];} storage,*inflater=&storage;
static void tinfl_init(z_stream *s){
    if(s->state)inflateEnd(s);
    memset(s,0,sizeof *s);assert(inflateInit2(s,-15)==Z_OK);
}
static int tinfl_decompress(z_stream *s,const uint8_t *p,size_t *n,uint8_t *base,uint8_t *o,size_t *sz,int flags){
    assert(o==base && *sz==32768 && !flags);
    s->next_in=(Bytef*)p;s->avail_in=*n;s->next_out=o;s->avail_out=*sz;
    int r=inflate(s,Z_NO_FLUSH);
    *sz-=s->avail_out;*n-=s->avail_in;
    return r==Z_STREAM_END?0:(r==Z_OK && !s->avail_out?2:-1);
}
static int be16(const uint8_t *p){return p[0]*256+p[1];}
static unsigned read32(const uint8_t *p){return be16(p)*65536u+be16(p+2);}
static int copy_count,z_count,tile_count,direct_count;
static int64_t tile_us;
static uint8_t *packet,*decoded;
static bool panel_copy(void *src,int x,int y,int w,int h){return false;}
#define LOG(...) ((void)0)
#define MAX(x,y) ((x)>(y)?(x):(y))
#define now() 0
static bool arrow_visible;
static int arrow;
static struct {int n,p[5];} visible;
#define mark_overlap(...) false
#define mark_box(...) ((void)0)
#define redraw_arrow() ((void)0)
''' + frame[frame.index('static bool inflate_pixels('):frame.index('    if(kind==1){')] + '''
    if(kind==1)return false; // Hardware JPEG is checked separately on the board.
    (void)total;
''' + frame[frame.index('    if(kind==2 && inflater)'):frame.index('static void turbo_present(')] + r'''
static uint8_t bgr[WIDTH*HEIGHT*3];
static void put(uint8_t *p,unsigned v){p[0]=v>>8;p[1]=v;}
static void rect(int x,int y,int w,int h){
    put(packet+3,x);put(packet+5,y);put(packet+7,w);put(packet+9,h);
}
static void check(int x,int y,int w,int h,int direct){
    size_t n=w*h*3;
    memset(scanout,0x51,sizeof backing);memset(reference,0x51,sizeof reference);
    memset(missing,0,sizeof missing);memcpy(turbo_pixels(),reference,sizeof reference);
    save_exit();panel_jpeg=tiles_ready=direct;
    for(int j=0;j<h;j++)for(int i=0;i<w;i++){
        unsigned t=j*w+i;
        uint8_t b=t,g=t>>7,r=(t*31)>>3;
        bgr[t*3]=b;bgr[t*3+1]=g;bgr[t*3+2]=r;
#if TAB5_PANEL_BITS==16
        reference[(y+j)*HEIGHT+x+i]=(r/8)*2048+(g/4)*32+b/8;
#else
        reference[(y+j)*HEIGHT+x+i]=(Pixel24){b,g,r};
#endif
    }
    packet[0]=70;packet[1]=1;packet[2]=2;rect(x,y,w,h);
    z_stream s={0};assert(deflateInit2(&s,1,Z_DEFLATED,-15,8,Z_DEFAULT_STRATEGY)==Z_OK);
    s.next_in=bgr;s.avail_in=n;s.next_out=packet+15;s.avail_out=4*1024*1024-15;
    assert(deflate(&s,Z_FINISH)==Z_STREAM_END);
    unsigned len=s.total_out;deflateEnd(&s);
    put(packet+11,len>>16);put(packet+13,len);
    assert(turbo_frame(15+len,false));
    clean_tiles(0,0,HEIGHT,WIDTH);
    assert(!memcmp(turbo_pixels(),reference,sizeof reference));
    for(int j=1194;j<WIDTH;j++)memset(reference+j*HEIGHT,0x51,52*PANEL_BYTES);
    assert(!memcmp(scanout,reference,sizeof backing));
    if(w>=160 && h>=80 && y<1000){
        uint8_t keep[4];memcpy(keep,packet+15,4);
        packet[2]=3;rect(320,960,160,80);put(packet+11,0);put(packet+13,4);
        put(packet+15,x);put(packet+17,y);assert(turbo_frame(19,false));
        for(int j=0;j<80;j++)assert(!memcmp(scanout+(960+j)*HEIGHT+320,reference+(y+j)*HEIGHT+x,160*PANEL_BYTES));
        put(packet+15,719);assert(!turbo_frame(19,false));memcpy(packet+15,keep,4);
    }
    packet[2]=2;rect(x,y,w,h);put(packet+11,len>>16);put(packet+13,len-1);
    assert(!turbo_frame(14+len,false));
}
int main(void){
    packet=malloc(4*1024*1024);decoded=malloc(sizeof backing);
    assert(packet && decoded);
    for(unsigned i=0;i<65536;i++)assert(quantize565(panel_rgb(expand565(i)))==i);
    assert(tile_inflate_test());
    for(int d=0;d<=1;d++){
        check(0,0,720,1280,d);check(80,80,320,80,d);check(16,32,208,176,d);
        check(0,1120,560,160,d);check(0,0,720,80,d);
    }
    inflateEnd(&inflater->state);free(packet);free(decoded);
    puts("PASS " PANEL_NAME " raw DEFLATE, split pixels, staged/strided writes, Exit, CopyRect, malformed input and 65536 colors");
}
'''
with TemporaryDirectory() as d:
    exe=Path(d)/'pixels'
    for bits in [16,24]:
        subprocess.run(['cc','-I',root/'tests','-I',root/'main','-O2','-std=c11','-fsanitize=undefined',
                        f'-DTAB5_PANEL_BITS={bits}','-x','c','-','-lz','-o',exe],input=src,text=True,check=True)
        subprocess.run([exe],check=True,timeout=20)
