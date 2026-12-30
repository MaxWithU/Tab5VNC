// Temporary boot probe. Include inside the network-ready loop before connection_form.
// No VNC, pairing, or display lease is used. Synthetic bytes only.
#ifndef TCP_PROBE_PHASES
#define TCP_PROBE_PHASES 6
#endif
_Static_assert(TCP_PROBE_PHASES > 0 && TCP_PROBE_PHASES <= 64,"probe rounds");
{
    static bool ran;
    if(!ran){
        ran=true;
        status("TCP test  /  Keep USB connected");
        bool linked=false;
        for(int i=0;i<6 && !(linked=dial(15907));i++)vTaskDelay(pdMS_TO_TICKS(700));
        if(linked){
            bool ok=true;
            for(int phase=0;phase<TCP_PROBE_PHASES && ok;phase++){
                const bool ack=phase%2;
                const int count=128;
                const int block=87552;
                uint8_t command=phase+1;
                wifi_ap_record_t ap={0};
                ax900_metrics_t pre={0},post={0};
                ax900_link_status_t link={0};
                if(ax_online){
                    ax900_get_metrics(&pre);
                    ax900_get_link_status(&link);
                    if(!ax_valid(&link)){ok=false;break;}
                }else esp_wifi_sta_get_ap_info(&ap);
                // Warm up the same socket before every measured phase.
                if(!raw_write(&command,1)){ok=false;break;}
                for(int left=262144;left>0;){
                    int n=recv(fd,buffer,left>8192?8192:left,0);
                    if(n<=0){ok=false;break;}
                    left-=n;
                }
                if(!ok)break;
                uint8_t go=0x47;
                int64_t t=now(),last=t;
                int chunks=0;
                if(!raw_write(&go,1)){ok=false;break;}
                int groups=ack?count:1;
                for(int k=0;k<groups && ok;k++){
                    for(int left=ack?block:block*count;left>0;){
                        int n=recv(fd,buffer,left>8192?8192:left,0);
                        if(n<=0){ok=false;break;}
                        left-=n;chunks++;
                    }
                    last=now();
                    uint8_t reply=0x41;
                    if(ok && !raw_write(&reply,1))ok=false;
                }
                if(ok && ax_online){
                    ax900_link_status_t after;
                    ax900_get_link_status(&after);
                    ax900_get_metrics(&post);
#define PROBE_DELTA(k) ((unsigned)(post.value[k]-pre.value[k]))
                    LOG("AXPERF empty=%u full=%u malformed=%u txdrop=%u rxpeak=%u poolpeak=%u",
                        PROBE_DELTA(AX900_RX_POOL_EMPTY),PROBE_DELTA(AX900_RX_QUEUE_FULL),PROBE_DELTA(AX900_RX_MALFORMED),
                        PROBE_DELTA(AX900_TX_POOL_EMPTY)+PROBE_DELTA(AX900_TX_QUEUE_FULL)+PROBE_DELTA(AX900_TX_USB_FAILED),
                        (unsigned)post.value[AX900_RX_QUEUE_PEAK],(unsigned)post.value[AX900_POOL_PEAK]);
#undef PROBE_DELTA
                    ok=ax_valid(&after) && after.connection_id==link.connection_id;
                    LOG("NETCHECK AX900 MHz=%u rx=%u dropped=%u stable=%d",after.connected_frequency,
                        (unsigned)(after.rx_packets-link.rx_packets),(unsigned)(after.rx_dropped-link.rx_dropped),ok);
                }
                if(ok)LOG("NETCHECK phase=%d mode=%s bytes=%d us=%lld Mbps=%.3f %s=%d recv=%d",
                    phase+1,ack?"ack":"continuous",block*count,(long long)(last-t),
                    block*count*8.0/(last-t),ax_online?"MHz":"RSSI",ax_online?(int)link.connected_frequency:(int)ap.rssi,chunks);
            }
            close(fd);
            LOG("NETCHECK %s",ok?"complete":"incomplete");
        }else LOG("NETCHECK could not connect");
    }
}
