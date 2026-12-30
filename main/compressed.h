// Encoding 6 uses a continuous zlib stream with sync-flushed rectangles.
#include "miniz.h"
static struct {
    tinfl_decompressor state;
    uint8_t dict[32768],input[4096];
    size_t at;
} *inflater;
static void reset_inflate(void){
    if(!inflater)return;
    tinfl_init(&inflater->state);
    inflater->at=0;
}
static bool inflate_rows(int x,int y,int w,int h,bool test){
    uint8_t len[4];
    if(!viewer.read(len,4) || len[0]>1)return false;
    size_t remaining=(len[0]<<24)+(len[1]<<16)+be16(len+2);
    size_t stride=2*w,done=0,total=stride*h,avail=0;
    uint8_t *p=inflater->input;
    tinfl_status st=TINFL_STATUS_NEEDS_MORE_INPUT;
    while(remaining || avail || st==TINFL_STATUS_HAS_MORE_OUTPUT){
        if(!avail && remaining){
            avail=remaining>sizeof inflater->input?sizeof inflater->input:remaining;
            p=inflater->input;
            if(!viewer.read(p,avail))return false;
            remaining-=avail;
        }
        size_t used=avail,produced=32768-inflater->at;
        uint8_t *out=inflater->dict+inflater->at;
        st=tinfl_decompress(&inflater->state,p,&used,inflater->dict,out,&produced,
                            TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_HAS_MORE_INPUT);
        if(st<0 || (!used && !produced && (avail || remaining)) || produced>total-done)return false;
        p+=used;avail-=used;
        inflater->at=(inflater->at+produced)%32768;
        while(produced){
            size_t row=done/stride,col=done%stride,k=stride-col;
            if(k>produced)k=produced;
            uint8_t *dst=(uint8_t*)(viewer.pixels+(y+row)*viewer.w+x);
            memcpy(dst+col,out,k);
            out+=k;done+=k;produced-=k;
            if(!test && col+k==stride && ((row+1)%128==0 || done==total)){
                int start=row/128*128;
                dirty(x,y+start,w,row+1-start);
            }
        }
        if(st==TINFL_STATUS_DONE){
            reset_inflate();
            return !remaining && !avail && done==total;
        }
    }
    return done==total;
}
static bool compressed_rect(int x,int y,int w,int h){
    return inflate_rows(x,y,w,h,false);
}
static const uint8_t fixture[]={0,0,0,86,120,156,236,193,129,0,0,0,0,128,32,159,253,1,23,169,10,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,106,0,0,0,255,255,0,0,0,84,236,193,129,0,0,0,0,195,32,160,251,251,237,32,213,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,224,2,0,0,255,255};
static size_t fixture_pos;
static bool fixture_read(void *p,size_t n){
    if(n>sizeof fixture-fixture_pos)return false;
    memcpy(p,fixture+fixture_pos,n);
    fixture_pos+=n;
    return true;
}
static bool inflate_selftest(void){
    const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    if(heap_caps_get_free_size(caps)>sizeof *inflater+96*1024 &&
       heap_caps_get_largest_free_block(caps)>=sizeof *inflater)
        inflater=heap_caps_calloc(1,sizeof *inflater,caps);
    LOG("Zlib workspace: %s",inflater?"SRAM":"PSRAM");
    if(!inflater)inflater=heap_caps_calloc(1,sizeof *inflater,MALLOC_CAP_SPIRAM);
    if(!inflater)return false;
    reset_inflate();
    viewer.read=fixture_read;
    viewer.w=256;
    bool ok=true;
    for(int i=0;i<2 && ok;i++){
        ok=inflate_rows(0,0,256,128,true);
        for(int j=0;j<32768 && ok;j++)ok=viewer.pixels[j]==(42+i)*257;
    }
    viewer.read=receive;
    return ok && fixture_pos==sizeof fixture;
}
