#pragma once
// Synthetic downlink only. TCP carries one request and one timing per phase.
// Keep packet size identical to TurboVideo, including its six-byte prefix.
#define PROBE_SIZE 1286u
#define PROBE_MAX 12000u
#ifdef TAB5_SCHED_TEST
#include "udp_schedule.h"
#endif
static bool probe_phase(int control,int data,unsigned phase,unsigned rate){
    static uint8_t seen[(PROBE_MAX+7)/8],packet_buf[PROBE_SIZE+1];
    memset(seen,0,sizeof seen);
    unsigned expect=rate*2000000u/(8*PROBE_SIZE);
    if(expect>PROBE_MAX)return false;
    uint8_t cmd=(uint8_t)phase;
    ax900_link_status_t before,after;
    ax900_metrics_t pre,post;
    ax900_get_link_status(&before);
    if(!ax_valid(&before))return false;
    ax900_get_metrics(&pre);
#ifdef TAB5_SCHED_TEST
    probe_counts_t from=probe_snapshot();
    unsigned cores[2]={0};
#endif
    if(send(control,&cmd,1,0)!=1)return false;
    unsigned unique=0,dupes=0,reorder=0,highest=0;
    int64_t start=now(),last=0,first=0,maxgap=0;
    while(unique<expect && now()-start<2800000){
        int n=recv(data,packet_buf,sizeof packet_buf,0);
        if(n<0){
            if(errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR)return false;
            if(now()-start>2200000 && last && now()-last>100000)break;
            continue;
        }
        if(n!=PROBE_SIZE || packet_buf[0]!=0xa5 || packet_buf[1]!=phase)continue;
        unsigned seq=read32(packet_buf+2);
        if(seq>=expect)continue;
        unsigned mask=1u<<(seq%8);
        if(seen[seq/8]&mask){dupes++;continue;}
        seen[seq/8]|=mask;
#ifdef TAB5_SCHED_TEST
        cores[xPortGetCoreID()]++;
#endif
        if(seq<highest)reorder++;else highest=seq;
        int64_t t=now();
        if(!unique)first=t;
        if(last && t-last>maxgap)maxgap=t-last;
        last=t;unique++;
    }
    uint8_t stamp[4];
    if(recv(control,stamp,sizeof stamp,MSG_WAITALL)!=sizeof stamp)return false;
    unsigned elapsed=read32(stamp);
    if(!elapsed)return false;
#ifdef TAB5_SCHED_TEST
    probe_counts_t to=probe_snapshot();
#define D(k) (to.k-from.k)
    LOG("STACK phase=%u in0=%u in1=%u reject=%u post0=%u post1=%u failed=%u rx0=%u rx1=%u",
        phase,D(input[0]),D(input[1]),D(rejected),D(posted[0]),D(posted[1]),D(failed),cores[0],cores[1]);
#undef D
#endif
    ax900_get_metrics(&post);
    ax900_get_link_status(&after);
    bool stable=ax_valid(&after) && after.connection_id==before.connection_id;
    int64_t span=last-first;
    if(span<elapsed)span=elapsed;
#define AX_DIFF(k) ((unsigned)(post.value[k]-pre.value[k]))
    LOG("UDPTEST %s phase=%u target=%u sent=%u unique=%u loss=%u dup=%u reorder=%u gap_us=%lld Mbps=%.3f stable=%u",
        TAB5_PROBE_NAME,phase,rate,expect,unique,expect-unique,dupes,reorder,(long long)maxgap,
        unique*8.0*PROBE_SIZE/span,(unsigned)stable);
    LOG("USBTEST phase=%u completions=%u parse_us=%u drained=%u refill_us=%u empty=%u full=%u malformed=%u",
        phase,AX_DIFF(AX900_RX_COMPLETIONS),AX_DIFF(AX900_RX_PARSE_US),AX_DIFF(AX900_RX_DRAINED),
        AX_DIFF(AX900_RX_REFILL_US),AX_DIFF(AX900_RX_POOL_EMPTY),AX_DIFF(AX900_RX_QUEUE_FULL),AX_DIFF(AX900_RX_MALFORMED));
#undef AX_DIFF
    return stable;
}
static void udp_probe(void){
#ifndef TAB5_SCHED_TEST
    static const uint8_t rates[]={25,30,35,40,45,50,50,45,40,35,30,25};
#endif
    if(!dial(15907)){LOG("UDPTEST no server");return;}
    int s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    struct sockaddr_in peer={.sin_family=AF_INET,.sin_port=htons(15907)},local;
    socklen_t len=sizeof local;
    struct timeval t={.tv_usec=30000};
    bool ok=s>=0 && inet_pton(AF_INET,address,&peer.sin_addr)==1 &&
        !setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t) &&
        !connect(s,(struct sockaddr*)&peer,sizeof peer) &&
        !getsockname(s,(struct sockaddr*)&local,&len) &&
        send(fd,&local.sin_port,2,0)==2;
#ifdef TAB5_SCHED_TEST
    if(ok)ok=probe_matrix(fd,s);
#else
    for(unsigned i=0;ok && i<sizeof rates;i++)ok=probe_phase(fd,s,i+1,rates[i]);
#endif
    if(s>=0)close(s);
    close(fd);fd=-1;
    LOG("UDPTEST %s",ok?"complete":"incomplete");
}
