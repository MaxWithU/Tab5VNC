"""Run the two actual guard functions with a mock DMA and concurrent CPU writer."""
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

root=Path(__file__).resolve().parents[1]
s=(root/'main/turbo_blit.h').read_text()
code=r'''
#include <pthread.h>
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include <sched.h>
#define portMAX_DELAY 0
#define pdTRUE 1
#define ESP_OK 0
#define ESP_ERR_TIMEOUT -1
#define ESP_ERROR_CHECK(x) assert((x)==0)
static pthread_mutex_t bus=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t *blit_bus=&bus;
static bool blit_ready=true,success=false;
static atomic_int calls,finished;
static uint8_t src[32768],dst[32768];
static int xSemaphoreTake(pthread_mutex_t *m,int t){
    atomic_fetch_add(&calls,1);
    return !pthread_mutex_lock(m);
}
static void xSemaphoreGive(pthread_mutex_t *m){assert(!pthread_mutex_unlock(m));}
static bool blit_start(void *p,int x,int y,int w,int h){return success;}
static void blit_finish(void){
    while(atomic_load(&calls)<2)sched_yield();
    assert(dst[0]==0);
    atomic_store(&finished,1);
}
''' + s[s.index('static bool panel_copy('):] + r'''
static void *writer(void *arg){
    while(!atomic_load(&calls))sched_yield();
    store_plaintext(dst,src,sizeof dst);
    assert(atomic_load(&finished));
    return NULL;
}
int main(void){
    assert(!panel_copy(src,0,0,80,80) && calls==0);
    assert(!panel_copy(src,0,0,560,720) && calls==1);
    assert(!pthread_mutex_trylock(&bus));
    assert(!pthread_mutex_unlock(&bus));
    success=true;calls=0;
    memset(src,0xa7,sizeof src);
    pthread_t worker;
    assert(!pthread_create(&worker,NULL,writer,NULL));
    assert(panel_copy(src,0,0,560,720));
    pthread_join(worker,NULL);
    assert(!memcmp(src,dst,sizeof src) && calls==2);
    store_plaintext(dst,src,128);
    blit_ready=false;
    store_plaintext(dst,src,sizeof src);
    assert(calls==2 && !panel_copy(src,0,0,560,720));
    puts("PASS DMA completion before CPU store, failure unlock, small and fallback paths");
}
'''
with TemporaryDirectory() as tmp:
    exe=Path(tmp)/"test"
    subprocess.run(["cc","-Wall","-Werror","-std=c11","-fsanitize=undefined","-pthread","-x","c","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True,timeout=5)
