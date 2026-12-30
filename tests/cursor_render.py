"""Compare the new stationary arrow with mark_box on simulated RGB565 and RGB888 scanout."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

root=Path(__file__).resolve().parents[1]
src=(root/'tests/direct24.c').read_text().split('int main(void)')[0]
marks=(root/'main/marks.h').read_text()
src+=r'''
#define MAX(x,y) ((x)>(y)?(x):(y))
#define MIN(x,y) ((x)<(y)?(x):(y))
typedef struct {int x,y;} Contact;
static struct {int n;Contact p[5];} visible;
static Contact arrow;
static bool arrow_visible=true,turbo_active=true;
static uint16_t front[WIDTH*HEIGHT];
#define direct_paint(...) ((void)0)
#define paint_from(...) ((void)0)
'''
src+=marks[marks.index('static bool arrow_pixel'):marks.index('static int64_t mark_until')]
src+=marks[marks.index('static void mark_box'):marks.index('static void repaint_marks')]
src+=r'''
#include "../main/turbo_cursor.h"
static void compare(int x,int y){
    arrow=(Contact){x,y};
    memcpy(scanout,turbo_pixels(),sizeof scanout);
    mark_box(arrow,true);
    memcpy(reference,scanout,sizeof scanout);
    memcpy(scanout,turbo_pixels(),sizeof scanout);
    memset(missing,0xff,sizeof missing);
    redraw_arrow();
    assert(!memcmp(scanout,reference,sizeof reference));
    clean_tiles(0,0,HEIGHT,WIDTH);
    arrow_visible=false;mark_box(arrow,false);arrow_visible=true;
    for(int i=0;i<WIDTH*HEIGHT;i++){
        PanelPixel p=turbo_pixels()[i],want=panel_pack((Pixel24){i,i*3,i*7});
        assert(!memcmp(&p,&want,sizeof p));
    }
    assert(!memcmp(scanout,turbo_pixels(),sizeof scanout));
}
int main(void){
    for(int i=0;i<WIDTH*HEIGHT;i++)turbo_pixels()[i]=panel_pack((Pixel24){i,i*3,i*7});
    (void)save_exit;(void)whole_tiles;(void)panel_written;
    build_arrow_mask();
    int xs[]={0,1,15,16,640,1193,1194,1261,1262,1279};
    int ys[]={0,1,51,52,79,80,360,694,695,719};
    for(int i=0;i<10;i++)for(int j=0;j<10;j++)compare(xs[i],ys[j]);
    puts("PASS " PANEL_NAME " 100 cursor positions, mirrors, Exit and clean tile restore");
}
'''
with TemporaryDirectory() as d:
    exe=Path(d)/'cursor'
    for bits in (16,24):
        args=['cc','-I',root/'tests','-O2','-std=c11','-Wall','-Werror','-fsanitize=undefined',f'-DTAB5_PANEL_BITS={bits}']
        subprocess.run(args+[root/'tests/direct24.c','-o',exe],check=True)
        subprocess.run([exe],check=True,timeout=20)
        subprocess.run(args+['-x','c','-','-o',exe],input=src,text=True,check=True)
        subprocess.run([exe],check=True,timeout=20)
