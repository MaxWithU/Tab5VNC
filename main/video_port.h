#pragma once
static struct {
    int fd;
    uint32_t last;
    mbedtls_gcm_context cipher,cipher_dec;
    uint8_t buf[1307];
    bool saved,standalone;
} video={.fd=-1};
static void video_end(void){
    video.standalone=false;
    if(video.fd>=0){close(video.fd);video.fd=-1;mbedtls_gcm_free(&video.cipher);mbedtls_gcm_free(&video.cipher_dec);}
}
#if __has_include("pairing.h")
static uint16_t video_prepare(const uint8_t salt[48]){
    if(!video_offer)return 0;
    video.fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(video.fd<0)return 0;
    video.last=0;video.saved=false;video.standalone=standalone_offer;
    mbedtls_gcm_init(&video.cipher);
    mbedtls_gcm_init(&video.cipher_dec);
    struct timeval t={.tv_usec=5000};
    struct sockaddr_in addr={.sin_family=AF_INET};
    socklen_t len=sizeof addr;
    if(!setsockopt(video.fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t) &&
       !bind(video.fd,(struct sockaddr*)&addr,len) &&
       !getsockname(video.fd,(struct sockaddr*)&addr,&len)){
        uint8_t key[16];
        int rc=mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),salt,48,pair_key,sizeof pair_key,
            (const uint8_t*)(video.standalone?"T5-vid02":"T5-video"),8,key,16);
        if(!rc)rc=mbedtls_gcm_setkey(&video.cipher,MBEDTLS_CIPHER_ID_AES,key,128);
        if(!rc)rc=mbedtls_gcm_setkey(&video.cipher_dec,MBEDTLS_CIPHER_ID_AES,key,128);
        mbedtls_platform_zeroize(key,sizeof key);
        if(!rc)return ntohs(addr.sin_port);
    }
    video_end();return 0;
}
#endif
