// Actual USB extension, mock transport, simulated flash, host-generated payload.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "pcgeo.h"
#include "flash.h"
static uint8_t store[8192],pc_reply_buf[1040],response[1040];static int rn,wr,mode,flags=1,emcon,stunned;
static uint32_t own=100002;
enum {PORT_PC=0};
static struct{int mode,am,battery;}rv={1,0,90};
uint32_t flash_id(void){return 0xef4018;}
static unsigned off(uint32_t a,uint32_t n){assert(a>=FLASH_PC_GEO1&&a+n<=FLASH_PC_GEO2+4096);return a-FLASH_PC_GEO1;}
int flash_read(uint32_t a,void *b,uint32_t n){memcpy(b,store+off(a,n),n);return 1;}
int flash_save(uint32_t a,const void *b,uint32_t n){unsigned o=off(a,n);assert((o==0||o==4096)&&n<=4096);wr++;memset(store+o,255,4096);memcpy(store+o,b,n);return 1;}
int flash_erase(uint32_t a){memset(store+off(a,4096),255,4096);return 1;}
static int port_mode(void){return mode;}static int hd_flags(void){return flags;}
static uint32_t radio_dmr_id_now(void){return own;}
static int farm_emcon_is_on(void){return emcon;}static int farm_sec_is_stunned(void){return stunned;}
static uint32_t hd_get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void hd_put32(uint8_t *p,uint32_t v){for(int i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static void reply(uint8_t cmd,const uint8_t *p,int n){assert(cmd=='q'||cmd=='j');assert(n>=0&&n<=1040);rn=n;memcpy(response,p,n);}
#include "pcgeo_usb.inc"
int main(void){
 memset(store,255,sizeof store);uint8_t p[400],b[400];FILE *f=fopen("tests/pcgeo-wire-packet.bin","rb");assert(f);int n=(int)fread(p,1,sizeof p,f);fclose(f);assert(n>16&&n<=368);assert(hd_get32(p)==own);
 assert(pg_dispatch('q',0,0)&&rn==28&&!memcmp(response,"HGF1",4));assert(hd_get32(response+4)==own&&hd_get32(response+12)==0);assert(pg_crc(response,rn-4)==hd_get32(response+rn-4));
 for(int i=0;i<n;i++){memcpy(b,p,n);b[i]^=1;assert(pg_dispatch('j',b,n)&&response[0]==PG_BAD&&wr==0);}
 for(int i=0;i<n;i++){assert(pg_dispatch('j',p,i)&&response[0]==PG_BAD&&wr==0);}
 mode=2;assert(pg_dispatch('j',p,n)&&response[0]==PG_BAD&&wr==0);mode=0;
 own=100003;assert(pg_dispatch('j',p,n)&&response[0]==PG_BAD&&wr==0);own=100002;
 flags=3;assert(pg_dispatch('j',p,n)&&response[0]==PG_BUSY&&wr==0);flags=1;
 rv.battery=19;assert(pg_dispatch('j',p,n)&&response[0]==PG_BUSY&&wr==0);rv.battery=255;assert(pg_dispatch('j',p,n)&&response[0]==PG_BUSY&&wr==0);rv.battery=90;
 emcon=1;assert(pg_dispatch('j',p,n)&&response[0]==PG_BUSY&&wr==0);emcon=0;
 stunned=1;assert(pg_dispatch('j',p,n)&&response[0]==PG_BUSY&&wr==0);stunned=0;
 assert(pg_dispatch('j',p,n)&&response[0]==PG_OK&&wr==1&&hd_get32(response+1)==1);
 assert(pg_dispatch('q',0,0)&&rn==24+n-12&&pg_crc(response,rn-4)==hd_get32(response+rn-4));
 assert(hd_get32(response+8)==own&&hd_get32(response+12)==1&&!memcmp(response+20,p+8,n-12));
 assert(pg_dispatch('j',p,n)&&response[0]==PG_STALE&&wr==1);
 hd_put32(p+4,1);hd_put32(p+n-4,pg_crc(p,n-4));assert(pg_dispatch('j',p,n)&&response[0]==PG_OK&&wr==1);
 pg_test_reboot();assert(pg_dispatch('q',0,0)&&hd_get32(response+12)==1&&!memcmp(response+20,p+8,n-12));
 puts("Exact firmware USB handler accepts JS-produced packet, rejects all byte corruptions, lengths, identity, activity, battery and stale generation; persisted byte-perfect readback PASS");
}
