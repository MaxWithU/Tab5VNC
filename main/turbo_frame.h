#pragma once
#include "esp_cache.h"
#include "turbo_rx.h"
static jpeg_decoder_handle_t turbo_jpeg;
static uint8_t *decoded;
static int jpeg_count,z_count,copy_count;
static int direct_count,tile_count;
static int64_t tile_us;
static bool turbo_open(void){
    memset(missing,0,sizeof missing);direct_count=tile_count=0;tile_us=0;
    size_t capacity=0;
    jpeg_decode_memory_alloc_cfg_t mem={.buffer_direction=JPEG_DEC_ALLOC_OUTPUT_BUFFER};
    jpeg_decode_engine_cfg_t cfg={.timeout_ms=500};
    decoded=jpeg_alloc_decoder_mem(WIDTH*HEIGHT*PANEL_BYTES,&mem,&capacity);
    return decoded && capacity>=WIDTH*HEIGHT*PANEL_BYTES && jpeg_new_decoder_engine(&cfg,&turbo_jpeg)==ESP_OK;
}
static void turbo_close(void){
    video_end();sound_end();
    if(turbo_jpeg)jpeg_del_decoder_engine(turbo_jpeg);
    turbo_jpeg=NULL;free(decoded);decoded=NULL;
    mbedtls_gcm_free(&up);mbedtls_gcm_free(&down);
    turbo_active=false;
}
static bool inflate_pixels(const uint8_t*,size_t,PanelPixel*,int,int,int);
static bool turbo_rect(int kind,int w,int h,uint8_t *data,size_t n,PanelPixel *old,uint8_t *output){
    size_t total=w*h*PANEL_BYTES;
    if(kind==1){
        // IDF 5.5 permits unaligned JPEG input. RX owns wire throughout playback.
        jpeg_decode_picture_info_t info;
        if(jpeg_decoder_get_info(data,n,&info)!=ESP_OK || info.width!=w || info.height!=h)return false;
        uint32_t len=0;
        jpeg_count++;
        return jpeg_decoder_process(turbo_jpeg,&panel_fmt,data,n,output,total,&len)==ESP_OK && len==total;
    }
    if(kind==2 && inflater){
        z_count++;
        return inflate_pixels(data,n,(PanelPixel*)output,w,h,w);
    }
    if(kind==3 && n==4){
        int sx=be16(data),sy=be16(data+2);
        if(sx+w>HEIGHT || sy+h>WIDTH)return false;
        for(int j=0;j<h;j++)memcpy(output+PANEL_BYTES*j*w,old+(sy+j)*HEIGHT+sx,w*PANEL_BYTES);
        copy_count++;return true;
    }
    return false;
}
#include "turbo_tiles.h"
static bool tiles_ready;
static bool turbo_frame(int n,bool initial){
    if(n<15 || packet[0]!=70 || !packet[1] || packet[1]>16)return false;
    PanelPixel *old=turbo_pixels()+WIDTH*HEIGHT;
    uint8_t *p=packet+2,*limit=packet+n;
    // Preserve the previous frame's copy sources before changing any rectangles.
    for(int i=0;i<packet[1];i++){
        if(limit-p<13)return false;
        int x=be16(p+1),y=be16(p+3),w=be16(p+5),h=be16(p+7);
        uint32_t size=read32(p+9);
        if(!size || size>(size_t)(limit-p-13) || !w || !h || (w|h)%16 || x+w>HEIGHT || y+h>WIDTH)return false;
        if(initial && (packet[1]!=1 || p[0]!=1 || w!=HEIGHT || h!=WIDTH))return false;
        if(p[0]==3){
            if(size!=4)return false;
            int sx=be16(p+13),sy=be16(p+15);
            if(sx+w>HEIGHT || sy+h>WIDTH)return false;
            clean_tiles(sx,sy,w,h);
            for(int j=0;j<h;j++){
                int off=(sy+j)*HEIGHT+sx;
                memcpy(old+off,turbo_pixels()+off,w*PANEL_BYTES);
            }
        }
        p+=13+size;
    }
    if(p!=limit)return false;
    unsigned overlays=0;
    p=packet+2;
    for(int i=0;i<packet[1];i++){
        int x=be16(p+1),y=be16(p+3),w=be16(p+5),h=be16(p+7);
        uint32_t size=read32(p+9);
        int top=WIDTH-y-h,bottom=WIDTH-y;
        if(arrow_visible && mark_overlap(arrow,top,x,bottom,x+w))overlays|=1;
        for(int k=0;k<visible.n;k++)
            if(mark_overlap(visible.p[k],top,x,bottom,x+w))overlays|=2u<<k;
        if(panel_jpeg && p[0]==1 && w==HEIGHT && y%16==0){
            if(turbo_rect(1,w,h,p+13,size,old,(uint8_t*)(scanout+y*HEIGHT)) && panel_written(y,h)){
                direct_count++;

                p+=13+size;
                continue;
            }
            panel_jpeg=false;
            LOG("Direct JPEG unavailable, reverting to staged decode");
            if(y+h>1194 && !panel_written(y,h))return false;
        }
        if(panel_jpeg && tiles_ready && whole_tiles(x,y,w,h)){
            int64_t t=now();
            if(!draw_tiles(p[0],x,y,w,h,p+13,size,old))return false;
            tile_us+=now()-t;tile_count++;
            p+=13+size;
            continue;
        }
        // Staged writes update both buffers, so invalid tiles can remain lazy.
        uint8_t *output=w==HEIGHT?(uint8_t*)(turbo_pixels()+y*HEIGHT):decoded;
        if(!turbo_rect(p[0],w,h,p+13,size,old,output)){
            LOG("Turbo rectangle failed kind=%u %dx%d size=%u",p[0],w,h,(unsigned)size);return false;
        }
        int rows=(!hmi_hide_corner_exit() && x<52 && y+h>1194)?MAX(0,1194-y):h;
        if(p[0]!=1 || !panel_copy(output,x,y,w,rows))rows=0;
        if(w!=HEIGHT){
            for(int j=0;j<h;j++)memcpy(turbo_pixels()+(y+j)*HEIGHT+x,output+j*w*PANEL_BYTES,w*PANEL_BYTES);
        }
        // CPU handles small tiles, lossless updates and the Exit overlay.
        for(int j=rows;j<h;j++){
            int off=(y+j)*HEIGHT+x;
            int skip=(!hmi_hide_corner_exit() && y+j>=1194 && x<52)?52-x:0;
            if(w>skip)memcpy(scanout+off+skip,output+(j*w+skip)*PANEL_BYTES,(w-skip)*PANEL_BYTES);
        }
        if(rows<h && esp_cache_msync(scanout+(y+rows)*HEIGHT+x,((h-rows-1)*HEIGHT+w)*PANEL_BYTES,
                           ESP_CACHE_MSYNC_FLAG_DIR_C2M|ESP_CACHE_MSYNC_FLAG_UNALIGNED)!=ESP_OK)return false;
        p+=13+size;
    }
    if(overlays&1){
        if(panel_jpeg && !visible.n)redraw_arrow();
        else mark_box(arrow,true);
    }
    for(int k=0;k<visible.n;k++)if(overlays&(2u<<k))mark_box(visible.p[k],true);
#ifdef TAB5_HAS_HMI
    osd_composite();
#endif
    return true;
}
static void turbo_present(void){
    int64_t crypto=0,idle=0;int internal=0,records=0;
    int64_t start=now(),render=0;
    int64_t previous=0,max_gap=0;
    int gaps=0,udp=0,drops=0,fixed=0;
    int64_t direct_us=0;
    int singles=0;
    const UBaseType_t normal=uxTaskPriorityGet(NULL);
    const bool keep_high=panel_jpeg && normal<7;
    if(keep_high)vTaskPrioritySet(NULL,7);
    bool initial=true;
    bytes=frames=0;jpeg_count=z_count=copy_count=0;
    viewer.reason="Turbo stream stopped";
    for(;;){
        if(!pump_inputs())return;
        int64_t wait=now();
        RxFrame f;
        while(!xQueueReceive(rx.ready,&f,pdMS_TO_TICKS(5)))if(!pump_inputs())return;
        idle+=now()-wait;
        packet=f.data;
        int n=f.length;
        if(video.standalone){
            drops+=f.skipped;
            RxFrame newer;
            if(f.seq && n>0 && xQueuePeek(rx.ready,&newer,0) && newer.seq>f.seq && newer.length>0){
                // The newer full image supersedes this one. Its receipt covers both.
                drops++;xQueueSend(rx.free_slot,&packet,0);continue;
            }
        }
        if(f.seq){
            if(initial || n<0)return;
            uint8_t result[6]={66,n>0};
            put32(result+2,f.seq);
            if(!secure_write(result,sizeof result))return;
            fixed+=f.fixed;
            if(!n){drops++;xQueueSend(rx.free_slot,&packet,0);continue;}
            udp++;
        }
        if(n<1)return;
        bytes+=n+20*f.records;crypto+=f.crypto;
        if(n==1 && packet[0]==80){xQueueSend(rx.free_slot,&packet,0);continue;}
        if(n==1 && packet[0]==0){viewer.reason="VNC authentication failed";turbo_rejected=true;return;}
        if(packet[0]!=70)return;
        if(f.internal)internal++;
        records+=f.records;
        // One authenticated successor can be in flight while the display is busy.
        uint8_t ack=65;
        int64_t sending=now();
        if(!f.seq && !secure_write(&ack,1))return;
        int64_t begin=now();
        // Keep main at priority 7 for direct JPEG + receipt/slot handoff so RX
        // (prio 6) cannot starve frame presentation, but drop back for lossless CPU work.
        bool single=panel_jpeg && n>=15 && packet[1]==1 && packet[2]==1 &&
                    be16(packet+7)==HEIGHT && be16(packet+9)==WIDTH;
        if(keep_high && !single)vTaskPrioritySet(NULL,normal);
        bool drawn=turbo_frame(n,initial);
        if(keep_high && !single)vTaskPrioritySet(NULL,7);
        if(!drawn){viewer.reason="Turbo decode failed";return;}
        if(single && panel_jpeg){direct_us+=now()-begin;singles++;}
        xQueueSend(rx.free_slot,&packet,0);
        if(initial){sound_start();LOG("Turbo " PANEL_NAME " first frame %d bytes in %lld ms",n,(begin-start)/1000);initial=false;}
        int64_t done=now();
        frames++;render+=done-begin;
        // RX overlaps the previous draw. Header includes idle desktop time.
        int64_t gap=previous?done-previous:0;
        previous=done;
        if(gap>max_gap)max_gap=gap;
        if(gap>=80000 && ++gaps<=4){
            LOG("Turbo gap=%lld us header=%lld body=%lld crypto=%lld queue=%lld ack=%lld draw=%lld bytes=%d",
                gap,f.header-f.started,f.finished-f.header,f.crypto,sending-f.finished,begin-sending,done-begin,n);
        }
        first_input=0;
        double sec=(now()-start)/1e6;
        if(sec>=2){
            LOG("Turbo %.1f updates/s, %.2f Mbps, %.2f ms render, JPEG=%d lossless=%d copy=%d, wait=%.2f ms crypto=%.2f ms direct=%d internal=%d records=%d tiles=%d tile_ms=%.2f max_gap_us=%lld gaps80=%d udp=%d drops=%d fixed=%d full=%d full_ms=%.2f",
                frames/sec,bytes*8e-6/sec,render/1000./frames,jpeg_count,z_count,copy_count,idle/1000./frames,crypto/1000./frames,direct_count,internal,records,tile_count,tile_us/1000./frames,max_gap,gaps,udp,drops,fixed,singles,singles?direct_us/1000./singles:0.);
            direct_us=0;singles=0;
            max_gap=0;gaps=udp=drops=fixed=0;
            direct_count=tile_count=0;tile_us=0;
            idle=crypto=0;internal=records=0;
            start=now();bytes=frames=0;render=0;jpeg_count=z_count=copy_count=0;
        }
    }
}

static void turbo_loop(void){
    const UBaseType_t normal=uxTaskPriorityGet(NULL);
    if(panel_jpeg)save_exit();
    LOG("Turbo video transport=%s",video.standalone?"D2":video.fd>=0?"D1":"TCP");
    LOG("Turbo records: %s",chunked?"32 KiB":"whole frame");
    if(gcm_ready)fast_alloc();
    if(!rx_start()){fast_free();viewer.reason="Turbo RX unavailable";return;}
    turbo_present();
    vTaskPrioritySet(NULL,normal);
    rx_join();
    fast_free();
}
