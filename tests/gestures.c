#include "../main/pad_actions.h"
#include <assert.h>
#include <stdio.h>
static Gesture g;
static int masks[100],n;
static Contact last;
static void emit(int m,Contact p){masks[n++]=m;last=p;}
static void feed(int fingers,int x,int y,int ms){
    Contacts c={.n=fingers,.p={{x,y},{x+50,y},{x+100,y}}};
    gesture_step(&g,c,ms,true,emit);
}
static PadState state;
static int keys,packets,last_key;
static void shortcut(uint16_t key){keys++;last_key=key;}
static void touch(Contacts c){packets++;}
static void relative_step(Gesture *g,Contact *cursor,Contacts c,uint32_t ms,PointSend send){
    pad_step(&state,g,cursor,c,ms,send,touch,shortcut);
}
int main(void){
    feed(1,100,100,10);feed(0,0,0,45);
    assert(n==2 && masks[0]==1 && masks[1]==0 && last.x==100);
    n=0;feed(1,100,100,10);feed(1,121,121,45);feed(0,0,0,90);
    assert(n==3 && masks[0]==1 && masks[1]==1 && !masks[2] && last.x==121);
    n=0;feed(1,100,100,10);feed(2,100,100,30);feed(1,150,100,70);feed(0,0,0,100);
    assert(n==2 && masks[0]==4 && !masks[1]);
    n=0;feed(2,100,100,0);feed(2,100,137,32);feed(1,100,137,45);feed(0,0,0,60);
    assert(n==4 && masks[0]==8 && masks[2]==8 && !masks[3]);
    n=0;feed(2,100,100,0);feed(2,82,100,15);feed(0,0,0,60);
    assert(n==2 && masks[0]==64 && !masks[1]);
    n=0;feed(3,100,100,0);feed(0,0,0,60);
    assert(n==2 && masks[0]==2 && !masks[1]);
    n=0;feed(1,100,100,0);feed(1,100,100,450);feed(2,100,100,500);feed(0,0,0,540);
    assert(n==2 && masks[0]==1 && !masks[1]);
    n=0;gesture_step(&g,(Contacts){.n=1},0,false,emit);
    assert(n==1 && masks[0]==1);
    gesture_step(&g,(Contacts){0},50,false,emit);
    assert(n==2 && !masks[1]);
    n=0;
    Contact cursor={640,360};
    Contacts c={.n=1,.p={{100,100}}};
    relative_step(&g,&cursor,c,1,emit);
    assert(n==0);
    c.p[0].x+=30;
    relative_step(&g,&cursor,c,20,emit);
    relative_step(&g,&cursor,(Contacts){0},40,emit);
    assert(n==1 && !masks[0] && last.x==670);
    c.n=2;
    relative_step(&g,&cursor,c,70,emit);
    relative_step(&g,&cursor,(Contacts){0},90,emit);
    assert(n==3 && masks[1]==4 && !masks[2] && last.x==670);
    for(int d=0;d<4;d++){
        int dx[]={90,0,-90,0},dy[]={0,-90,0,90};
        Contacts three={.n=3,.p={{250,200},{300,200},{350,200}}};
        relative_step(&g,&cursor,(Contacts){.n=1},1,emit);
        relative_step(&g,&cursor,(Contacts){.n=2},15,emit);
        relative_step(&g,&cursor,three,32,emit);
        for(int j=0;j<3;j++){three.p[j].x+=dx[d];three.p[j].y+=dy[d];}
        relative_step(&g,&cursor,three,112,emit);
        relative_step(&g,&cursor,three,150,emit);
        relative_step(&g,&cursor,(Contacts){.n=2},160,emit);
        relative_step(&g,&cursor,(Contacts){0},170,emit);
        assert(keys==d+1 && last_key==0xff51+d && n==3 && packets==0);
    }
    relative_step(&g,&cursor,c,180,emit);c.p[0].x+=60;
    relative_step(&g,&cursor,c,265,emit);
    relative_step(&g,&cursor,(Contacts){0},300,emit);
    assert(packets==3 && n==3);
    Contacts multi={.n=3,.p={{100,200},{200,200},{300,200},{400,200}}};
    relative_step(&g,&cursor,multi,400,emit);
    multi.n=4;
    relative_step(&g,&cursor,multi,417,emit);
    for(int i=0;i<4;i++)multi.p[i].y-=55;
    relative_step(&g,&cursor,multi,490,emit);
    relative_step(&g,&cursor,multi,700,emit);
    relative_step(&g,&cursor,(Contacts){0},740,emit);
    assert(keys==5 && last_key==0xff52 && n==3);
    relative_step(&g,&cursor,multi,800,emit);
    relative_step(&g,&cursor,multi,980,emit);
    for(int i=0;i<4;i++)multi.p[i].x+=12;
    relative_step(&g,&cursor,multi,1020,emit);
    relative_step(&g,&cursor,(Contacts){0},1050,emit);
    assert(n==6 && masks[3]==1 && masks[4]==1 && masks[5]==0 && keys==5);
    puts("PASS extra contact during swipe and deliberate four-finger drag");
    puts("PASS four swipe directions, latch, finger release and native scroll");
    puts("PASS relative movement and right tap");
    puts("PASS tap, drag, right/middle click, scroll, drag cancellation, legacy mode");
}
