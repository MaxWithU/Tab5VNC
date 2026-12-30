#pragma once
#include "lwip/tcpip.h"
// Probe traffic uses IPv4 without options, EtherType 0800 and source port
// 15907. Count only synthetic downlink frames, before lwIP takes ownership.
typedef struct {unsigned input[2],rejected,posted[2],failed;} probe_counts_t;
static probe_counts_t probe_totals;
#define COUNT(k) __atomic_fetch_add(&probe_totals.k,1u,__ATOMIC_RELAXED)
err_t __real_tcpip_input(struct pbuf *,struct netif *);
err_t __wrap_tcpip_input(struct pbuf *p,struct netif *net){
    const uint8_t *b=p->payload;
    bool match=p->len>=42 && p->tot_len==PROBE_SIZE+42 && b[12]==8 && b[13]==0 &&
               b[14]==0x45 && b[23]==17 && b[34]==(15907>>8) && b[35]==(15907&255);
    if(match)COUNT(input[xPortGetCoreID()]);
    err_t e=__real_tcpip_input(p,net);
    if(match && e!=ERR_OK)COUNT(rejected);
    return e;
}
void tab5_udp_post(int err){
    if(err)COUNT(failed);
    else COUNT(posted[xPortGetCoreID()]);
}
#undef COUNT
static probe_counts_t probe_snapshot(void){
#define GET(k) __atomic_load_n(&probe_totals.k,__ATOMIC_RELAXED)
    return (probe_counts_t){.input={GET(input[0]),GET(input[1])},.rejected=GET(rejected),
        .posted={GET(posted[0]),GET(posted[1])},.failed=GET(failed)};
#undef GET
}
typedef struct {
    int control,data;
    unsigned phase,rate;
    SemaphoreHandle_t done;
    bool ok;
} probe_job_t;
typedef struct {const char *name;int core,priority;} probe_policy_t;
static const probe_policy_t policies[]={
    {"main",0,1},{"auto5",tskNO_AFFINITY,5},{"cpu0p5",0,5},{"cpu1p5",1,5},
    {"auto6",tskNO_AFFINITY,6},{"cpu1p6",1,6}
};
static bool probe_phase(int control,int data,unsigned phase,unsigned rate);
static void probe_task(void *arg){
    probe_job_t *job=arg;
    job->ok=probe_phase(job->control,job->data,job->phase,job->rate);
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}
static bool probe_matrix(int control,int data){
    const unsigned rates[]={45,50,55,55,50,45};
    unsigned count=sizeof policies/sizeof *policies;
    probe_job_t job={.control=control,.data=data,.done=xSemaphoreCreateBinary(),.ok=true};
    if(!job.done)return false;
    // Mirror the order on the way down, interleaving policies at each rate.
    for(unsigned r=0;r<sizeof rates/sizeof *rates && job.ok;r++){
        for(unsigned i=0;i<count && job.ok;i++){
            unsigned k=r%2?count-1-i:i;
            const probe_policy_t *policy=&policies[k];
            job.phase++;job.rate=rates[r];
            LOG("SCHED phase=%u policy=%s",job.phase,policy->name);
            if(!k)job.ok=probe_phase(control,data,job.phase,job.rate);
            else if(xTaskCreatePinnedToCore(probe_task,"probe_rx",6144,&job,policy->priority,NULL,policy->core)==pdPASS)
                xSemaphoreTake(job.done,portMAX_DELAY);
            else job.ok=false;
        }
    }
    vSemaphoreDelete(job.done);
    return job.ok;
}
