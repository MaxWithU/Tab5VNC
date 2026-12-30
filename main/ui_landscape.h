#pragma once
// Original twilight landscape. Draw once into idle viewer memory; no timers,
// extra framebuffer allocation, or work while streaming.
#define SCENE_W 576
static uint32_t sky_random(uint32_t *seed){
    *seed=*seed*1664525u+1013904223u;
    return *seed>>8;
}
static uint32_t sky_mix(uint32_t a,uint32_t b,int q){
    if(q<=0)return a;
    if(q>=256)return b;
    unsigned p=256-q;
    return ((((a&0xff00ff)*p+(b&0xff00ff)*q)>>8)&0xff00ff) |
        ((((a&0xff00)*p+(b&0xff00)*q)>>8)&0xff00);
}
static uint16_t sky_565(uint32_t c){
    return (uint16_t)(((c>>8)&0xf800)|((c>>5)&0x7e0)|((c>>3)&31));
}
static void sky_span(uint16_t *fb,int x,int y,int len,uint32_t color){
    if(y<0 || y>=720)return;
    int stop=x+len<SCENE_W?x+len:SCENE_W;
    for(int i=x<0?0:x;i<stop;i++)fb[y*SCENE_W+i]=sky_565(color);
}
static void sky_pine(uint16_t *fb,int x,int base,int height,uint32_t c,uint32_t *seed){
    for(int i=0;i<height;i++){
        int width=(i*(10+(i*8/height)%4))/100;
        width=width*(5+i%(height/7+1)*6/(height/7+1))/9;
        int l=width* (60+sky_random(seed)%45)/100;
        int r=width* (60+sky_random(seed)%45)/100;
        sky_span(fb,x-l,base-height+i,l+r+1,c);
    }
}
static void ui_landscape(uint16_t *fb){
    uint32_t seed=713;
    const uint32_t stops[]={0x171838,0x3d397b,0x8e6eba,0xf1979e,0xffce9c,0x8b698f,0x3b3a6a,0x181c39,0x101321};
    const int heights[]={0,148,255,346,420,421,520,628,720};
    int stop=1;
    for(int y=0;y<720;y++){
        if(y>=heights[stop])stop++;
        int q=(y-heights[stop-1])*256/(heights[stop]-heights[stop-1]);
        int ripple=sky_random(&seed)%29-14;
        for(int x=0;x<SCENE_W;x++){
            int d=(int)(sky_random(&seed)%7)-3;
            uint32_t c=sky_mix(stops[stop-1],stops[stop],q+d);
            int dx=x-340,dy=y-299;
            if(y<421){
                int dist=dx*dx+dy*dy;
                c=sky_mix(c,0xffb589,(48000-dist)/410);
                c=sky_mix(c,0xffdd9f,(10800-dist)/78);
                c=sky_mix(c,sky_mix(0xfff4d7,0xffd090,(y-240)*2),(3650-dist)*2);
            }else if(y<590){
                int band=y-420;
                c=sky_mix(c,0xffb08d,(165-band)-abs(dx+ripple)*2);
                if(abs(dx+ripple)<(150-band)/3 && ripple>3)c=sky_mix(c,0xffdd9f,180-band);
            }
            // Stable sub-step dithering for 5/6/5 gradients, including the sun.
            unsigned grain=sky_random(&seed)&7;
            unsigned red=(c>>16)+grain,green=((c>>8)&255)+(grain>>1),blue=(c&255)+grain;
            fb[y*SCENE_W+x]=sky_565(((red>255?255:red)<<16) |
                                     ((green>255?255:green)<<8) | (blue>255?255:blue));
        }
    }
    for(int i=0;i<82;i++){
        int x=sky_random(&seed)%574+1,y=sky_random(&seed)%222;
        if(x<310 && y<112)continue;
        uint32_t c=sky_mix(0x7774a6,0xfff8df,sky_random(&seed)%240);
        sky_span(fb,x,y,1,c);
        if(i%13==0){
            sky_span(fb,x-1,y,3,c);sky_span(fb,x,y-2,1,c);
            sky_span(fb,x,y+1,1,c);sky_span(fb,x,y-1,1,c);
        }
    }
    for(int i=0;i<340;i++){
        int x=sky_random(&seed)%580,y=425+sky_random(&seed)%166;
        if(abs(x-340)>70)sky_span(fb,x,y,2+sky_random(&seed)%40,sky_mix(0xc28bac,0x313458,(y-415)*2));
    }
    static const int ridges[][13]={
        {281,313,330,293,323,349,338,366,346,321,299,334,285},
        {331,340,375,347,362,383,401,388,372,358,375,332,341},
        {324,358,371,398,404,411,419,419,416,396,389,364,350},
        {369,388,417,428,447,453,483,510,461,434,407,397,380},
        {432,457,477,504,522,539,553,565,547,521,502,456,410},
        {507,534,552,555,571,596,603,604,582,574,538,506,477}};
    const uint32_t colors[]={0xae78a4,0x805888,0x574577,0x37335e,0x222447,0x111628};
    const int bottoms[]={420,420,420,452,526,719};
    for(int k=0;k<6;k++){
        int noise=0;
        for(int x=0;x<SCENE_W;x++){
            int j=x/48,r=x%48;
            noise=(noise*7)/8+(int)(sky_random(&seed)%5)-2;
            int top=(ridges[k][j]*(48-r)+ridges[k][j+1]*r)/48+noise;
            if(top>bottoms[k])continue;
            for(int y=top;y<=bottoms[k];y++)
                fb[y*SCENE_W+x]=sky_565(k==5?sky_mix(colors[k],0x101321,(y-570)*3):colors[k]);
            if(k>=3 && (sky_random(&seed)%3)==0)
                sky_pine(fb,x,top+4,6+sky_random(&seed)%((k-2)*9),colors[k],&seed);
        }
    }
    for(int x=0;x<SCENE_W;x+=7){
        int edge=abs(x-314);
        if(edge<120)continue;
        sky_pine(fb,x,626,30+(edge-120)*(48+sky_random(&seed)%70)/100,0x101321,&seed);
    }
}
