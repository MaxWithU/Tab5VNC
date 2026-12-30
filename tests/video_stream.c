// Host adapter for the firmware D2 receive loop. Feed deterministic datagrams
// or a simulated validated TCP fence. OpenSSL stands in for ESP GCM hardware.
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/select.h>
#include <arpa/inet.h>
#include <openssl/evp.h>
#define VIDEO_CHUNK 32768u
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
static uint32_t read32(const uint8_t *p){uint32_t n;memcpy(&n,p,4);return ntohl(n);}
static void put32(uint8_t *p,uint32_t n){n=htonl(n);memcpy(p,&n,4);}
static uint16_t be16(const uint8_t *p){return p[0]*256+p[1];}
static int mbedtls_gcm_auth_decrypt(int *ctx,int n,const uint8_t *iv,int ivlen,
        const uint8_t *aad,int aadlen,const uint8_t *tag,int taglen,const uint8_t *src,uint8_t *out){
    uint8_t key[16]={0};
    EVP_CIPHER_CTX *c=EVP_CIPHER_CTX_new();int k;
    assert(c && ivlen==12 && taglen==16);
    assert(EVP_DecryptInit_ex(c,EVP_aes_128_gcm(),NULL,key,iv)==1);
    if(aadlen)assert(EVP_DecryptUpdate(c,NULL,&k,aad,aadlen)==1);
    assert(EVP_DecryptUpdate(c,out,&k,src,n)==1 && k==n);
    assert(EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_GCM_SET_TAG,16,(void*)tag)==1);
    int ok=EVP_DecryptFinal_ex(c,out+n,&k);
    EVP_CIPHER_CTX_free(c);
    return !ok;
}
#define mbedtls_platform_zeroize(p,n) memset(p,0,n)
static bool gcm_record(int *c,uint8_t *in,uint8_t *out,int n,uint8_t *iv,uint8_t *aad,uint8_t *tag,void *ignored,int64_t *cost){
    return !mbedtls_gcm_auth_decrypt(c,n,iv,12,aad,4,tag,16,in,out);
}
static struct {int fd,cipher;uint32_t last;bool saved;uint8_t buf[1307];} video={.fd=4};
static struct {int capacity;} fast={32768};
static uint8_t wire[200000] __attribute__((aligned(16))),plain[160001];
static int fd=3,pos,end;
static char address[]="127.0.0.1";
#ifdef LIVE
#include <time.h>
#include <stdlib.h>
#include <unistd.h>
static int64_t now(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
#else
static int64_t tick;
static int64_t now(void){return ++tick;}
#endif
static bool rx_stopping(void){return false;}
typedef struct {uint8_t *data;int64_t crypto,header;unsigned seq,records,skipped,fixed;bool internal;} RxFrame;
#ifndef LIVE
static int peek(void){int ch=getchar();if(ch!=EOF)ungetc(ch,stdin);return ch;}
static int wait_input(fd_set *set){
    int ch=peek();FD_ZERO(set);
    if(ch==EOF)return -1;
    FD_SET(ch=='T'?fd:video.fd,set);
    return 1;
}
static int input(uint8_t *buf,struct sockaddr_in *src){
    if(peek()=='T' || peek()==EOF){tick+=60000;errno=EAGAIN;return -1;}
    int c=getchar();
    if(c=='W'){tick+=60000;errno=EAGAIN;return -1;}
    assert(c=='U' || c=='X');
    src->sin_addr.s_addr=inet_addr(c=='X'?"127.0.0.2":address);
    assert(fread(buf,1,1306,stdin)==1306);return 1306;
}
static int rx_read(RxFrame *f){
    assert(getchar()=='T');int n=getchar();
    assert(n>0 && fread(f->data,1,n,stdin)==(size_t)n);
    return n;
}
#define recvfrom(s,d,n,fl,a,l) input(d,&src)
#define select(n,r,w,e,t) wait_input(r)
#else
static int rx_read(RxFrame *f){return -1;}
#endif
#include "../main/video_receive.h"
#include "../main/video_stream.h"
#ifndef LIVE
int main(void){
    while(peek()!=EOF){
        RxFrame f={.data=plain};
        int n=video_next(&f);
        if(n>0 && f.seq){
            for(int i=15;i<n;i++)assert(plain[i]==(uint8_t)(i+f.seq));
        }
        printf("%d %u %u %u %u\n",n,f.seq,f.skipped,f.fixed,video.last);
        if(n<0)break;
    }
}

#else
#ifdef HD
#include <turbojpeg.h>
static uint8_t output[720*1280*3];
#endif
// The test harness supplies a loopback UDP socket and a local feedback pipe.
// Withhold the first 40 receipts, then report only the most recent sequence.
int main(int argc,char **argv){
    assert(argc==5);
    video.fd=atoi(argv[1]);fd=atoi(argv[2]);
    int feedback=atoi(argv[3]),total=atoi(argv[4]);
    struct timeval timeout={.tv_usec=5000};
    assert(setsockopt(video.fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout)==0);
    int64_t first=0,last=0,worst=0;
    int received=0,fixed=0;
#ifdef HD
    tjhandle decoder=tjInitDecompress();
    assert(decoder);
    assert(write(feedback,"RDY!",4)==4);
#endif
    while(video.last<(uint32_t)total){
        RxFrame f={.data=plain};
        int n=video_next(&f);
        if(n<0)break;
        if(!n || f.skipped)fprintf(stderr,"seq=%u len=%d skipped=%u fixed=%u\n",f.seq,n,f.skipped,f.fixed);
        if(!n)continue;
#ifdef HD
        int w,h,subsampling,space;
        assert(!tjDecompressHeader3(decoder,plain+15,n-15,&w,&h,&subsampling,&space));
        assert(w==720 && h==1280);
        assert(!tjDecompress2(decoder,plain+15,n-15,output,w,0,h,TJPF_BGR,0));
#else
        assert(n==127000);
        for(int i=15;i<n;i++)assert(plain[i]==(uint8_t)i);
#endif
        int64_t t=now();
        if(!first)first=t;
        if(last && t-last>worst)worst=t-last;
        last=t;received++;fixed+=f.fixed;
        if(f.seq>=40){
            uint32_t seq=htonl(f.seq);
            assert(write(feedback,&seq,4)==4);
        }
    }
    printf("RX frames=%d missing=%d fixed=%d span_s=%.3f worst_ms=%.3f\n",
           received,total-received,fixed,(last-first)/1e6,worst/1e3);
#ifdef HD
    tjDestroy(decoder);
#endif
    return received==total?0:1;
}
#endif
