#pragma once
// Interleave parity lanes so consecutive lost datagrams hit different lanes.
#define V_SIZE 1280u
#define V_MAX 128u
#define V_LANES 16u
typedef struct {
    uint8_t *base;
    unsigned count,lanes,missing;
    bool seen[V_MAX+V_LANES];
    uint8_t left[V_LANES];
} VideoBlocks;
static bool blocks_init(VideoBlocks *v,uint8_t *base,unsigned bytes){
    if(!bytes || bytes>V_SIZE*V_MAX)return false;
    unsigned count=(bytes+V_SIZE-1)/V_SIZE;
    *v=(VideoBlocks){.base=base,.count=count,.missing=count,.lanes=(count+7)/8};
    for(unsigned i=0;i<count;i++)v->left[i%v->lanes]++;
    return true;
}
static void blocks_add(VideoBlocks *v,unsigned i,const uint8_t *src,unsigned *fixed){
    if(i>=v->count+v->lanes || v->seen[i])return;
    unsigned lane=i<v->count?i%v->lanes:i-v->count;
    unsigned parity=v->count+lane;
    memcpy(v->base+i*V_SIZE,src,V_SIZE);
    v->seen[i]=true;
    if(i<v->count){v->missing--;v->left[lane]--;}
    if(v->left[lane]!=1 || !v->seen[parity])return;
    unsigned lost=lane;
    while(v->seen[lost])lost+=v->lanes;
    uint32_t *out=(uint32_t*)(v->base+lost*V_SIZE);
    memcpy(out,v->base+parity*V_SIZE,V_SIZE);
    for(unsigned j=lane;j<v->count;j+=v->lanes){
        if(j==lost)continue;
        const uint32_t *in=(const uint32_t*)(v->base+j*V_SIZE);
        for(unsigned k=0;k<V_SIZE/4;k++)out[k]^=in[k];
    }
    v->seen[lost]=true;v->left[lane]=0;v->missing--;(*fixed)++;
}
