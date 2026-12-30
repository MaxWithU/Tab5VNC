#pragma once
#include "gestures.h"
typedef struct {
    Contacts anchor;
    bool native_scroll;
    uint32_t four_since;
    bool four_pending;
    uint32_t last_tap;
    bool tapped;
} PadState;
typedef void (*TouchSend)(Contacts);
typedef void (*ShortcutSend)(uint16_t);

// The displayed pointer and the RFB button events share one coordinate.
static void pad_step(PadState *state,Gesture *g,Contact *cursor,Contacts c,uint32_t ms,
                     PointSend send,TouchSend native,ShortcutSend shortcut){
    if(g->block){if(!c.n)*g=(Gesture){0};return;}
    if(!c.n){
        if(state->native_scroll)native(c);
        else if(g->drag)send(0,*cursor);
        else if(g->fingers && g->fingers<=2 && !g->cancel && ms-g->start<350){
            send(g->fingers==1?1:4,*cursor);send(0,*cursor);
            state->tapped=g->fingers==1;state->last_tap=ms;
        }else state->tapped=false;
        state->native_scroll=false;state->four_pending=false;
        *g=(Gesture){0};return;
    }
    // Latch a completed swipe through all finger-count changes until release.
    if(g->fingers==3 && g->axis)return;
    if(c.n<g->fingers)return;
    Contact p={0};
    for(int i=0;i<c.n;i++){p.x+=c.p[i].x;p.y+=c.p[i].y;}
    p.x/=c.n;p.y/=c.n;
    // A brief fourth contact on the ST7123 must not steal a three-finger swipe.
    // Treat fast four-contact strokes as swipes. Require a settled hold to drag.
    int contacts=c.n;
    if(c.n==4 && g->fingers<4){
        if(!state->four_pending){
            state->four_pending=true;state->four_since=ms;
        }
        if(ms-state->four_since<160 || (g->fingers==3 &&
            abs(p.x-g->last.x)+abs(p.y-g->last.y)>24))c.n=3;
    }else state->four_pending=false;
    if(c.n==3 && g->fingers==3 && state->anchor.n!=contacts){
        state->anchor.n=contacts;
        g->last.x+=p.x-g->prev.x;g->last.y+=p.y-g->prev.y;
        g->prev=p;return;
    }
    if(c.n>g->fingers){
        if(g->drag){send(0,*cursor);g->drag=false;}
        if(state->native_scroll){native((Contacts){0});state->native_scroll=false;}
        if(!g->fingers)g->start=ms;
        if(c.n!=1 || ms-state->last_tap>300)state->tapped=false;
        state->anchor=c;
        state->anchor.n=contacts;g->prev=p;
        g->cancel=false;g->axis=0;
        g->fingers=c.n;g->last=p;return;
    }
    int dx=p.x-g->last.x,dy=p.y-g->last.y;
    if(c.n==3){
        g->prev=p;
        if(!g->axis && (abs(dx)>=48 || abs(dy)>=48)){
            g->axis=1;
            // Swipe left exposes the space on the right. Up opens Mission Control.
            shortcut(abs(dx)>abs(dy)?(dx<0?0xff53:0xff51):(dy<0?0xff52:0xff54));
        }
        return;
    }
    if(c.n==2 && native){
        if(!state->native_scroll){
            // Avoid emitting a right click as the third finger lands.
            if(ms-g->start<60)return;
            int sx=state->anchor.p[1].x-state->anchor.p[0].x;
            int sy=state->anchor.p[1].y-state->anchor.p[0].y;
            int ux=c.p[1].x-c.p[0].x,uy=c.p[1].y-c.p[0].y;
            if(sx*ux+sy*uy<0){ux=-ux;uy=-uy;}
            if(abs(dx)<8 && abs(dy)<8 && abs(ux-sx)+abs(uy-sy)<14)return;
            native(state->anchor);state->native_scroll=true;
        }
        native(c);return;
    }
    if(abs(dx)+abs(dy)<(c.n==2?16:g->cancel?1:4))return;
    g->cancel=true;g->last=p;
    if(c.n==2){
        send(abs(dx)>abs(dy)?(dx>0?32:64):(dy>0?8:16),*cursor);send(0,*cursor);
    }else if(c.n==1 || c.n==4){
        if((state->tapped || c.n==4) && !g->drag){send(1,*cursor);g->drag=true;}
        state->tapped=false;
        int x=cursor->x+dx,y=cursor->y+dy;
        *cursor=(Contact){x<0?0:x>1279?1279:x,y<0?0:y>719?719:y};
        send(g->drag?1:0,*cursor);
    }
}
