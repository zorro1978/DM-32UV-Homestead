#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <assert.h>
#include "pcgeo.h"
#include "flash.h"
static uint8_t flash[8192];static int fail,wn,en,readfail,cut=-1;static uint32_t chip=0xef4018;
uint32_t flash_id(void){return chip;}
static int offset(uint32_t a,uint32_t n){assert(a>=FLASH_PC_GEO1&&a<=FLASH_PC_GEO2+4096&&n<=FLASH_PC_GEO2+4096-a);return a-FLASH_PC_GEO1;}
int flash_read(uint32_t a,void *p,uint32_t n){int o=offset(a,n);if(readfail)return 0;memcpy(p,flash+o,n);return 1;}
int flash_save(uint32_t a,const void *p,uint32_t n){int o=offset(a,n);assert((o==0||o==4096)&&n<=4096);wn++;memset(flash+o,255,4096);if(cut>=0){uint32_t k=(uint32_t)cut;if(k>n)k=n;memcpy(flash+o,p,k);return 0;}if(fail){memcpy(flash+o,p,fail==1?25:n);if(fail==2)flash[o+n-1]^=1;return 0;}memcpy(flash+o,p,n);return 1;}
int flash_erase(uint32_t a){int o=offset(a,4096);assert(o==0||o==4096);en++;memset(flash+o,255,4096);return 1;}
static void p16(uint8_t *p,int v){p[0]=v;p[1]=v>>8;}
static void p32(uint8_t *p,uint32_t v){for(int i=0;i<4;i++)p[i]=v>>(i*8);}
static int config(uint8_t *b,int shift,int trigger){
 memset(b,0,PG_MAX);b[0]=1;b[1]=1;uint8_t *z=b+4;memcpy(z,"Pasture",7);z[12]=4;z[13]=15;z[14]=trigger;p32(z+16,3500000);p32(z+20,(uint32_t)-10000000);
 int pts[][2]={{-100,-100},{-100,100},{100,100},{100,-100}};
 for(int i=0;i<4;i++){p16(z+24+4*i,pts[i][0]+shift);p16(z+26+4*i,pts[i][1]);}return 44;
}
static void fresh(void){memset(flash,255,sizeof flash);fail=wn=en=readfail=0;cut=-1;chip=0xef4018;pg_test_reboot();}
static int put(uint8_t *p,int n,uint32_t owner,uint32_t exp){return pg_update(owner,exp,pg_crc(p,n),p,n);}
static void tick(int seq,int good,int la,int lo,int err,uint32_t id){pg_tick(1000,(uint32_t)seq,good,3500000+la,-10000000+lo,err,id);}
static void noevent(void){int z,a;assert(!pg_take(&z,&a));}
int main(void){
 uint8_t a[PG_MAX],b[PG_MAX],r[PG_MAX];int n=config(a,0,2),m=config(b,50,2),z,arr;
 assert(pg_crc((uint8_t*)"123456789",9)==0xcbf43926);
 assert(pg_validate(a,n));assert(!pg_validate(a,n-1));assert(!pg_validate(a,n+1));
 assert(pg_test_classify(a+4,3500000,-10000000,15)==PG_INSIDE);
 assert(pg_test_classify(a+4,3500200,-10000000,15)==PG_OUTSIDE);
 assert(pg_test_classify(a+4,3500099,-10000000,15)==PG_EDGE);
 assert(pg_test_classify(a+4,3500000,-9999900,15)==PG_EDGE);
 assert(pg_test_classify(a+4,3500000,17999999,15)==PG_UNKNOWN);
 for(int k=0;k<n;k++){uint8_t c[PG_MAX];memcpy(c,a,n);c[k]^=0xff; // each corruption CRC rejected even if shape remains valid
  fresh();assert(pg_update(123,0,pg_crc(a,n),c,n)==PG_BAD);assert(!wn);}
 fresh();assert(pg_count()==0&&pg_storage_ready()&&pg_revision()==0);assert(put(a,n,123,0)==PG_OK&&wn==1);assert(pg_count()==1&&pg_owner()==123&&pg_revision()==1);
 assert(pg_read(r)==(uint32_t)n&&!memcmp(r,a,n));
 assert(put(a,n,123,1)==PG_OK&&wn==1);assert(put(b,m,123,0)==PG_STALE&&wn==1);
 pg_test_reboot();assert(pg_count()==1&&pg_revision()==1&&pg_read(r)==(uint32_t)n&&!memcmp(r,a,n));
 assert(put(b,m,123,1)==PG_OK&&wn==2);pg_test_reboot();assert(pg_revision()==2&&pg_read(r)==(uint32_t)m&&!memcmp(r,b,m));
 // Corrupt the newer record's header; CRC covers identity and revision.
 flash[4096+12]^=1;pg_test_reboot();assert(pg_owner()==123&&pg_revision()==1);
 fresh();assert(put(a,n,123,0)==PG_OK);fail=1;assert(put(b,m,123,1)==PG_VERIFY);assert(pg_revision()==1);fail=0;pg_test_reboot();assert(pg_revision()==1&&pg_count()==1);assert(put(b,m,123,1)==PG_OK);
 // Power cut after every possible written byte: on reboot only the exact
 // old record or fully committed new record can become active, never a mix.
 for(int k=0;k<=PG_RECORD;k++){
  fresh();assert(put(a,n,123,0)==PG_OK);cut=k;assert(put(b,m,123,1)==PG_VERIFY);cut=-1;
  pg_test_reboot();uint32_t rev=pg_revision();assert(rev==1||rev==2);assert(pg_owner()==123);
  assert(pg_read(r)==(uint32_t)(rev==1?n:m)&&!memcmp(r,rev==1?a:b,rev==1?n:m));
 }
 // Unknown data in inactive slot or tail cannot be erased.
 fresh();flash[4096+4095]=0;assert(!pg_storage_ready());assert(put(a,n,123,0)==PG_STORAGE&&wn==0);
 pg_wipe();assert(en==0&&flash[8191]==0);
 fresh();assert(put(a,n,123,0)==PG_OK);flash[4096+1000]=0x12;assert(put(b,m,123,1)==PG_STORAGE&&wn==1);assert(flash[5096]==0x12);pg_wipe();assert(en==1&&flash[5096]==0x12);
 fresh();chip=0xef4017;assert(!pg_storage_ready());assert(put(a,n,123,0)==PG_STORAGE&&wn==0);pg_wipe();assert(en==0);
 fresh();readfail=1;assert(!pg_storage_ready());assert(put(a,n,123,0)==PG_STORAGE&&wn==0);
 fresh();assert(put(a,n,123,0)==PG_OK);for(int i=1;i<=3;i++){tick(i,1,0,0,10,123);noevent();}
 assert(pg_state(0)==PG_INSIDE);
 for(int i=4;i<=6;i++){tick(i,1,100,0,10,123);noevent();}assert(pg_state(0)==PG_EDGE);
 tick(7,1,200,0,10,123);noevent();tick(8,1,200,0,10,123);noevent();tick(9,1,200,0,10,123);assert(pg_take(&z,&arr)&&z==0&&!arr);noevent();
 for(int i=10;i<=12;i++)tick(i,1,0,0,10,123);
 assert(pg_take(&z,&arr)&&arr);noevent();
 // GPS loss, reconnect, identity change, pause, and repeated same fix never imply crossing.
 tick(13,0,0,0,10,123);assert(pg_state(0)==PG_UNKNOWN);for(int i=14;i<=16;i++){tick(i,1,200,0,10,123);noevent();}
 for(int i=0;i<7;i++)tick(16,1,0,0,10,123);assert(pg_state(0)==PG_UNKNOWN);noevent();
 for(int i=17;i<=19;i++){tick(i,1,0,0,10,999);noevent();}assert(pg_state(0)==PG_UNKNOWN);
 pg_pause(1);for(int i=20;i<=22;i++)tick(i,1,200,0,10,123);assert(pg_state(0)==PG_UNKNOWN);pg_pause(0);
 for(int i=23;i<=25;i++){tick(i,1,0,0,10,123);noevent();}
 // Alert expires while radio is busy (not consumed).
 for(int i=26;i<=28;i++)tick(i,1,200,0,10,123);
 for(int i=29;i<=40;i++)tick(i,1,200,0,10,123);noevent();assert(pg_last(&z,&arr)&&z==0&&!arr);
 // Explicit empty set is a valid persisted replacement.
 uint8_t empty[]={1,0,0,0};assert(put(empty,4,123,1)==PG_OK);assert(pg_count()==0);pg_test_reboot();assert(pg_count()==0&&pg_revision()==2);
 pg_wipe();assert(pg_count()==0&&pg_revision()==0&&en==2);
 // Thousands of malformed input lengths and random bytes: no out-of-bounds or writes.
 uint32_t rng=0x98ad;fresh();for(int i=0;i<20000;i++){for(int j=0;j<PG_MAX;j++){rng=rng*1664525u+1013904223u;r[j]=(uint8_t)(rng>>24);}pg_validate(r,(int)(rng%(PG_MAX+4)));assert(wn==0);}
 puts("PC geofence: geometry, CRC, transactional save, foreign flash protection, fix/debounce, wipe and 20,000 malformed inputs and 381 simulated interrupted writes PASS");return 0;
}
