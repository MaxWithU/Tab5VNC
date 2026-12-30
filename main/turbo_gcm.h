#pragma once
#include "mbedtls/constant_time.h"

// Internal DMA buffers allow the IDF one-shot hardware GCM path. Keep space
// for the USB host, network stack, audio, RX worker and DMA descriptors.
typedef struct { uint8_t *data; size_t capacity; } FastGcm;
static FastGcm fast;
static void fast_free(void){
    if(fast.data)mbedtls_platform_zeroize(fast.data,fast.capacity);
    free(fast.data);fast=(FastGcm){0};
}
static void fast_alloc(void){
    const unsigned caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA|MALLOC_CAP_8BIT;
    size_t free_bytes=heap_caps_get_free_size(caps);
    for(size_t n=chunked?32*1024:128*1024;n>=16*1024;n-=8*1024){
        if(free_bytes<n+88*1024)continue;
        fast.data=heap_caps_aligned_alloc(64,n,caps);
        if(fast.data){fast.capacity=n;break;}
    }
    LOG("Turbo GCM internal=%u in-place, free DMA=%u",(unsigned)fast.capacity,(unsigned)heap_caps_get_free_size(caps));
}

#define RX_CHUNK 8192
// When read_more is NULL the test ciphertext is already in src. Intermediate
// chunks are full AES blocks. The consumer never sees an unauthenticated slot.
static bool gcm_record(mbedtls_gcm_context *ctx,uint8_t *src,uint8_t *dst,size_t n,
                       const uint8_t iv[12],const uint8_t header[4],uint8_t tag[16],
                       bool (*read_more)(uint8_t *,size_t),int64_t *cost){
    int64_t start=now();
    // The P4 DMA implementation consumes each block before overwriting it.
    // Verify in-place support on this SDK at startup before accepting traffic.
    if(n<=fast.capacity){
        if(read_more && (!read_more(fast.data,n) || !read_more(tag,16)))return false;
        start=now();
        if(!read_more)memcpy(fast.data,src,n);
        if(mbedtls_gcm_auth_decrypt(ctx,n,iv,12,header,4,tag,16,fast.data,fast.data))return false;
        store_plaintext(dst,fast.data,n);
        *cost=now()-start;
        return true;
    }
    size_t out=0;
    uint8_t computed[16];
    if(mbedtls_gcm_starts(ctx,MBEDTLS_GCM_DECRYPT,iv,12) ||
       mbedtls_gcm_update_ad(ctx,header,4))return false;
    *cost=now()-start;
    for(size_t off=0;off<n;off+=RX_CHUNK){
        size_t size=MIN(n-off,RX_CHUNK);
        if(read_more && !read_more(src+off,size))goto fail;
        start=now();
        if(mbedtls_gcm_update(ctx,src+off,size,dst+off,size,&out) || out!=size)goto fail;
        *cost+=now()-start;
    }
    if(read_more && !read_more(tag,16))goto fail;
    start=now();
    out=0;
    uint8_t tail[16];
    if(mbedtls_gcm_finish(ctx,tail,sizeof tail,&out,computed,16) || out ||
       mbedtls_ct_memcmp(computed,tag,16))goto fail;
    *cost+=now()-start;
    return true;
fail:
    mbedtls_platform_zeroize(dst,n);
    return false;
}

static bool gcm_check(void){
    mbedtls_gcm_context test;
    mbedtls_gcm_init(&test);
    uint8_t key[16],iv[12]={0},header[4],tag[16];
    esp_fill_random(key,sizeof key);
    bool ok=!mbedtls_gcm_setkey(&test,MBEDTLS_CIPHER_ID_AES,key,128);
    mbedtls_platform_zeroize(key,sizeof key);
    uint8_t *src=(uint8_t*)viewer.pixels+6*TURBO_MAX,*plain=src+TURBO_MAX,*dst=plain+TURBO_MAX;
    size_t sizes[]={1,RX_CHUNK,fast.capacity?fast.capacity-1:8191,fast.capacity?fast.capacity:8192,fast.capacity+1,87552,131079};
    for(unsigned i=0;ok && i<sizeof sizes/sizeof *sizes;i++){
        size_t n=sizes[i];
        int64_t cost=0;
        put32(header,n);put32(iv+8,i);
        for(size_t j=0;j<n;j++)plain[j]=(uint8_t)(j*17+i);
        ok=!mbedtls_gcm_crypt_and_tag(&test,MBEDTLS_GCM_ENCRYPT,n,iv,12,header,4,plain,src,16,tag) &&
           gcm_record(&test,src,dst,n,iv,header,tag,NULL,&cost) && !memcmp(dst,plain,n);
        LOG("GCM check bytes=%u us=%lld valid=%d",(unsigned)n,(long long)cost,ok);
        tag[0]^=1;
        ok=ok && !gcm_record(&test,src,dst,n,iv,header,tag,NULL,&cost);
    }
    mbedtls_gcm_free(&test);
    return ok;
}
