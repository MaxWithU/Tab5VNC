#pragma once
// D2 uses a separate session key. Each datagram repeats the same encrypted
// size and tag. The reserved IV cannot overlap the image's record indices.
#define D2_HEADER 26u
static bool video_descriptor(const uint8_t *d,uint32_t seq,uint32_t *size){
    uint8_t iv[12]={0},plain[4];
    put32(iv+4,seq);put32(iv+8,UINT32_MAX);
    if(mbedtls_gcm_auth_decrypt(&video.cipher,4,iv,sizeof iv,NULL,0,d+10,16,d+6,plain))return false;
    *size=read32(plain);
    return *size>=15 && *size<=160000;
}
// TCP fences retire all earlier UDP IDs before the next reliable framebuffer
// update. A late UDP frame can therefore never overwrite a newer delta.
// In D2 mode, pass slot_wire + out_size to hand decryption off to turbo_dec
// so recvfrom() never pauses during 3-4 ms AES-GCM decryption.
static int video_next_raw(RxFrame *f,uint8_t *slot_wire,uint32_t *out_size,void (*wait_dec_idle)(void)){
    VideoBlocks blocks={0};
    uint32_t seq=0,size=0;
    uint32_t peer=inet_addr(address);
    int64_t idle=now()+8000000,deadline=0;
    uint8_t *d=video.buf;
    if(out_size)*out_size=0;
    while(!rx_stopping() && now()<idle){
        if(seq && now()>=deadline)return 0;
        if(!seq){
            fd_set rd;FD_ZERO(&rd);FD_SET(fd,&rd);FD_SET(video.fd,&rd);
            struct timeval timeout={.tv_usec=40000};
            if(pos>=end){
                int rc=select(MAX(fd,video.fd)+1,&rd,NULL,NULL,&timeout);
                if(rc<0)return -1;
                if(rc==0)continue;
            }
            if(pos<end || FD_ISSET(fd,&rd)){
                if(wait_dec_idle)wait_dec_idle();
                int len=rx_read(f);
                if(len==5 && f->data[0]==69){
                    uint32_t retired=read32(f->data+1);
                    if(retired<video.last || !retired)return -1;
                    f->skipped+=retired-video.last;
                    video.last=retired;
                    // A fence is followed by a TCP update before more UDP.
                    return rx_read(f);
                }
                return len;
            }
        }
        struct sockaddr_in src;
        socklen_t addrlen=sizeof src;
        int n=recvfrom(video.fd,d,sizeof video.buf,0,(struct sockaddr*)&src,&addrlen);
        if(n<0){
            if(errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)continue;
            return -1;
        }
        if(n!=V_SIZE+D2_HEADER || src.sin_addr.s_addr!=peer)continue;
        uint32_t id=read32(d);
        if(!id || id<video.last || (!seq && id==video.last))continue;
        unsigned index=be16(d+4);
        if(id!=seq){
            uint32_t bytes;
            if(!video_descriptor(d,id,&bytes))continue;
            unsigned wire_len=bytes+16*((bytes+VIDEO_CHUNK-1)/VIDEO_CHUNK);
            unsigned count=(wire_len+V_SIZE-1)/V_SIZE;
            if(index>=count+(count+7)/8 || !blocks_init(&blocks,slot_wire,wire_len))continue;
            // Advance only on an authenticated descriptor. An incomplete frame
            // is superseded in place, without allocating or awaiting a retry.
            f->skipped+=id-video.last-1+(seq!=0);
            f->seq=seq=video.last=id;
            f->internal=true;f->header=now();size=bytes;
            deadline=f->header+55000;
        }
        blocks_add(&blocks,index,d+D2_HEADER,&f->fixed);
        if(!blocks.missing){
            if(out_size){*out_size=size;return 1;}
            int len=video_open_frame_from(&video.cipher,slot_wire,f,seq,size);
            // An independent frame must not depend on an older framebuffer.
            static const uint8_t full[]={70,1,1,0,0,0,0,2,208,5,0};
            if(len<15 || memcmp(f->data,full,sizeof full) || read32(f->data+11)!=size-15)return 0;
            return len;
        }
    }
    return -1;
}
static int video_next(RxFrame *f){return video_next_raw(f,wire,NULL,NULL);}
