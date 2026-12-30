#pragma once
// Separate authenticated datagrams prevent a long JPEG transfer from blocking audio.
#define SOUND_SAMPLES 480
#define SOUND_BYTES (2*SOUND_SAMPLES)
static struct {
    int fd;
    mbedtls_gcm_context cipher;
    esp_codec_dev_handle_t speaker;
    SemaphoreHandle_t stopped;
    bool running;
    int vol_want;
    bool mute_want,vol_dirty;
    uint8_t payload[SOUND_BYTES+21] __attribute__((aligned(16)));
    int16_t pcm[SOUND_SAMPLES],stereo[2*SOUND_SAMPLES];
} sound={.fd=-1,.vol_want=55};

static void sound_apply_volume(int vol,bool muted){
    if(vol<0)vol=0;
    if(vol>100)vol=100;
    __atomic_store_n(&sound.vol_want,vol,__ATOMIC_RELEASE);
    __atomic_store_n(&sound.mute_want,muted,__ATOMIC_RELEASE);
    __atomic_store_n(&sound.vol_dirty,true,__ATOMIC_RELEASE);
}

static void sound_player(void *param){
    const uint32_t peer_ip=inet_addr(address);
    uint32_t last=0,accepted=0,missed=0,errors=0;
    int64_t report=0;
    while(__atomic_load_n(&sound.running,__ATOMIC_ACQUIRE)){
        if(__atomic_exchange_n(&sound.vol_dirty,false,__ATOMIC_ACQ_REL) && sound.speaker){
            int v=__atomic_load_n(&sound.vol_want,__ATOMIC_ACQUIRE);
            bool m=__atomic_load_n(&sound.mute_want,__ATOMIC_ACQUIRE);
            (void)esp_codec_dev_set_out_vol(sound.speaker,v);
            (void)esp_codec_dev_set_out_mute(sound.speaker,m || v==0);
        }
        struct sockaddr_in peer;
        socklen_t len=sizeof peer;
        uint8_t *d=sound.payload;
        int n=recvfrom(sound.fd,d,sizeof sound.payload,0,(struct sockaddr*)&peer,&len);
        if(n!=SOUND_BYTES+20 || peer.sin_addr.s_addr!=peer_ip)continue;
        uint32_t seq=read32(d);
        if(seq<=last)continue;
        uint8_t iv[12]={0};
        memcpy(iv+8,d,4);
        if(mbedtls_gcm_auth_decrypt(&sound.cipher,SOUND_BYTES,iv,12,d,4,d+4+SOUND_BYTES,16,
                                    d+4,(uint8_t*)sound.pcm)!=0)continue;
        missed+=seq-last-1;last=seq;
        for(int i=0;i<SOUND_SAMPLES;i++){
            sound.stereo[2*i]=sound.pcm[i];sound.stereo[2*i+1]=sound.pcm[i];
        }
        if(esp_codec_dev_write(sound.speaker,sound.stereo,sizeof sound.stereo)==ESP_CODEC_DEV_OK)accepted++;
        else errors++;
        if(now()>=report){
            LOG("Audio played=%u missed=%u errors=%u",(unsigned)accepted,(unsigned)missed,(unsigned)errors);
            report=now()+3000000;
        }
    }
    xSemaphoreGive(sound.stopped);
    vTaskDelete(NULL);
}
static void sound_end(void){
    if(sound.fd<0)return;
    if(__atomic_exchange_n(&sound.running,false,__ATOMIC_ACQ_REL)){
        xSemaphoreTake(sound.stopped,portMAX_DELAY);
    }
    if(sound.speaker){
        esp_codec_dev_set_out_mute(sound.speaker,true);
        esp_codec_dev_close(sound.speaker);
    }
    bsp_feature_enable(BSP_FEATURE_SPEAKER,false);
    close(sound.fd);sound.fd=-1;
    mbedtls_gcm_free(&sound.cipher);
    memset(sound.pcm,0,sizeof sound.pcm);memset(sound.stereo,0,sizeof sound.stereo);
}
#if __has_include("pairing.h")
static uint16_t sound_prepare(const uint8_t salt[48]){
    if(!sound_enabled)return 0;
    if(!sound.stopped)sound.stopped=xSemaphoreCreateBinary();
    if(!sound.stopped)return 0;
    sound.fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(sound.fd<0)return 0;
    mbedtls_gcm_init(&sound.cipher);
    struct timeval timeout={.tv_usec=80000};
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_ANY)};
    socklen_t len=sizeof addr;
    if(setsockopt(sound.fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout) ||
       bind(sound.fd,(struct sockaddr*)&addr,sizeof addr) ||
       getsockname(sound.fd,(struct sockaddr*)&addr,&len))goto fail;
    uint8_t key[16];
    int rc=mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),salt,48,pair_key,sizeof pair_key,
                        (const uint8_t*)"T5-audio",8,key,sizeof key);
    if(!rc)rc=mbedtls_gcm_setkey(&sound.cipher,MBEDTLS_CIPHER_ID_AES,key,128);
    mbedtls_platform_zeroize(key,sizeof key);
    if(rc)goto fail;
    return ntohs(addr.sin_port);
fail:
    sound_end();return 0;
}
#endif
static void sound_start(void){
    if(sound.fd<0)return;
    if(!sound.speaker)sound.speaker=bsp_audio_codec_speaker_init();
    else bsp_feature_enable(BSP_FEATURE_SPEAKER,true);
    esp_codec_dev_sample_info_t format={.bits_per_sample=16,.channel=2,.sample_rate=48000};
    int init_vol=55;
    bool init_mute=false;
#ifdef TAB5_HAS_HMI
    init_vol=hmi_get_volume();
    init_mute=hmi_get_muted();
#endif
    __atomic_store_n(&sound.vol_want,init_vol,__ATOMIC_RELEASE);
    __atomic_store_n(&sound.mute_want,init_mute,__ATOMIC_RELEASE);
    __atomic_store_n(&sound.vol_dirty,false,__ATOMIC_RELEASE);
    if(!sound.speaker || esp_codec_dev_open(sound.speaker,&format)!=ESP_CODEC_DEV_OK ||
       esp_codec_dev_set_out_vol(sound.speaker,init_vol)!=ESP_CODEC_DEV_OK ||
       esp_codec_dev_set_out_mute(sound.speaker,init_mute || init_vol==0)!=ESP_CODEC_DEV_OK)goto fail;
    __atomic_store_n(&sound.running,true,__ATOMIC_RELEASE);
    if(xTaskCreate(sound_player,"tab5_sound",6144,NULL,5,NULL)!=pdPASS){
        __atomic_store_n(&sound.running,false,__ATOMIC_RELEASE);
        goto fail;
    }
    LOG("Audio speaker ready 48000 Hz");return;
fail:
    LOG("Audio unavailable; video remains active");
    sound_end();
}
