#pragma once
#include "gestures.h"
static int pad_fd=-1;
static QueueHandle_t touches;
#if __has_include("pairing.h")
static uint32_t pad_seq;
static void pad_open(void){
    if(!pad_granted || !lease_open || !gestures_enabled || !touches)return;
    if(turbo_active){pad_fd=fd;pad_seq=0;return;}
    struct sockaddr_in dest={.sin_family=AF_INET,.sin_port=htons(15905)};
    if(inet_pton(AF_INET,address,&dest.sin_addr)!=1)return;
    int s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(s<0)return;
    if(connect(s,(struct sockaddr*)&dest,sizeof dest)){close(s);return;}
    pad_seq=0;
    pad_fd=s;
}
static void pad_poll(void){
    Contacts c;
    while(pad_fd>=0 && xQueueReceive(touches,&c,0)){
        int n=c.n>4?4:c.n;
        uint8_t b[65]={10+n};
        memcpy(b+1,lease_id,16);
        for(int i=0;i<n;i++){
            int j=21+3*i,x=c.p[i].x,y=c.p[i].y;
            b[j]=x>>4;b[j+1]=((x&15)<<4)|(y>>8);b[j+2]=y;
        }
        // Repeat lift with a fresh sequence number in case a datagram is lost.
        for(int k=0;k<(n || turbo_active?1:2);k++){
            uint32_t seq=htonl(++pad_seq);
            memcpy(b+17,&seq,4);
            if(turbo_active){if(!secure_write(b,33))shutdown(fd,SHUT_RDWR);}
            else if(mac_tag(b,b+33))send(pad_fd,b,sizeof b,MSG_DONTWAIT);
        }
    }
}
#else
static void pad_open(void){}
static void pad_poll(void){}
#endif
