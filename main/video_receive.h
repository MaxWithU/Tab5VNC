#pragma once
#include "video_fec.h"
// D1 has an ordered TCP descriptor. Both versions authenticate all JPEG records.
// UDP bytes cannot reach the decoder until every reconstructed record verifies.
static int video_open_frame_from(void *ctx,uint8_t *src_wire,RxFrame *f,uint32_t seq,uint32_t size){
    uint8_t iv[12]={0},aad[4];put32(iv+4,seq);put32(aad,size);
    for(unsigned off=0,i=0;off<size;off+=VIDEO_CHUNK,i++){
        unsigned n=MIN(VIDEO_CHUNK,size-off);
        uint8_t *src=src_wire+off+16*i;
        put32(iv+8,i);
        int64_t cost=0;
        if(!gcm_record(ctx,src,f->data+off,n,iv,aad,src+n,NULL,&cost)){
            mbedtls_platform_zeroize(f->data,size);
            return 0;
        }
        f->crypto+=cost;f->records++;
        f->internal &= n<=fast.capacity;
    }
    return size;
}
static int video_open_frame(RxFrame *f,uint32_t seq,uint32_t size){
    return video_open_frame_from(&video.cipher,wire,f,seq,size);
}

static int video_read(RxFrame *f){
    uint32_t seq=read32(f->data+1),size=read32(f->data+5);
    VideoBlocks v;
    if(video.fd<0 || seq!=video.last+1 || !seq || size<15 || size>160000 ||
       !blocks_init(&v,wire,size+16*((size+VIDEO_CHUNK-1)/VIDEO_CHUNK)))return -1;
    f->seq=video.last=seq;
    uint32_t peer=inet_addr(address);
    int64_t deadline=now()+55000;
    uint8_t *d=video.buf;
    while(v.missing && now()<deadline && !rx_stopping()){
        if(!video.saved){
            struct sockaddr_in src;
            socklen_t len=sizeof src;
            int n=recvfrom(video.fd,d,sizeof video.buf,0,(struct sockaddr*)&src,&len);
            if(n!=V_SIZE+6 || src.sin_addr.s_addr!=peer)continue;
        }
        video.saved=false;
        uint32_t id=read32(d);
        if(id==seq+1){video.saved=true;break;}
        if(id==seq)blocks_add(&v,be16(d+4),d+6,&f->fixed);
    }
    if(v.missing)return 0;
    return video_open_frame(f,seq,size);
}
