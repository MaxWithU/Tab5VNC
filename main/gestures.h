#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
typedef struct { int x,y; } Contact;
typedef struct { int n; Contact p[5]; } Contacts;
typedef void (*PointSend)(int mask,Contact point);
typedef struct {
    int fingers,axis;
    bool drag,scroll,cancel,block;
    Contact origin,last,center,prev;
    uint32_t start;
} Gesture;
static void gesture_step(Gesture *g,Contacts c,uint32_t ms,bool enabled,PointSend send){
    if(g->block){
        if(!c.n)*g=(Gesture){0};
        return;
    }
    if(!c.n){
        if(g->drag)send(0,g->last);
        else if(!g->cancel && !g->scroll && g->fingers){
            if(g->fingers==1){
                send(1,g->origin);send(0,g->origin);
            }else if(g->fingers<=3 && ms-g->start<=350){
                send(g->fingers==2?4:2,g->origin);send(0,g->origin);
            }
        }
        *g=(Gesture){0};
        return;
    }
    if(!enabled)c.n=1;
    if(!g->fingers){
        g->start=ms;
        g->origin=g->last=c.p[0];
        if(!enabled){g->fingers=1;send(1,g->origin);g->drag=true;}
    }
    if(c.n>g->fingers){
        if(g->drag || g->scroll){
            if(g->drag)send(0,g->last);
            *g=(Gesture){.block=true};
            return;
        }
        g->fingers=c.n;
        int x=0,y=0;
        for(int i=0;i<c.n;i++){x+=c.p[i].x;y+=c.p[i].y;}
        g->center=g->prev=(Contact){x/c.n,y/c.n};
    }
    if(c.n<g->fingers)return;
    if(c.n==1){
        Contact p=c.p[0];
        if(!g->drag && (abs(p.x-g->origin.x)>=8 || abs(p.y-g->origin.y)>=8 || ms-g->start>=350)){
            send(1,g->origin);g->drag=true;
        }
        if(g->drag && (p.x!=g->last.x || p.y!=g->last.y))send(1,p);
        g->last=p;
        return;
    }
    int x=0,y=0;
    for(int i=0;i<c.n;i++){x+=c.p[i].x;y+=c.p[i].y;}
    x/=c.n;y/=c.n;
    int dx=x-g->center.x,dy=y-g->center.y;
    if(abs(dx)>10 || abs(dy)>10)g->cancel=true;
    if(c.n!=2)return;
    if(!g->axis && (abs(dx)>=16 || abs(dy)>=16))g->axis=abs(dx)>abs(dy)?1:2;
    if(!g->axis)return;
    int delta=g->axis==1?x-g->prev.x:y-g->prev.y;
    for(int i=0;i<4 && abs(delta)>=16;i++){
        int step=delta>0?16:-16;
        int mask=g->axis==1?(step>0?32:64):(step>0?8:16);
        send(mask,g->origin);send(0,g->origin);
        if(g->axis==1)g->prev.x+=step;else g->prev.y+=step;
        delta-=step;g->scroll=true;
    }
}
