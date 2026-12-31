#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "port.h"
#include "radio.h"
#include "ui.h"
#include "dmr.h"
#include "contacts.h"
#include "farm.h"
radio_view_t rv; int dmr_nmsg; dmr_msg_t dmr_msgs[DMR_NMSG]; uint32_t dmr_msg_seq,dmr_pos_seq;
uint32_t farm_fleet_slot_id(int i){static const uint32_t ids[FARM_FLEET_N]={101,102,103,104,105};return (i>=0&&i<FARM_FLEET_N)?ids[i]:0;}
static farm_nbr_t nb[FARM_FLEET_N];static dmr_pos_t pos={102,123456,-123456};static int mode,ready=1,monitor,txcalls,txret=1,ctcount=255,test_emcon,test_stun;
int farm_emcon_is_on(void){return test_emcon;} int farm_sec_is_stunned(void){return test_stun;}
static uint32_t txhz=438000000,now=90000;static char sent[60];static uint32_t to;static int group;
static uint8_t pc_reply_buf[1040];static uint8_t out[1030];static int outn;static uint8_t outcmd;
static void reply(uint8_t cmd,const uint8_t *p,int n){if(n>1030||n<0)abort();outcmd=cmd;outn=n;memcpy(out,p,n);}
int port_mode(void){return mode;} int radio_call_ready(void){return ready;} int radio_monitoring(void){return monitor;}
uint32_t radio_dmr_id_now(void){return 101;} uint32_t radio_tx_hz(void){return txhz;} uint32_t radio_quick_tg(void){return 100;} int radio_dst_group(void){return 1;} uint32_t radio_farm_ms(void){return now;}
int radio_text_send_to(const char *t,uint32_t d,int g){txcalls++;to=d;group=g;strcpy(sent,t);if(txret)dmr_msg_seq++;return txret;}
int contacts_count(void){return ctcount;} int contacts_get(int i,contact_t *c){if(i<0||i>=ctcount)return 0;memset(c,0,sizeof *c);c->id=1+i;c->priv=i&1;strcpy(c->name,"Contact");return 1;}
const farm_nbr_t *farm_nbr_entry(int i){return i>=0&&i<FARM_FLEET_N?&nb[i]:0;}
const dmr_pos_t *dmr_pos_of(uint32_t id){return id==pos.id?&pos:0;}
#include "dispatch.inc"
static int checks,fail;
#define CK(x,m) do{checks++;if(!(x)){printf("FAIL %s\n",m);fail++;}}while(0)
static void cmd(char c,const uint8_t*p,int n){outn=-1;CK(hd_dispatch(c,p,n)==1,"command handled");CK(outcmd==c&&outn>=0,"reply matched");}
static void reject(char c,const uint8_t*p,int n){int old=txcalls;cmd(c,p,n);CK(outn==1&&out[0]==0&&txcalls==old,"refusal, no transmission");}
int main(void){
 rv.hz=438000000;rv.ts=1;rv.cc=8;rv.mode=1;rv.battery=81;
 CK(!hd_dispatch('T',0,0),"legacy command delegated");
 cmd('s',0,0);CK(outn==40&&!memcmp(out,"HDB1",4)&&hd_get32(out+4)==101&&hd_get32(out+16)==100&&out[35]==1,"extended status");
 reject('s',(uint8_t[]){0},1);mode=PORT_KISS;for(const char *c="smabt";*c;c++)reject(*c,0,0);mode=PORT_PC;
 dmr_nmsg=32;dmr_msg_seq=500;
 for(int i=0;i<dmr_nmsg;i++){dmr_msgs[i].src=100+i;dmr_msgs[i].dst=200+i;dmr_msgs[i].mine=1;dmr_msgs[i].group=i&1;dmr_msgs[i].st=DMR_ST_SENT;dmr_msgs[i].at=123;memset(dmr_msgs[i].text,'X',63);}
 for(int f=0;f<=32;f++){uint8_t i=f;cmd('m',&i,1);int count=32-f;if(count>10)count=10;CK(outn==8+80*count&&out[4]==32&&out[5]==f&&out[6]==count&&hd_get32(out)==500,"message page");if(count)CK(hd_get32(out+8)==131u-f&&out[8+11]==DMR_ST_SENT&&out[8+12]==123&&out[8+79]==0,"message metadata");}
 reject('m',(uint8_t[]){33},1);reject('m',0,0);dmr_nmsg=-1;reject('m',(uint8_t[]){0},1);dmr_nmsg=0;
 for(int f=0;f<=255;f++){uint8_t i=f;cmd('a',&i,1);int count=255-f;if(count>25)count=25;CK(outn==4+20*count&&out[0]==255&&out[1]==f&&out[2]==count,"contact page");if(count)CK(hd_get32(out+4)==(uint32_t)f+1&&out[8]==!(f&1),"contact fields");}
 ctcount=1;reject('a',(uint8_t[]){2},1);
 nb[1].id=102;nb[1].flags=5;nb[1].rssi_dbm=-83;nb[1].batt_pct=65;nb[1].last_seen_ms=80000;
 cmd('b',0,0);CK(outn==124&&out[0]==5&&out[8]==16&&out[9]==81,"fleet self");CK(out[32]==5&&out[33]==65&&(int8_t)out[34]==-83&&out[35]==1&&hd_get32(out+36)==10000&&hd_get32(out+40)==123456,"fleet telemetry & shared position");CK(out[57]==255&&hd_get32(out+60)==UINT32_MAX,"unknown telemetry not fabricated");
 uint8_t t[70]={0};hd_put32(t,102);hd_put32(t+4,rv.hz);hd_put32(t+8,txhz);hd_put32(t+12,101);t[16]=0;t[17]=1;t[18]=8;memcpy(t+19,"Hello",5);
 cmd('t',t,24);CK(outn==5&&out[0]==1&&txcalls==1&&to==102&&!group&&!strcmp(sent,"Hello"),"direct text submitted");
 t[16]=1;cmd('t',t,24);CK(outn==5&&out[0]==1&&txcalls==2&&group,"group text submitted");
 txret=0;cmd('t',t,24);CK(outn==5&&out[0]==0&&txcalls==3,"radio refusal");
 txret=1;for(int len=0;len<20;len++)reject('t',t,len);reject('t',t,70);
 t[16]=2;reject('t',t,24);t[16]=1;t[17]=2;reject('t',t,24);t[17]=1;t[18]=7;reject('t',t,24);t[18]=8;
 hd_put32(t,0);reject('t',t,24);hd_put32(t,0x1000000);reject('t',t,24);hd_put32(t,102);
 hd_put32(t+4,rv.hz+1);reject('t',t,24);hd_put32(t+4,rv.hz);
 hd_put32(t+12,100);reject('t',t,24);hd_put32(t+12,101);hd_put32(t+8,txhz+1);reject('t',t,24);hd_put32(t+8,txhz);
 rv.rx=1;reject('t',t,24);rv.rx=0;rv.tx=1;reject('t',t,24);rv.tx=0;rv.scan=1;reject('t',t,24);rv.scan=0;monitor=1;reject('t',t,24);monitor=0;ready=0;reject('t',t,24);ready=1;rv.mode=0;reject('t',t,24);rv.mode=1;rv.am=1;reject('t',t,24);rv.am=0;
 memcpy(t+19,"#WXC ",5);reject('t',t,24);memcpy(t+19,"#wxc ",5);reject('t',t,24);memset(t+19,' ',5);reject('t',t,24);t[19]=0;reject('t',t,24);t[19]=128;reject('t',t,24);
 memset(t+19,'A',50);cmd('t',t,69);CK(outn==5&&out[0]&&strlen(sent)==50,"maximum text");
 // Exhaustive length/byte mutation of bounded input, RF stub counts only accepted validated requests.
 for(int i=0;i<50;i++){t[19+i]=0;reject('t',t,69);t[19+i]='A';}
  // EMCON and Stunned must refuse USB 't' directed send with zero TX
 {
  uint8_t tp[24]={0}; hd_put32(tp,102); hd_put32(tp+4,438000000); hd_put32(tp+8,438000000); hd_put32(tp+12,101);
  tp[16]=0; tp[17]=1; tp[18]=8; tp[19]='o'; tp[20]='k';
  test_emcon=1; reject('t',tp,21); test_emcon=0;
  test_stun=1;  reject('t',tp,21); test_stun=0;
  cmd('t',tp,21); CK(outn==5&&out[0]==1,"t allowed when idle and not EMCON/stunned");
 }
 printf("%d checks, %d failed\n",checks,fail);return fail?1:0;
}
