#pragma once
#include <sys/param.h>
#include "turbo_gcm.h"
static bool gcm_ready;
// Socket RX, the downlink cipher and the residual handshake bytes have a single
// owner until join. Only the main task sends ACKs, polls inputs or paints.
typedef struct {uint8_t *data;int length;int64_t crypto,started,header,finished;unsigned records,seq,fixed,skipped;bool internal;} RxFrame;
typedef struct {RxFrame f;uint8_t *src_wire;uint32_t size;bool decrypt;} RxDecJob;
static struct {
    QueueHandle_t free_slot,ready,dec_q;
    SemaphoreHandle_t done,dec_done;
    int dec_inflight;
    bool stop,dec_active;
} rx;
static bool rx_stopping(void){return __atomic_load_n(&rx.stop,__ATOMIC_ACQUIRE);}
static bool rx_exact(uint8_t *dst,size_t remaining){
    int64_t deadline=now()+8000000;
    while(remaining && !rx_stopping()){
        if(pos<end){
            size_t k=MIN(remaining,(size_t)(end-pos));
            memcpy(dst,buffer+pos,k);pos+=k;dst+=k;remaining-=k;
            continue;
        }
        int k=recv(fd,dst,remaining,MSG_DONTWAIT);
        if(k>0){dst+=k;remaining-=k;deadline=now()+8000000;continue;}
        if(!k || (errno!=EAGAIN && errno!=EWOULDBLOCK) || now()>=deadline)return false;
        fd_set rd;FD_ZERO(&rd);FD_SET(fd,&rd);
        struct timeval timeout={.tv_usec=40000};
        if(select(fd+1,&rd,NULL,NULL,&timeout)<0)return false;
    }
    return !remaining;
}
#define VIDEO_CHUNK (32u*1024u)
#include "video_receive.h"
static int rx_read(RxFrame *frame){
    size_t offset=0;
    frame->internal=true;
    for(;;){
        uint8_t header[4],iv[12]={0},tag[16];
        if(!rx_exact(header,4) || received_id==UINT32_MAX)goto fail;
        if(!offset)frame->header=now();
        uint32_t field=read32(header),n=field&0x7fffffffU;
        bool more=(field>>31)!=0;
        if(!n || n>TURBO_MAX-offset || (!chunked && more) ||
           (chunked && n>VIDEO_CHUNK) ||
           (more && (n!=VIDEO_CHUNK || n==TURBO_MAX-offset)))goto fail;
        put32(iv+8,received_id++);
        uint8_t *dst=frame->data+offset;
        int64_t cost=0;
        if(gcm_ready){
            if(!gcm_record(&down,wire,dst,n,iv,header,tag,rx_exact,&cost))goto fail;
        }else{
            if(!rx_exact(wire,n) || !rx_exact(tag,16))goto fail;
            int64_t t=now();
            if(mbedtls_gcm_auth_decrypt(&down,n,iv,12,header,4,tag,16,wire,dst))goto fail;
            cost=now()-t;
        }
        frame->crypto+=cost;
        frame->records++;
        frame->internal &= gcm_ready && n<=fast.capacity;
        offset+=n;
        if(!more)return (int)offset;
        if(frame->data[0]!=70)goto fail;
    }
fail:
    mbedtls_platform_zeroize(frame->data,offset);
    return -1;
}
#include "video_stream.h"
#define RX_SLOTS 3
#define VIDEO_WIRE_STRIDE (256u*1024u)
static void rx_wait_dec_idle(void){
    while(__atomic_load_n(&rx.dec_inflight,__ATOMIC_ACQUIRE)>0)vTaskDelay(1);
}
static void dec_worker(void *arg){
    for(;;){
        RxDecJob job;
        if(!xQueueReceive(rx.dec_q,&job,pdMS_TO_TICKS(40))){
            if(rx_stopping())break;
            continue;
        }
        if(job.f.length==-2)break;
        if(job.decrypt){
            int len=video_open_frame_from(&video.cipher_dec,job.src_wire,&job.f,job.f.seq,job.size);
            // An independent frame must not depend on an older framebuffer.
            static const uint8_t full[]={70,1,1,0,0,0,0,2,208,5,0};
            if(len<15 || memcmp(job.f.data,full,sizeof full) || read32(job.f.data+11)!=job.size-15)len=0;
            job.f.length=len;
            job.f.finished=now();
            __atomic_sub_fetch(&rx.dec_inflight,1,__ATOMIC_RELEASE);
        }
        if(!xQueueSend(rx.ready,&job.f,0) || job.f.length<0)break;
    }
    xSemaphoreGive(rx.dec_done);
    vTaskDelete(NULL);
}
static void rx_worker(void *arg){
    bool sent_err=false;
    while(!rx_stopping()){
        RxFrame f={0};
        if(!xQueueReceive(rx.free_slot,&f.data,pdMS_TO_TICKS(40)))continue;
        f.started=now();
        if(rx.dec_active){
            unsigned idx=(unsigned)((f.data-wire)/TURBO_MAX)-1u;
            uint8_t *slot_wire=wire+idx*VIDEO_WIRE_STRIDE;
            uint32_t raw_size=0;
            int rc=video_next_raw(&f,slot_wire,&raw_size,rx_wait_dec_idle);
            RxDecJob job={.f=f,.src_wire=slot_wire,.size=raw_size,.decrypt=(rc==1 && raw_size>0)};
            if(job.decrypt){
                __atomic_add_fetch(&rx.dec_inflight,1,__ATOMIC_ACQ_REL);
            }else{
                job.f.length=rc;
                job.f.finished=now();
            }
            if(!xQueueSend(rx.dec_q,&job,0)){
                if(job.decrypt)__atomic_sub_fetch(&rx.dec_inflight,1,__ATOMIC_RELEASE);
                break;
            }
            if(!job.decrypt && job.f.length<0){sent_err=true;break;}
        }else{
            f.length=video.standalone?video_next_raw(&f,wire,NULL,NULL):rx_read(&f);
            if(!video.standalone && f.length==9 && f.data[0]==68)f.length=video_read(&f);
            f.finished=now();
            if(!xQueueSend(rx.ready,&f,0) || f.length<0)break;
        }
    }
    if(rx.dec_active && !sent_err){
        RxDecJob sentinel={.f={.length=-2}};
        xQueueSend(rx.dec_q,&sentinel,0);
    }
    xSemaphoreGive(rx.done);
    vTaskDelete(NULL);
}
static bool rx_start(void){
    if(!rx.free_slot)rx.free_slot=xQueueCreate(RX_SLOTS,sizeof(uint8_t*));
    if(!rx.ready)rx.ready=xQueueCreate(RX_SLOTS,sizeof(RxFrame));
    if(!rx.dec_q)rx.dec_q=xQueueCreate(RX_SLOTS+1,sizeof(RxDecJob));
    if(!rx.done)rx.done=xSemaphoreCreateBinary();
    if(!rx.dec_done)rx.dec_done=xSemaphoreCreateBinary();
    if(!rx.free_slot || !rx.ready || !rx.dec_q || !rx.done || !rx.dec_done)return false;
    xQueueReset(rx.free_slot);xQueueReset(rx.ready);xQueueReset(rx.dec_q);
    (void)xSemaphoreTake(rx.done,0);(void)xSemaphoreTake(rx.dec_done,0);
    __atomic_store_n(&rx.dec_inflight,0,__ATOMIC_RELEASE);
    __atomic_store_n(&rx.stop,false,__ATOMIC_RELEASE);
    rx.dec_active=video.standalone;
    for(int i=0;i<RX_SLOTS;i++){
        uint8_t *slot=wire+(i+1)*TURBO_MAX;
        xQueueSend(rx.free_slot,&slot,0);
    }
    if(rx.dec_active){
        if(xTaskCreate(dec_worker,"turbo_dec",4096,NULL,5,NULL)!=pdPASS){
            rx.dec_active=false;
            return false;
        }
    }
    if(xTaskCreate(rx_worker,"turbo_rx",6144,NULL,6,NULL)!=pdPASS){
        if(rx.dec_active){
            __atomic_store_n(&rx.stop,true,__ATOMIC_RELEASE);
            xSemaphoreTake(rx.dec_done,portMAX_DELAY);
            rx.dec_active=false;
        }
        return false;
    }
    return true;
}
static void rx_join(void){
    __atomic_store_n(&rx.stop,true,__ATOMIC_RELEASE);
    xSemaphoreTake(rx.done,portMAX_DELAY);
    if(rx.dec_active){
        xSemaphoreTake(rx.dec_done,portMAX_DELAY);
        rx.dec_active=false;
    }
}
