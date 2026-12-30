#pragma once
static bool chunk_offer,video_offer,standalone_offer;
#if __has_include("pairing.h")
#include "pairing.h"
#include "esp_random.h"
#include "mbedtls/md.h"
#include "mbedtls/constant_time.h"

static uint8_t lease_id[16];
static int64_t renewal;
static bool lease_open,pad_granted;
static bool mac_tag(const uint8_t *p,uint8_t *tag){
    return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                           pair_key,sizeof pair_key,p,33,tag)==0;
}
static int pending_lease=-1;
static int64_t lease_deadline;
static void cancel_renewal(void){
    if(pending_lease>=0)close(pending_lease);
    pending_lease=-1;
}
static bool valid_reply(const uint8_t *response){
    uint8_t tag[32];
    return !memcmp(response+1,lease_id,16) && mac_tag(response,tag) &&
           !mbedtls_ct_memcmp(response+33,tag,32);
}
static bool notify_display(bool active,bool wait_ack){
    int s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(s<0)return false;
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(15905)};
    bool ok=false;
    struct timeval t={.tv_usec=200000};
    if(inet_pton(AF_INET,address,&addr.sin_addr)!=1 ||
       setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t) ||
       connect(s,(struct sockaddr*)&addr,sizeof addr))goto done;
    uint8_t packet[65]={1},response[66];
    memcpy(packet+1,lease_id,16);
    if(active && wait_ack)memcpy(packet+17,"T5D1D2",6);
    for(int phase=0;phase<2;phase++){
        bool defer=active && !wait_ack;
        if(!mac_tag(packet,packet+33) || send(s,packet,65,defer?MSG_DONTWAIT:0)!=65)goto done;
        if(defer){
            pending_lease=s;
            lease_deadline=now()+200000;
            return true;
        }
        if(phase && !wait_ack){ok=true;break;}
        if(phase){
            t.tv_sec=3;t.tv_usec=0;
            if(setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t))goto done;
        }
        if(recv(s,response,sizeof response,0)!=65 || (phase?(response[0]!=5 && response[0]!=7):(response[0]!=2 && response[0]!=6 && response[0]!=8 && response[0]!=9)) ||
           !valid_reply(response))goto done;
        if(phase){ok=!memcmp(packet+17,response+17,16);if(ok && active)pad_granted=response[0]==7;break;}
        if(active && wait_ack){standalone_offer=response[0]==9;video_offer=standalone_offer || response[0]==8;chunk_offer=video_offer || response[0]==6;}
        memcpy(packet+17,response+17,16);
        packet[0]=active?3:4;
    }
done:
    close(s);
    return ok;
}
static void display_begin(void){
    if(TEST_SERVER || port!=5900 || strcmp(address,VNC_IP))return;
    esp_fill_random(lease_id,sizeof lease_id);
    lease_open=true;pad_granted=false;chunk_offer=video_offer=standalone_offer=false;
    bool ack=notify_display(true,true);
    if(!ack)ack=notify_display(true,true);
    if(ack)vTaskDelay(pdMS_TO_TICKS(2600));
    LOG("Display notification: %s",ack?"acknowledged":"no reply");
    renewal=now()+5000000;
}
static void display_poll(void){
    // Never wait for the UDP challenge in the input/render loop.
    if(pending_lease>=0){
        uint8_t reply[66];
        int n=recv(pending_lease,reply,sizeof reply,MSG_DONTWAIT);
        if(n<0 && (errno==EAGAIN || errno==EWOULDBLOCK) && now()<lease_deadline)return;
        if(n==65 && (reply[0]==2 || reply[0]==6) && valid_reply(reply)){
            reply[0]=3;
            if(mac_tag(reply,reply+33))send(pending_lease,reply,65,MSG_DONTWAIT);
        }
        cancel_renewal();
    }
    if(lease_open && now()>=renewal){
        notify_display(true,false);
        renewal=now()+5000000;
    }
}
static void display_end(void){
    cancel_renewal();
    if(lease_open){
        notify_display(false,false);
        lease_open=false;pad_granted=false;
    }
}
#else
static void display_begin(void){}
static void display_poll(void){}
static void display_end(void){}
#endif
