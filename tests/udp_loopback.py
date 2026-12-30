"""Compile the firmware UDP meter and exercise the real sender on loopback."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
import re
import subprocess
import sys
import threading
import socket
from types import SimpleNamespace

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'tools'))
import udp_probe
from udp_probe import run, RATES, SIZE
from udp_summary import summarize

# Optional deterministic sender faults, injected once per phase.
faults = "--faults" in sys.argv
if faults:
    class Sender(socket.socket):
        def send(self, packet):
            seq = int.from_bytes(packet[2:6], "big")
            if seq == 16:
                return len(packet)
            if seq == 24:
                super().send(packet)
            if seq == 32:
                self.held = bytes(packet)
                return len(packet)
            n = super().send(packet)
            if seq == 33:
                super().send(self.held)
                wrong = bytearray(packet)
                wrong[1] = 0
                super().send(wrong)
            return n
    udp_probe.socket = SimpleNamespace(**{**vars(socket), "socket": Sender})

# Only the board/socket setup, clock and radio metrics are mocked.
src = r'''
#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include "ax900_metrics.h"
static int fd;
static const char address[]="127.0.0.1";
#define TAB5_PROBE_NAME "LOOP"
#define LOG(fmt,...) printf(fmt "\n",##__VA_ARGS__)
typedef struct {int connection_id;} ax900_link_status_t;
static void ax900_get_link_status(ax900_link_status_t *s){s->connection_id=1;}
static bool ax_valid(ax900_link_status_t *s){return s->connection_id==1;}
void ax900_get_metrics(ax900_metrics_t *s){memset(s,0,sizeof *s);}
static uint32_t read32(const uint8_t *p){uint32_t n;memcpy(&n,p,4);return ntohl(n);}
static int64_t now(void){
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
static bool dial(int port){
    fd=socket(AF_INET,SOCK_STREAM,0);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(port)};
    inet_pton(AF_INET,address,&addr.sin_addr);
    return connect(fd,(struct sockaddr*)&addr,sizeof addr)==0;
}
#include "udp_probe.h"
int main(void){udp_probe();}
'''
with TemporaryDirectory() as temp:
    exe=Path(temp)/'meter'
    subprocess.run(['cc','-std=c11','-Wall','-Werror','-fsanitize=undefined','-I',root/'tests',
                    '-I',root/'third_party/ax900/components/ax900/include','-x','c','-','-o',exe],
                   input=src,text=True,check=True)
    ready=threading.Event()
    with ThreadPoolExecutor(1) as pool:
        sender=pool.submit(run,'127.0.0.1','127.0.0.1',ready)
        assert ready.wait(3)
        result=subprocess.check_output([exe],timeout=50,text=True)
        sender.result(timeout=5)
    print(result)
    rows=re.findall(r'phase=(\d+) target=(\d+) sent=(\d+) unique=(\d+) loss=(\d+) dup=(\d+) reorder=(\d+) gap_us=(\d+) Mbps=([\d.]+) stable=1',result)
    assert len(rows)==len(RATES) and 'UDPTEST complete' in result
    for phase,row in enumerate(rows,1):
        ix,rate,total,unique,loss,dupes,ooo,gap=map(int,row[:-1])
        assert ix==phase and rate==RATES[phase-1] and total==rate*2_000_000//(8*SIZE)
        assert unique+loss==total and unique>0 and float(row[-1])>0
        if faults:
            assert loss>=1 and dupes>=1 and ooo>=1
    assert len(list(summarize(result)))==7
    for bad in (result.replace('stable=1','stable=0',1), result+result, result.split('UDPTEST complete')[0]):
        try:
            list(summarize(bad))
        except ValueError:
            continue
        raise AssertionError('accepted invalid log')
    print('PASS 12 synthetic loopback phases (not a radio measurement)')
