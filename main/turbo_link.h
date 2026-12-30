#pragma once
#include "mbedtls/gcm.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/platform_util.h"

#define TURBO_MAX (1024u*1024u)
static bool turbo_rejected,chunked;
static mbedtls_gcm_context up,down;
static uint32_t sent_id,received_id;
static uint8_t *packet,*wire;
static uint32_t read32(const uint8_t *p){return ((uint32_t)be16(p)<<16)|be16(p+2);}
static void put32(uint8_t *p,uint32_t n){p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n;}
#include "turbo_audio.h"
#include "video_port.h"
static bool secure_write(const void *data,size_t n){
    if(!n || n>65 || sent_id==UINT32_MAX)return false;
    uint8_t iv[12]={0},out[85];
    put32(iv+8,sent_id++);put32(out,n);
    if(mbedtls_gcm_crypt_and_tag(&up,MBEDTLS_GCM_ENCRYPT,n,iv,12,out,4,data,out+4,16,out+4+n))return false;
    return raw_write(out,n+20);
}
static bool transmit(const void *data,size_t n){
    return turbo_active?secure_write(data,n):raw_write(data,n);
}
static int secure_read(void){
    uint8_t header[4],iv[12]={0},tag[16];
    if(!receive(header,4) || received_id==UINT32_MAX)return -1;
    uint32_t n=read32(header);
    if(!n || n>TURBO_MAX || !receive(wire,n) || !receive(tag,16))return -1;
    put32(iv+8,received_id++);
    if(mbedtls_gcm_auth_decrypt(&down,n,iv,12,header,4,tag,16,wire,packet))return -1;
    return (int)n;
}
static bool turbo_auth(void){
#if __has_include("pairing.h")
    // Reserve separate aligned plaintext and ciphertext regions in the 18 MB viewer allocation.
    wire=(uint8_t*)viewer.pixels+6*TURBO_MAX;
    packet=wire+TURBO_MAX;
    uint8_t salt[48],key[16],proof[5]={85};
    memcpy(salt,lease_id,16);esp_fill_random(salt+16,16);
    if(!raw_write(salt,32) || !receive(salt+32,16))return false;
    sent_id=received_id=0;
    mbedtls_gcm_init(&up);mbedtls_gcm_init(&down);
    for(int i=0;i<2;i++){
        const char *info=i?"T5-v1-dn":"T5-v1-up";
        int rc=mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),salt,48,pair_key,sizeof pair_key,
                            (const uint8_t*)info,8,key,16);
        if(!rc)rc=mbedtls_gcm_setkey(i?&down:&up,MBEDTLS_CIPHER_ID_AES,key,128);
        mbedtls_platform_zeroize(key,sizeof key);
        if(rc)return false;
    }
    chunked=chunk_offer;
    proof[0]=chunked?86:85;
    uint16_t audio_port=sound_prepare(salt);
    proof[1]=audio_port>>8;proof[2]=audio_port;
    uint16_t vp=video_prepare(salt);
    if(vp){proof[0]=video.standalone?88:87;proof[3]=vp>>8;proof[4]=vp;}
    if(!secure_write(proof,vp?5:(audio_port?3:1)))return false;
    int n=secure_read();
    if(n==1 && packet[0]==2){viewer.reason="Allow Mac screen recording";return false;}
    if(n==1 && packet[0]==3){viewer.reason="Allow Mac device control";return false;}
    if(n!=16 || !authenticate(packet))return false;
    bool ok=secure_write(packet,16);
    mbedtls_platform_zeroize(packet,16);
    return ok;
#else
    return false;
#endif
}
