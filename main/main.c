#include "bsp/m5stack_tab5.h"
#include "esp_hosted.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "driver/jpeg_decode.h"
#include "mbedtls/des.h"
#include "lwip/sockets.h"
#include "rfb.h"
#if __has_include("local.h")
#include "local.h"
#else
#include "local.example.h"
#endif
#define LOG(...) ESP_LOGI("viewer",__VA_ARGS__)
#define now esp_timer_get_time
static lv_obj_t *canvas,*label;
static uint16_t *front;
static Viewer viewer;
#define TAB5_HAS_HMI 1
static void osd_poll(void);
#include "connect_ui.h"
#include "display_lease.h"
static int fd;
static uint8_t buffer[8192];
static int pos,end;
static unsigned bytes,frames;
static EventGroupHandle_t network;

static void status(const char *s){
    LOG("%s",s);
    bsp_display_lock(0);
    lv_obj_set_hidden(label,!s || !*s);
    lv_label_set_text(label,s?s:"");
    lv_obj_center(label);
    bsp_display_unlock();
}
static int ox,oy,scale,vw,vh;
static void viewport(void){
    int w=viewer.rw,h=viewer.rh;
    ox=viewer.rx;oy=viewer.ry;
    scale=1;
    while(w>WIDTH*scale || h>HEIGHT*scale)scale++;
    vw=(w+scale-1)/scale;vh=(h+scale-1)/scale;
    LOG("Desktop %dx%d, viewport %d,%d %dx%d /%d",viewer.w,viewer.h,ox,oy,w,h,scale);
}
static bool turbo_active;
#include "hmi.h"
static void osd_composite(void);
static void osd_poll(void);
#include "direct.h"
#include "turbo_blit.h"
#include "turbo_direct.h"
#include "marks.h"
#include "turbo_cursor.h"
static void dirty(int x,int y,int w,int h){
    int left=x<=ox?0:(x-ox+scale-1)/scale;
    int top=y<=oy?0:(y-oy+scale-1)/scale;
    int right=(x+w-ox+scale-1)/scale;
    int bottom=(y+h-oy+scale-1)/scale;
    if(right>vw)right=vw;
    if(bottom>vh)bottom=vh;
    if(left>=right || top>=bottom)return;
    if(direct_active){
        if(direct_paint(left,top,right,bottom)){repaint_marks(left,top,right,bottom);osd_composite();frames++;return;}
        LOG("PPA failure, reverting to LVGL");
        direct_stop();
        left=top=0;right=WIDTH;bottom=HEIGHT;
    }
    // Narrow full-width updates to changed 32-pixel blocks on native 720p.
    if(scale==1 && !ox && !oy && viewer.w==WIDTH && right-left>=96){
        int l=right,r=left,t=bottom,b=top;
        for(int i=top;i<bottom;i++){
            uint16_t *src=viewer.pixels+i*WIDTH,*dst=front+i*WIDTH;
            int a=left,z=right;
            while(a+32<=right && !memcmp(src+a,dst+a,64))a+=32;
            if(a==right || !memcmp(src+a,dst+a,2*(right-a)))continue;
            while(z-32>=a && !memcmp(src+z-32,dst+z-32,64))z-=32;
            if(a<l)l=a;
            if(z>r)r=z;
            if(i<t)t=i;
            b=i+1;
        }
        if(l>=r){frames++;return;}
        left=l;right=r;top=t;bottom=b;
    }
    lv_area_t area={left,top,right-1,bottom-1};
    bsp_display_lock(0);
    for(int i=top;i<bottom;i++){
        uint16_t *src=viewer.pixels+(oy+i*scale)*viewer.w+ox;
        uint16_t *dst=front+i*WIDTH;
        if(scale==1)memcpy(dst+left,src+left,2*(right-left));
        else for(int j=left;j<right;j++)dst[j]=src[j*scale];
    }
    lv_obj_invalidate_area(canvas,&area);
    bsp_display_unlock();
    frames++;
}
static jpeg_decode_cfg_t panel_fmt={
    .output_format=PANEL_JPEG,.conv_std=JPEG_YUV_RGB_CONV_STD_BT601,
    .rgb_order=JPEG_DEC_RGB_ELEMENT_ORDER_BGR
};
static bool color_ready;
// Compare tile centers against tests/pattern.swift in the LCD's native layout.
static unsigned color_error(const PanelPixel *img){
    unsigned sum=0,count=0;
    for(int y=12;y<HEIGHT;y+=24)for(int x=12;x<WIDTH;x+=24){
        Pixel24 px=panel_rgb(img[y*WIDTH+x]);
        int r=px.r,g=px.g,b=px.b;
        sum+=abs(r-x/5)+abs(g-y/3)+abs(b-(64+128*((x/24+y/24)%2)));
        count+=3;
    }
    return sum/count;
}
static bool panel_test(jpeg_decoder_handle_t engine,const uint8_t *src,size_t size,uint8_t *ref){
    const size_t total=WIDTH*HEIGHT*PANEL_BYTES;
    uint32_t len=0;
    if(jpeg_decoder_process(engine,&panel_fmt,src,size,ref,total,&len)!=ESP_OK || len!=total)return false;
    save_exit();
    int64_t start_time=now();
    for(int i=0;i<10;i++){
        if(jpeg_decoder_process(engine,&panel_fmt,src,size,(uint8_t*)scanout,total,&len)!=ESP_OK ||
           len!=total || !panel_written(0,WIDTH))return false;
    }
    LOG("720p direct JPEG + Exit %.2f ms/frame",(now()-start_time)/10000.);
    for(int j=1194;j<WIDTH;j++)
        if(memcmp(scanout+j*HEIGHT,exit_patch()+(j-1194)*52,52*PANEL_BYTES))return false;
    turbo_active=true;
    arrow_visible=true;arrow=(Contact){600,360};
    // Compare the optimized redraw with the generic overlay on the panel.
    PanelPixel *check=turbo_pixels()+WIDTH*HEIGHT;
    mark_box(arrow,true);
    for(int i=576;i<=624;i++)
        memcpy(check+(i-576)*49,scanout+(WIDTH-1-i)*HEIGHT+336,49*sizeof(PanelPixel));
    arrow_visible=false;mark_box(arrow,false);arrow_visible=true;
    redraw_arrow();
    bool equal=true;
    for(int i=576;i<=624;i++)
        if(memcmp(check+(i-576)*49,scanout+(WIDTH-1-i)*HEIGHT+336,49*sizeof(PanelPixel)))equal=false;
    LOG("Stationary arrow matches generic overlay: %s",equal?"passed":"failed");
    if(!equal){arrow_visible=turbo_active=false;return false;}
    visible=(Contacts){.n=2,.p={{600,360},{1250,65}}};
    repaint_marks(0,0,WIDTH,HEIGHT);
    clean_tiles(0,0,HEIGHT,WIDTH);
    visible=(Contacts){0};arrow_visible=false;
    mark_box(arrow,false);mark_box((Contact){1250,65},false);
    turbo_active=false;
    if(memcmp(ref,turbo_pixels(),total))return false;
    for(int j=0;j<WIDTH;j++){
        int off=j*HEIGHT+(j>=1194?52:0);
        if(memcmp(scanout+off,ref+off*PANEL_BYTES,((j+1)*HEIGHT-off)*PANEL_BYTES))return false;
    }
    return true;
}
static void benchmark(void){
    extern const uint8_t start[] asm("_binary_pattern_jpg_start");
    extern const uint8_t stop[] asm("_binary_pattern_jpg_end");
    size_t size=stop-start,cap=0;
    jpeg_decoder_handle_t engine;
    jpeg_decode_engine_cfg_t cfg={.timeout_ms=500};

    jpeg_decode_memory_alloc_cfg_t mem={.buffer_direction=JPEG_DEC_ALLOC_OUTPUT_BUFFER};
    uint8_t *out=jpeg_alloc_decoder_mem(WIDTH*HEIGHT*PANEL_BYTES,&mem,&cap);
    if(!out || jpeg_new_decoder_engine(&cfg,&engine)!=ESP_OK){free(out);return;}
    uint32_t len=0;
    unsigned best=UINT_MAX;
    for(int i=0;i<2;i++){
        jpeg_decode_cfg_t candidate=panel_fmt;
        candidate.rgb_order=i?JPEG_DEC_RGB_ELEMENT_ORDER_BGR:JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
        if(jpeg_decoder_process(engine,&candidate,start,size,out,cap,&len)!=ESP_OK || len!=WIDTH*HEIGHT*PANEL_BYTES)continue;
        unsigned error=color_error((const PanelPixel*)out);
        LOG("JPEG order %s mean channel error %u/255",i?"BGR":"RGB",error);
        if(error<best){best=error;panel_fmt=candidate;}
    }
    color_ready=best<=10;
    LOG("" PANEL_NAME " calibration %s",color_ready?"passed":"failed");
    int64_t begin=now();
    for(int i=0;i<30;i++){
        if(jpeg_decoder_process(engine,&panel_fmt,start,size,out,cap,&len)!=ESP_OK ||
           len!=WIDTH*HEIGHT*PANEL_BYTES)goto done;
    }
    LOG("720p JPEG %.2f ms/frame",(now()-begin)/30000.);
#if TAB5_PANEL_BITS == 24
    // The compatibility canvas always consumes RGB565.
    for(int i=0;i<WIDTH*HEIGHT;i++)((uint16_t*)out)[i]=quantize565(((Pixel24*)out)[i]);
#endif
    bsp_display_lock(0);
    begin=now();
    for(int i=0;i<10;i++){
        memcpy(front,out,WIDTH*HEIGHT*2);
        front[0]=i;
        lv_obj_invalidate(canvas);
        lv_refr_now(NULL);
    }
    LOG("720p copy + LVGL refresh %.2f ms/frame",(now()-begin)/10000.);
    direct_ready=direct_test();
    if(direct_ready){
        blit_test(out);
        LOG("DMA2D " PANEL_NAME " self-test %s",blit_ready?"passed":"failed, using CPU");
        bool ok=verify_marks();
        LOG("Cursor and touch ring draw and restore %s",ok?"passed":"failed");
        if(!ok || !verify_truecolor())direct_ready=false;
        if(direct_ready)panel_jpeg=panel_test(engine,start,size,out);
        memset(missing,0,sizeof missing);
        LOG("Direct JPEG pixels, Exit, CopyRect source and overlays %s",panel_jpeg?"passed":"failed, using staged JPEG");
    }
    LOG("Direct scanout test %s",direct_ready?"passed":"failed, using LVGL");
    lv_obj_invalidate(lv_screen_active());
    bsp_display_unlock();
done:
    jpeg_del_decoder_engine(engine);
    free(out);
}
static bool dial(int port);
#include "ax_join.h"
static void wifi_event(void *arg,esp_event_base_t base,int32_t id,void *data){
    if(base==IP_EVENT)xEventGroupSetBits(network,1);
    else {
        xEventGroupClearBits(network,1);
        esp_wifi_connect();
    }
}
static bool wifi_start(void){
    struct {char ssid[33],pass[65];uint8_t auth;} saved={WIFI_NAME,WIFI_PASS,0};
    if(nvs_flash_init()!=ESP_OK)return false;
    if(!saved.ssid[0]){
        nvs_handle_t handle;
        size_t n=sizeof saved;
        if(nvs_open("tab5_wifi",NVS_READONLY,&handle)!=ESP_OK)return false;
        esp_err_t rc=nvs_get_blob(handle,"network",&saved,&n);
        nvs_close(handle);
        if(rc!=ESP_OK || n!=sizeof saved || !saved.ssid[0])return false;
    }
    network=xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    status("AX900  /  Looking for 5 GHz");
    ax_online=ax_try_join(saved.pass);
    if(ax_online){
        mbedtls_platform_zeroize(&saved,sizeof saved);
        return true;
    }
    LOG("AX5 fallback to built-in C6");
    if(ax900_get_lifecycle()==AX900_RUNNING){
        ax900_stop();
        for(int i=0;i<60 && ax900_get_lifecycle()!=AX900_STOPPED;i++)vTaskDelay(pdMS_TO_TICKS(100));
    }
    bsp_feature_enable(BSP_FEATURE_USB,false);
    status("Internal Wi-Fi  /  Connecting");
    ESP_ERROR_CHECK(bsp_feature_enable(BSP_FEATURE_WIFI,false));
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_ERROR_CHECK(bsp_feature_enable(BSP_FEATURE_WIFI,true));
    vTaskDelay(pdMS_TO_TICKS(2500));
    if(esp_hosted_init() || esp_hosted_connect_to_slave())return false;
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,wifi_event,NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,wifi_event,NULL));
    wifi_config_t sta={0};
    memcpy(sta.sta.ssid,saved.ssid,32);
    memcpy(sta.sta.password,saved.pass,64);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA,&sta));
    mbedtls_platform_zeroize(&sta,sizeof sta);
    mbedtls_platform_zeroize(&saved,sizeof saved);
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);
    return esp_wifi_connect()==ESP_OK;
}
static bool streaming;
static int64_t first_input;
static bool exit_requested;
static void exit_viewer(lv_event_t *e){
    __atomic_store_n(&exit_requested,true,__ATOMIC_RELEASE);
}
static lv_obj_t *exit_button;
static bool pump_inputs(void);
static bool receive(void *data,size_t n){
    uint8_t *p=data;
    while(n){
        if(pos==end){
            if(streaming && !pump_inputs())return false;
            pos=0;
            if(!streaming)end=recv(fd,buffer,sizeof buffer,0);
            else {
                // Service touch and keyboard even when the server pauses mid-rectangle.
                int64_t deadline=0;
                for(;;){
                    end=recv(fd,buffer,sizeof buffer,MSG_DONTWAIT);
                    if(end>=0 || (errno!=EAGAIN && errno!=EWOULDBLOCK))break;
                    if(!deadline)deadline=now()+8000000;
                    if(now()>=deadline)return false;
                    fd_set rd;FD_ZERO(&rd);FD_SET(fd,&rd);
                    struct timeval timeout={.tv_usec=6000};
                    int rc=select(fd+1,&rd,NULL,NULL,&timeout);
                    if(rc<0 || !pump_inputs())return false;
                }
            }
            if(end<=0)return false;
            bytes+=end;
        }
        size_t k=end-pos;
        if(k>n)k=n;
        memcpy(p,buffer+pos,k);
        p+=k;pos+=k;n-=k;
    }
    return true;
}
static bool raw_write(const void *data,size_t n){
    const uint8_t *p=data;
    while(n){
        int k=send(fd,p,n,0);
        if(k<=0)return false;
        n-=k;p+=k;
    }
    return true;
}
static bool authenticate(uint8_t *challenge){
    uint8_t key[8]={0};
    const char *pass=password;
    for(int i=0;i<8 && pass[i];i++)
        for(int j=0;j<8;j++)key[i]|=((pass[i]>>j)&1)<<(7-j);
    mbedtls_des_context des;
    mbedtls_des_init(&des);
    int rc=mbedtls_des_setkey_enc(&des,key);
    for(int i=0;i<16 && !rc;i+=8)
        rc=mbedtls_des_crypt_ecb(&des,challenge+i,challenge+i);
    mbedtls_des_free(&des);
    return rc==0;
}
#include "turbo_link.h"
#include "osd_menu.h"
#include "input.h"
static QueueHandle_t events;
typedef struct {uint8_t data[6];} Pointer;
#include "trackpad.h"
#include "contact_input.h"
static bool dial(int port){
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(port)};
    if(inet_pton(AF_INET,address,&addr.sin_addr)!=1)return false;
    fd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(fd<0)return false;
    struct timeval timeout={.tv_sec=8};
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout);
    int on=1;
    setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&on,sizeof on);
    pos=end=0;
    if(connect(fd,(struct sockaddr*)&addr,sizeof addr)==0)return true;
    close(fd);
    return false;
}
static uint8_t mods;
static uint16_t held;
static bool pump_inputs(void){
        pad_poll();
        display_poll();
        poll_marks();
        osd_poll();
        if(__atomic_load_n(&exit_requested,__ATOMIC_ACQUIRE)){
            viewer.reason="Disconnected";
            return false;
        }
        if(!first_input && (uxQueueMessagesWaiting(reports) || uxQueueMessagesWaiting(events)))first_input=now();
        Report r;
        while(xQueueReceive(reports,&r,0))if(!send_report(r,&mods,&held))return false;
        Pointer p;
        while(xQueueReceive(events,&p,0)){
            if(!p.data[0]){
                uint16_t key=be16(p.data+1);
                bool control=mods&0x11;
                if(!control && !key_event(0xffe3,true))return false;
                // Separate Control, arrow down and release into distinct input ticks.
                if(!control)vTaskDelay(pdMS_TO_TICKS(18));
                bool ok=key_event(key,true);
                vTaskDelay(pdMS_TO_TICKS(32));
                if(!key_event(key,false))ok=false;
                if(!control)vTaskDelay(pdMS_TO_TICKS(16));
                if(!control && !key_event(0xffe3,false))return false;
                if(!ok)return false;
                LOG("Three-finger shortcut %x",key);
                continue;
            }
            int x=be16(p.data+2),y=be16(p.data+4);
            if(x>=vw)x=vw-1;
            if(y>=vh)y=vh-1;
            if(gestures_enabled)move_arrow(x,y);
            x=ox+x*scale;y=oy+y*scale;
            p.data[2]=x>>8;p.data[3]=x;p.data[4]=y>>8;p.data[5]=y;
            if(!transmit(p.data,6))return false;
        }
    return true;
}

#include "compressed.h"
#include "turbo_frame.h"
static void session(bool test){
    viewer.pipeline=false;
    unsigned changed=0;
    reset_inflate();
    viewer.zlib_rect=(!test && compression_enabled)?compressed_rect:NULL;
    if(turbo_active){
        viewer.zlib_rect=NULL;
        viewer.w=viewer.rw=WIDTH;viewer.h=viewer.rh=HEIGHT;
        viewer.rx=viewer.ry=0;
    }else if(!handshake(&viewer)){status("RFB handshake failed");return;}
    viewport();
    status("Receiving desktop...");
    LOG("Requested compression: %s",turbo_active?"Turbo " PANEL_NAME " AES-GCM":viewer.zlib_rect?"Zlib":"off");
    memset(viewer.pixels,0,viewer.w*viewer.h*(turbo_active?PANEL_BYTES:2));
    bsp_display_lock(0);
    memset(front,0,WIDTH*HEIGHT*2);
    lv_obj_invalidate(canvas);
    bsp_display_unlock();
    if(touches)xQueueReset(touches);
    if(!test)pad_open();
    LOG("Pointer mode: %s",pad_fd>=0?"RFB cursor + Mac two-finger":gestures_enabled?"RFB relative":"direct");
    xQueueReset(events);
    xQueueReset(reports);
    mods=held=0;streaming=true;first_input=0;
    __atomic_store_n(&exit_requested,false,__ATOMIC_RELEASE);
    bsp_display_lock(0);
    pad_state=(PadState){0};
    arrow_visible=false;
    cursor=(Contact){640,360};
    if(!test && gestures_enabled)pointer_send(0,cursor);
    gesture=(Gesture){.block=true};
    visible=(Contacts){0};mark_until=0;
    xQueueReset(mark_queue);
    remote_input=!test;
    osd_session_reset();
    lv_obj_set_hidden(exit_button,hmi_hide_corner_exit());
    if(direct_ready && viewer.w==WIDTH && viewer.h==HEIGHT && !test){
        lv_obj_set_hidden(label,true);
        lv_refr_now(NULL);
        lv_display_enable_invalidation(lv_display_get_default(),false);
        direct_active=true;
        paint_us=paint_calls=0;
        LOG("Direct PPA enabled");
    }
    bsp_display_unlock();
    if(turbo_active){turbo_loop();return;}
    if(test){
        // Synthetic server echoes a motion event as a 16x16 pixel update.
        for(int i=0;i<15;i++){
            uint8_t move[]={5,0,0,i,0,i};
            int64_t sent=now();
            if(!transmit(move,6) || !update(&viewer))return;
            bsp_display_lock(0);
            lv_refr_now(NULL);
            bsp_display_unlock();
            LOG("Pointer echo %.2f ms",(now()-sent)/1000.);
        }
    }
    int64_t begin=now();
    unsigned updates=0;
    bool presented=false;
    int64_t last_frame=now(),forced=0;
    frames=bytes=0;
    while(xEventGroupGetBits(network)&1){
        if(!pump_inputs())return;
        if(pos==end){
            fd_set fds;
            FD_ZERO(&fds);FD_SET(fd,&fds);
            struct timeval t={.tv_usec=10000};
            int rc=select(fd+1,&fds,NULL,NULL,&t);
            if(rc<0)return;
            if(!rc){
                int64_t t=now();
                if(forced && t-forced>8000000){
                    viewer.reason="Screen update timed out - reconnect";
                    return;
                }
                if(!test && !forced && (t-last_frame>30000000 ||
                   (first_input && t-first_input>4000000) || (!presented && t-last_frame>6000000))){
                    viewer.reason="Refresh request failed";
                    if(!request(&viewer,false))return;
                    forced=t;
                    LOG("Requested fresh framebuffer");
                }
                continue;
            }
        }
        unsigned before=frames;
        if(!update(&viewer)){LOG("RFB stopped: %s, bytes=%u",viewer.reason,bytes);return;}
        if(frames!=before){
            changed++;viewer.pipeline=viewer.zlib_rect!=NULL;
            last_frame=now();first_input=0;forced=0;
        }
        if(frames && !presented){presented=true;status("");LOG("First update encoding=%d bands=%u",viewer.encoding,frames);}
        updates++;
        double sec=(now()-begin)/1e6;
        if(sec>=2){
            LOG("%.1f updates/s, %.1f messages/s, %.1f bands/s, %.2f Mbps, encoding=%d",changed/sec,updates/sec,frames/sec,bytes*8e-6/sec,viewer.encoding);
            if(direct_active && paint_calls){
                LOG("LCD %.2f ms/band, %.1f%% of interval",paint_us/1000./paint_calls,paint_us/10000./sec);
                paint_us=paint_calls=0;
            }
            begin=now();changed=frames=updates=bytes=0;
        }
    }
}
#ifdef TAB5_UDP_PROBE
#include "../tests/udp_probe.h"
#ifndef TAB5_SCHED_TEST
static void udp_probe_worker(void *arg){
    udp_probe();
    xSemaphoreGive((SemaphoreHandle_t)arg);
    vTaskDelete(NULL);
}
#endif
static void run_udp_probe(void){
    status("AX900 UDP test");
#ifdef TAB5_SCHED_TEST
    // Keep the original app_main baseline for the paired scheduler experiment.
    udp_probe();
#else
    // A low priority CPU0 reader starves when the USB worker is busy.
    // Match Turbo RX, including its ability to migrate between cores.
    SemaphoreHandle_t done=xSemaphoreCreateBinary();
    if(done && xTaskCreate(udp_probe_worker,"probe_rx",6144,done,5,NULL)==pdPASS){
        LOG("UDP probe reader auto5");
        xSemaphoreTake(done,portMAX_DELAY);
    }else LOG("UDP probe worker unavailable");
    if(done)vSemaphoreDelete(done);
#endif
}
#endif
#ifdef TAB5_DARK_RENDER_CHECK
#include "driver/ledc.h"
#include "hal/usb_serial_jtag_ll.h"
static bool dark_render_request(void){
    const char cmd[]="CHECK-565\n";
    int64_t until=now()+30000000;
    LOG("DARK_RENDER ready");
    for(unsigned i=0;i<sizeof cmd-1;i++){
        uint8_t c;
        while(!usb_serial_jtag_ll_read_rxfifo(&c,1)){
            if(now()>=until)return false;
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if(c!=cmd[i])return false;
    }
    return true;
}
#endif
void app_main(void){
#ifdef TAB5_DARK_RENDER_CHECK
    if(gpio_set_level(BSP_LCD_BACKLIGHT,0)!=ESP_OK ||
       gpio_set_direction(BSP_LCD_BACKLIGHT,GPIO_MODE_OUTPUT)!=ESP_OK || !dark_render_request())return;
#endif
    ESP_ERROR_CHECK(bsp_i2c_init());
    /* USB UART resets can leave a peripheral transaction interrupted. Restore
     * the master FSM before the BSP's checked expander reset transaction. */
    ESP_ERROR_CHECK(i2c_master_bus_reset(bsp_i2c_get_handle()));
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_io_expander_handle_t e1 = bsp_io_expander_init();
    if (e1) {
        const uint32_t P = IO_EXPANDER_PIN_NUM_0 | IO_EXPANDER_PIN_NUM_1 |
                           IO_EXPANDER_PIN_NUM_2 | IO_EXPANDER_PIN_NUM_3 |
                           IO_EXPANDER_PIN_NUM_4 | IO_EXPANDER_PIN_NUM_5 |
                           IO_EXPANDER_PIN_NUM_6;
        esp_io_expander_set_pullupdown(e1, P, IO_EXPANDER_PULL_UP);
        esp_io_expander_set_dir(e1, P, IO_EXPANDER_OUTPUT);
        esp_io_expander_set_output_mode(e1, P, IO_EXPANDER_OUTPUT_MODE_PUSH_PULL);
        esp_io_expander_set_level(e1, IO_EXPANDER_PIN_NUM_4, 0);   /* LCD_RST 复位 */
        esp_io_expander_set_level(e1, IO_EXPANDER_PIN_NUM_5, 1);   /* TP_RST */
        esp_io_expander_set_level(e1, IO_EXPANDER_PIN_NUM_6, 1);   /* CAM_RST */
        esp_io_expander_set_level(e1, IO_EXPANDER_PIN_NUM_2, 1);   /* EXT5V_EN */
        vTaskDelay(pdMS_TO_TICKS(20));
        esp_io_expander_set_dir(e1, IO_EXPANDER_PIN_NUM_4, IO_EXPANDER_INPUT);
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    bsp_display_cfg_t cfg={
        .lvgl_port_cfg=ESP_LVGL_PORT_INIT_CONFIG(),
        .buffer_size=BSP_LCD_H_RES*20,.double_buffer=true,
        .flags={.buff_dma=true,.sw_rotate=true}
    };
    lv_display_t *d=bsp_display_start_with_config(&cfg);
    if(!d){LOG("Display failed");return;}
    bsp_display_rotate(d,LV_DISPLAY_ROTATION_90);
    bsp_display_backlight_off();
    events=xQueueCreate(64,sizeof(Pointer));
    front=heap_caps_aligned_calloc(64,WIDTH*HEIGHT,2,MALLOC_CAP_SPIRAM);
    viewer=(Viewer){.capacity=9000000,.pixels=heap_caps_aligned_alloc(64,18000000,MALLOC_CAP_SPIRAM),
        .read=receive,.write=transmit,.dirty=dirty,.auth=VNC_PASS[0]?authenticate:NULL};
    assert(front && viewer.pixels && events);
    bsp_display_lock(0);
    lv_indev_t *dev=bsp_display_get_input_dev();
    read_panel=lv_indev_get_read_cb(dev);
    lv_indev_set_read_cb(dev,sample_panel);
    lv_indev_set_mode(dev,LV_INDEV_MODE_TIMER);
    lv_timer_set_period(lv_indev_get_read_timer(dev),15);
    lv_timer_resume(lv_indev_get_read_timer(dev));
    canvas=lv_canvas_create(lv_screen_active());
    lv_canvas_set_buffer(canvas,front,WIDTH,HEIGHT,LV_COLOR_FORMAT_RGB565);
    lv_obj_set_clickable(canvas,true);
    touches=xQueueCreate(32,sizeof(Contacts));
    init_marks();
    build_arrow_mask();
    exit_button=ui_exit(lv_screen_active());
    lv_obj_add_event_cb(exit_button,exit_viewer,LV_EVENT_CLICKED,NULL);
    lv_obj_set_hidden(exit_button,true);
    label=lv_label_create(lv_screen_active());
    ui_style_status(label);
    bsp_display_unlock();
    status("Tab5  /  JPEG + LCD test");
    benchmark();
#ifdef TAB5_DARK_RENDER_CHECK
    bool zlib_ok=inflate_selftest();
    bool tiles_ok=zlib_ok && tile_inflate_test();
    unsigned duty=ledc_get_duty(LEDC_LOW_SPEED_MODE,CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH);
    bsp_display_lock(0);
    lv_display_enable_invalidation(d,false);
    lv_indev_enable(dev,false);
    esp_err_t dark=bsp_display_backlight_off();
    // ST712x touch has no sleep callback. Check the LCD command directly.
    esp_err_t panel_off=diagnostic_panel?esp_lcd_panel_disp_on_off(diagnostic_panel,false):ESP_ERR_INVALID_STATE;
    bsp_display_unlock();
    LOG("DARK_RENDER color=%d direct=%d jpeg=%d blit=%d inflate=%d tiles=%d duty=%u backlight_off=%s display_off=%s",
        color_ready,direct_ready,panel_jpeg,blit_ready,zlib_ok,tiles_ok,duty,esp_err_to_name(dark),esp_err_to_name(panel_off));
    return;
#endif
    // Do not expose the rapidly changing startup test patterns.
    status("Starting network");
    bsp_display_lock(0);
    memset(front,0,WIDTH*HEIGHT*2);
    lv_obj_invalidate(canvas);
    lv_refr_now(NULL);
    bsp_display_unlock();
    hmi_start();
    osd_init();
    bsp_display_brightness_set(hmi_get_brightness());

    reports=xQueueCreate(128,sizeof(Report));
    assert(reports);
    BaseType_t started=xTaskCreate(keyboard_worker,"keyboard",6144,NULL,4,NULL);
    assert(started==pdPASS);
    status("Connecting Wi-Fi");
    if(!wifi_start()){status("Check Wi-Fi configuration or C6");return;}
    fast_alloc();
    gcm_ready=gcm_check();
    fast_free();
    LOG("Turbo GCM self-test %s",gcm_ready?"passed":"failed, using whole records");
    compression_available=inflate_selftest();
    compression_enabled=compression_available;
    LOG("720p Zlib self-test %s",compression_available?"passed":"disabled");
    tiles_ready=compression_available && tile_inflate_test();
    LOG("Turbo tile inflate %s",tiles_ready?"passed":"failed, using staged writes");
#ifdef TAB5_UDP_PROBE
    if(ax_online)run_udp_probe();
#endif
    bool test=TEST_SERVER;
    const char *network_name=ax_online?ax_info:"Internal Wi-Fi  /  C6";
    const char *message=network_name;
    wifi_manager_available=ax_online;
    wifi_live_cb=ax_online?ax_refresh_connect_ui:NULL;
    if(!test && ax_online){
        ax_update_label();
        if(!wifi_link_ready)wifi_manager_run(true);
    }
    for(;;){
        if(!ax_online)xEventGroupWaitBits(network,1,pdFALSE,pdTRUE,portMAX_DELAY);
        if(!test && ax_online){
            for(;;){
                ax_update_label();
                connection_form(message,network_name);
                if(wifi_requested){
                    wifi_manager_run(false);
                    message=network_name;
                    continue;
                }
                break;
            }
        }else if(!test)connection_form(message,network_name);
        if(test && dial(port+1)){
            int64_t start_time=now();
            bytes=0;
            int n;
            while((n=recv(fd,buffer,sizeof buffer,0))>0)bytes+=n;
            LOG("TCP RX %u bytes %.2f Mbps",bytes,bytes*8./(now()-start_time+1));
            close(fd);
        }
        status("Connecting");
        viewer.auth=password[0]?authenticate:NULL;
        if(password[0])display_begin();
        __atomic_store_n(&exit_requested,false,__ATOMIC_RELEASE);
        turbo_rejected=false;
        bool try_turbo=false;
#if __has_include("pairing.h")
        try_turbo=!test && transport_mode!=1 && lease_open && direct_ready && color_ready && compression_available;
#endif
        if(!test && transport_mode==2 && !try_turbo)message="Turbo requires paired 720p Mac";
        else for(;;){
            bool connected=dial(try_turbo?15906:port);
            viewer.reason="Turbo unavailable";
            if(connected && try_turbo){
                turbo_active=turbo_open() && turbo_auth();
                if(turbo_active)LOG("Turbo authenticated channel");
            }
            if(connected && (!try_turbo || turbo_active))session(test);
            streaming=false;
            osd_session_reset();
            direct_stop();
            bsp_display_lock(0);
            remote_input=false;
            arrow_visible=false;
            lv_obj_set_hidden(fallback_arrow,true);
            if(pad_fd>=0){if(pad_fd!=fd)close(pad_fd);pad_fd=-1;}
            for(int i=0;i<5;i++)lv_obj_set_hidden(dots[i],true);
            lv_obj_set_hidden(exit_button,true);
            bsp_display_unlock();
            if(connected)close(fd);
            if(try_turbo){
                turbo_close();
                if(transport_mode==0 && !turbo_rejected && !__atomic_load_n(&exit_requested,__ATOMIC_ACQUIRE)){
                    LOG("Auto fallback to VNC: %s",viewer.reason);
                    status("Auto: switching to unencrypted VNC");
                    try_turbo=false;continue;
                }
            }
            message=test?"Benchmark finished":connected?viewer.reason:"Connection failed";
            if(viewer.zlib_rect && viewer.reason &&
               (!strcmp(viewer.reason,"Frame decode failed") ||
                !strcmp(viewer.reason,"Screen update timed out - reconnect"))){
                compression_enabled=false;
                message="Retry with Zlib off";
            }
            break;
        }
        display_end();
        if(test)port=5900;
        test=false;
        memset(password,0,sizeof password);
        status(message);
    }
}
