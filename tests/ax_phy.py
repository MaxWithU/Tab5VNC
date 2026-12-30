"""Test the actual AX900 mode selector and ME command paths without radio hardware."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

root = Path(__file__).resolve().parents[1]
driver = root / "third_party/ax900/components/ax900"
wifi = (driver / "ax900_wifi.c").read_text()
commands = wifi[wifi.index("static esp_err_t apply_mode("):wifi.index("esp_err_t ax_runtime_init(")]
code = r'''
#include <assert.h>
#include <stdio.h>
#include "ax900_phy.h"
typedef struct {ax_phy_state_t phy;bool supports_5ghz,gone,fault,stopping;} ax900_device_t;
typedef struct {bool allow_dfs;} ax900_radio_config_t;
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_LOGI(...)
#define TRY(x) do{int rc=(x);if(rc)return rc;}while(0)
static void ax900_get_radio_config(ax900_radio_config_t *p){p->allow_dfs=true;}
static unsigned calls,fail_at;
static struct aic_wire_me_config_req sent;
static int command(ax900_device_t *d,int req,int cfm,const void *p,size_t n){
    assert(req==AIC_ME_CONFIG_REQ && cfm==AIC_ME_CONFIG_CFM && n==112);
    memcpy(&sent,p,n);return ++calls==fail_at?-1:0;
}
''' + commands + r'''
static void putle(uint8_t *p,unsigned v){p[0]=v;p[1]=v>>8;}
static const uint8_t mac[6]={2,3,4,5,6,7};
static void scan_checks(void){
    uint8_t p[93]={0};
    putle(p,sizeof p-12);putle(p+4,5745);memcpy(p+28,mac,6);
    p[48]=191;p[49]=12;p[62]=192;p[63]=5;p[64]=1;p[65]=155;
    p[69]=255;p[70]=22;p[71]=35;p[78]=4;
    ax_ap_phy_t a=ax_phy_scan(p,sizeof p,5745,mac);
    assert(a.vht && a.he && a.center==155);
    for(size_t i=0;i<sizeof p;i++)assert(!ax_phy_scan(p,i,5745,mac).vht);
    assert(!ax_phy_scan(p,sizeof p,5765,mac).vht);
    p[28]^=1;assert(!ax_phy_scan(p,sizeof p,5745,mac).vht);p[28]^=1;
    p[78]=0;assert(!ax_phy_scan(p,sizeof p,5745,mac).he);
    p[70]=23;assert(!ax_phy_scan(p,sizeof p,5745,mac).vht);p[70]=22;
    p[64]=0;assert(!ax_phy_scan(p,sizeof p,5745,mac).center);
    uint8_t r[836]={0};r[822]=1;putle(r+824,5745);r[826]=2;putle(r+828,5775);
    for(size_t i=0;i<sizeof r;i++)assert(!ax_phy_width(r,i,5745));
    assert(ax_phy_width(r,sizeof r,5745)==80);
    assert(!ax_phy_width(r,sizeof r,5765));
    r[826]=1;assert(ax_phy_width(r,sizeof r,5745)==40);
    r[826]=0;assert(ax_phy_width(r,sizeof r,5745)==20);
    r[826]=3;assert(!ax_phy_width(r,sizeof r,5745));
    r[826]=2;r[0]=1;assert(!ax_phy_width(r,sizeof r,5745));
}
static void wire_checks(void){
    struct aic_wire_me_config_req me,old={0};
    old.ht.capability=0x963;old.ht.ampdu_parameters=31;old.ht.mcs_rate[0]=255;
    old.ht.mcs_rate[4]=1;old.ht.mcs_rate[10]=150;old.ht.mcs_rate[12]=1;
    old.tx_lifetime=1000;old.ht_supported=1;old.max_bandwidth=1;
    ax_phy_config(&me,AX_PHY_HE80);
    assert(me.he_supported && me.vht_supported && me.ht_supported && me.max_bandwidth==2);
    assert(me.he.mcs.rx_mcs_80==0xfffe && me.he.mcs.tx_mcs_80==0xfffe);
    assert(me.he.mcs.rx_mcs_160==0xffff && me.he.mcs.tx_mcs_80p80==0xffff);
    assert(me.he.phy_capability[0]==6 && me.he.ppe_thresholds[0]==0x38);
    ax_phy_config(&me,AX_PHY_VHT80);
    assert(!me.he_supported && me.vht_supported && me.max_bandwidth==2);
    assert(me.vht.rx_mcs_map==0xfffe && me.vht.tx_mcs_map==0xfffe);
    assert(me.vht.tx_highest==390 && me.vht.rx_highest==390);
    assert(!memcmp(&old.he,&me.he,sizeof me.he));
    ax_phy_config(&me,AX_PHY_HT40);
    assert(!memcmp(&old,&me,sizeof old));
}
int main(void){
    scan_checks();wire_checks();
    const uint32_t compact=(1u<<8)|(1u<<9)|(1u<<23),full=(1u<<15)|(1u<<16)|(1u<<30);
    assert(ax_phy_map(compact)==1 && ax_phy_map(full)==0);
    assert(ax_phy_map(full|compact)==-1 && ax_phy_map(0)==-1);
    ax_phy_state_t valid={.pid=0x8d81,.target=5745,.features=compact,.phy=0x02000000,.ap={true,true,155}};
    ax_phy_state_t s=valid;
    for(unsigned i=0;i<2;i++){
        s.features=i?full:compact;
        for(unsigned m=0;m<3;m++)assert(ax_phy_choose(&s,m,5745,true,false)==m);
        s.features&=~(1u<<(i?30:23));
        assert(ax_phy_choose(&s,AX_PHY_HE80,5745,true,false)==AX_PHY_VHT80);
    }
    s=valid;
    assert(ax_phy_choose(&s,AX_PHY_HE80,5825,true,true)==AX_PHY_HT40);
    assert(ax_phy_choose(&s,AX_PHY_HE80,5745,false,true)==AX_PHY_HT40);
    s.ap.center=58;
    assert(ax_phy_choose(&s,AX_PHY_HE80,5260,true,false)==AX_PHY_HT40);
    assert(ax_phy_choose(&s,AX_PHY_HE80,5260,true,true)==AX_PHY_HE80);
    s=valid;s.pid=0x8d41;assert(ax_phy_choose(&s,AX_PHY_HE80,5745,true,false)==AX_PHY_HT40);
    s=valid;s.phy=0x01000000;assert(ax_phy_choose(&s,AX_PHY_HE80,5745,true,false)==AX_PHY_HT40);
    s=valid;s.ap.he=false;assert(ax_phy_choose(&s,AX_PHY_HE80,5745,true,false)==AX_PHY_VHT80);
    s=valid;s.mode=AX_PHY_HE80;
    ax_phy_result(&s,40,false);ax_phy_result(&s,0,false);assert(!s.blocked && s.narrow==1);
    ax_phy_result(&s,80,false);assert(!s.blocked && s.narrow==0);
    ax_phy_result(&s,40,false);ax_phy_result(&s,20,false);assert(s.blocked);
    assert(ax_phy_choose(&s,AX_PHY_HE80,5745,true,false)==AX_PHY_HT40);
    ax900_device_t d={.phy=valid,.supports_5ghz=true};
    assert(ax_configure_target(&d)==0 && d.phy.mode==TAB5_PHY_LIMIT);
    unsigned before=calls;assert(!ax_configure_target(&d) && calls==before);
    if(TAB5_PHY_LIMIT!=AX_PHY_HT40){
        ax_phy_result(&d.phy,0,true);
        assert(!ax_configure_target(&d) && d.phy.mode==AX_PHY_HT40 && calls==before+1);
        d.phy=valid;fail_at=calls+1;
        assert(!ax_configure_target(&d) && d.phy.blocked && d.phy.mode==AX_PHY_HT40 && calls==fail_at+1);
        d.phy=valid;fail_at=calls+1;d.fault=true;
        assert(ax_configure_target(&d)!=0 && calls==fail_at);
    }else assert(!calls);
    printf("PASS %s: wire format, feature maps, AP, negotiated width, fallback and fault guards\n",ax_phy_name(TAB5_PHY_LIMIT));
}
'''
with TemporaryDirectory() as tmp:
    exe = Path(tmp)/'radio'
    for mode in ('HT40','VHT80','HE80'):
        subprocess.run(['cc','-std=c11','-Wall','-Werror','-O2','-fsanitize=undefined',
                        '-I',driver,'-DTAB5_PHY_LIMIT=AX_PHY_'+mode,'-x','c','-','-o',exe],
                       input=code,text=True,check=True)
        subprocess.run([exe],check=True,timeout=10)
