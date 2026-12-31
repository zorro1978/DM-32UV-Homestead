// SPDX-License-Identifier: GPL-3.0-or-later
// PC-provisioned local fences. No RF, no codeplug/settings/key writes.
// All coordinates quantized to the GPS receiver's 1e-5 degree resolution.
#include "pcgeo.h"
#include "flash.h"
#include "mini.h"
static const uint8_t magic[8]={'H','O','M','G','F','0','0','1'};
static uint8_t active[PG_RECORD];
static uint8_t loaded,slot=255,ready,paused,last_zone=255,last_arrived;
static uint8_t side[PG_ZONES],candidate[PG_ZONES],streak[PG_ZONES],visible[PG_ZONES],pending;
static uint32_t seen_seq,elapsed=6000;
static uint16_t wait_ms[PG_ZONES];
static int16_t s16(const uint8_t *p){return (int16_t)((uint16_t)p[0]|(uint16_t)p[1]<<8);}
static uint16_t u16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)p[1]<<8;}
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void p16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void p32(uint8_t *p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static int valid_id(uint32_t v){return v>0&&v<=0xffffffu;}
static uint32_t crc_add(uint32_t c,const uint8_t *p,uint32_t n){while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}return c;}
uint32_t pg_crc(const uint8_t *p,uint32_t n){return ~crc_add(~0u,p,n);}
static uint32_t record_crc(const uint8_t *p,int n){return ~crc_add(crc_add(~0u,p,20),p+PG_HEAD,(uint32_t)n);}
typedef struct {int32_t x,y;} pt;
static pt vertex(const uint8_t *z,int i){const uint8_t *p=z+24+4*i;return (pt){s16(p+2),s16(p)};}
static int64_t cross(pt a,pt b,pt c){return (int64_t)(b.x-a.x)*(c.y-a.y)-(int64_t)(b.y-a.y)*(c.x-a.x);}
static int between(int32_t a,int32_t b,int32_t c){return (a<=c&&c<=b)||(b<=c&&c<=a);}
static int on(pt a,pt b,pt c){return !cross(a,b,c)&&between(a.x,b.x,c.x)&&between(a.y,b.y,c.y);}
static int sign(int64_t x){return (x>0)-(x<0);}
static int intersect(pt a,pt b,pt c,pt d){
 if(sign(cross(a,b,c))*sign(cross(a,b,d))<0&&sign(cross(c,d,a))*sign(cross(c,d,b))<0)return 1;
 return on(a,b,c)||on(a,b,d)||on(c,d,a)||on(c,d,b);
}
static int val_zone(const uint8_t *z){
 int n=z[12];int32_t la=(int32_t)u32(z+16),lo=(int32_t)u32(z+20);
 if(n<3||n>PG_POINTS||z[13]<5||z[13]>100||z[14]>2||z[15]||la<-8500000||la>8500000||lo<-18000000||lo>18000000)return 0;
 int ended=0,chars=0;for(int i=0;i<12;i++){int c=z[i];if(!c){ended=1;continue;}if(ended||c<32||c>126)return 0;if(c!=' ')chars++;}
 if(!chars)return 0;
 int64_t area=0;
 for(int i=0;i<n;i++){
  pt a=vertex(z,i),b=vertex(z,(i+1)%n),c=vertex(z,(i+2)%n);
  if(a.x==b.x&&a.y==b.y)return 0;
  if(la+a.y<-8500000||la+a.y>8500000||lo+a.x<-18000000||lo+a.x>18000000)return 0;
  if(!cross(a,b,c)&&(int64_t)(a.x-b.x)*(c.x-b.x)+(int64_t)(a.y-b.y)*(c.y-b.y)>0)return 0;
  area+=(int64_t)a.x*b.y-(int64_t)b.x*a.y;
  for(int j=i+1;j<n;j++)if(j!=i+1&&!(i==0&&j==n-1)&&intersect(a,b,vertex(z,j),vertex(z,(j+1)%n)))return 0;
 }
 return area>10||area<-10;
}
__attribute__((noinline)) int pg_validate(const uint8_t *p,int n){
 if(!p||n<4||n>PG_MAX||p[0]!=1||p[1]>PG_ZONES||p[2]||p[3])return 0;
 int off=4,total=0;
 for(int i=0;i<p[1];i++){
  if(n-off<24)return 0;
  int k=p[off+12];if(k<3||k>PG_POINTS||n-off<24+4*k)return 0;
  total+=k;if(total>PG_POINTS||!val_zone(p+off))return 0;
  off+=24+4*k;
 }
 return off==n;
}
static int cap_ok(void){uint32_t id=flash_id();return (id&255u)==0x18u&&(id>>16)!=0u&&(id>>16)!=255u;}
static uint32_t addr(int i){return i?FLASH_PC_GEO2:FLASH_PC_GEO1;}
static int blank(const uint8_t *p,int n){while(n--)if(*p++!=255)return 0;return 1;}
static int record_valid(const uint8_t *p){
 int n=u16(p+16);
 return !memcmp(p,magic,8)&&u32(p+8)&&valid_id(u32(p+12))&&!u16(p+18)&&n>=4&&n<=PG_MAX&&
        record_crc(p,n)==u32(p+20)&&pg_validate(p+PG_HEAD,n)&&blank(p+PG_HEAD+n,PG_MAX-n);
}
// 0 foreign/read failure, 1 entirely erased, 2 exact valid owned, 3 recognized
// interrupted record. Never erase unknown/foreign bytes or any other address.
static __attribute__((noinline)) int scan(int i,uint8_t *p){
 if(!flash_read(addr(i),p,PG_RECORD))return 0;
 uint8_t tail[64];
 for(uint32_t o=PG_RECORD;o<4096;o+=sizeof tail){
  uint32_t n=4096-o;if(n>sizeof tail)n=sizeof tail;
  if(!flash_read(addr(i)+o,tail,n)||!blank(tail,(int)n))return 0;
 }
 if(blank(p,PG_RECORD))return 1;
 if(record_valid(p))return 2;
 // Only recognize an interrupted record if header identity, size and reserved
 // bytes are already structurally complete. Partial magic or unknown bytes lock it.
 int n=u16(p+16);
 if(!memcmp(p,magic,8)&&u32(p+8)&&valid_id(u32(p+12))&&!u16(p+18)&&n>=4&&n<=PG_MAX&&blank(p+PG_HEAD+n,PG_MAX-n))return 3;
 return 0;
}
static void reset_states(void){
 memset(side,0,sizeof side);memset(candidate,0,sizeof candidate);memset(streak,0,sizeof streak);
 memset(visible,0,sizeof visible);memset(wait_ms,0,sizeof wait_ms);pending=0;elapsed=6000;
}
__attribute__((noinline)) void pg_init(void){
 if(loaded)return;
 loaded=1;last_zone=255;if(!cap_ok()){ready=0;slot=255;reset_states();return;}uint8_t b[PG_RECORD];int a=scan(0,active),c=scan(1,b);ready=(uint8_t)!!(a&&c);
 if(a==2)slot=0;
 if(c==2&&(a!=2||(int32_t)(u32(b+8)-u32(active+8))>0)){memcpy(active,b,PG_RECORD);slot=1;}
 if(a==2&&c==2&&u32(active+8)==u32(b+8)&&memcmp(active,b,PG_RECORD)){ready=0;slot=255;}
 if(slot==255)memset(active,0,sizeof active);
 reset_states();
}
uint32_t pg_owner(void){pg_init();return slot==255?0:u32(active+12);}
uint32_t pg_revision(void){pg_init();return slot==255?0:u32(active+8);}
int pg_count(void){pg_init();return slot==255?0:active[PG_HEAD+1];}
int pg_storage_ready(void){pg_init();return ready;}
static const uint8_t *zone(int i){if(i<0||i>=pg_count())return 0;const uint8_t *p=active+PG_HEAD+4;while(i--)p+=24+4*p[12];return p;}
int pg_name(int i,char name[13]){const uint8_t *p=zone(i);if(!p)return 0;memcpy(name,p,12);name[12]=0;return 1;}
int pg_state(int i){return i>=0&&i<pg_count()?visible[i]:PG_UNKNOWN;}
uint32_t pg_read(uint8_t *out){pg_init();if(slot==255){out[0]=1;out[1]=out[2]=out[3]=0;return 4;}uint32_t n=u16(active+16);memcpy(out,active+PG_HEAD,n);return n;}
int pg_update(uint32_t owner,uint32_t expected,uint32_t crc,const uint8_t *p,int n){
 pg_init();
 if(!valid_id(owner)||!pg_validate(p,n)||pg_crc(p,(uint32_t)n)!=crc)return PG_BAD;
 if(expected!=pg_revision())return PG_STALE;
 if(!ready||!cap_ok())return PG_STORAGE;
 if(slot!=255&&owner==pg_owner()&&n==u16(active+16)&&!memcmp(p,active+PG_HEAD,n))return PG_OK; // no wear
 if(expected==UINT32_MAX)return PG_STORAGE;
 uint8_t b[PG_RECORD];int dest=slot==0?1:0;
 // Re-check physical inactive storage immediately before any erase.
 if(!scan(dest,b)){ready=0;return PG_STORAGE;}
 memset(b,255,sizeof b);memcpy(b,magic,8);p32(b+8,expected+1);p32(b+12,owner);p16(b+16,(uint16_t)n);p16(b+18,0);memcpy(b+PG_HEAD,p,(uint32_t)n);p32(b+20,record_crc(b,n));
 if(!flash_save(addr(dest),b,PG_RECORD)){ready=0;return PG_VERIFY;}
 // Read back exactly, without disturbing old in-memory config if verification fails.
 uint8_t verify[64];for(uint32_t o=0;o<PG_RECORD;o+=sizeof verify){uint32_t k=PG_RECORD-o;if(k>sizeof verify)k=sizeof verify;
  if(!flash_read(addr(dest)+o,verify,k)||memcmp(b+o,verify,k)){ready=0;return PG_VERIFY;}}
 memcpy(active,b,PG_RECORD);slot=(uint8_t)dest;paused=0;last_zone=255;reset_states();return PG_OK;
}
void pg_wipe(void){
 pg_init();uint8_t b[PG_RECORD];
 if(cap_ok())for(int i=0;i<2;i++){int s=scan(i,b);if(s==2||s==3)flash_erase(addr(i));}
 memset(active,0,sizeof active);loaded=0;slot=255;ready=0;paused=0;reset_states();
}
static int32_t cos1000(int32_t la){
 int64_t d=(la<0?-la:la)/1000;return (int32_t)(1000*(324000000LL-4*d*d)/(324000000LL+d*d));
}
static pt dm(pt p,int c){return (pt){(int32_t)((int64_t)p.x*111195*c/10000000),(int32_t)((int64_t)p.y*111195/10000)};}
static int near(pt q,pt a,pt b,int margin){
 int64_t dx=b.x-a.x,dy=b.y-a.y,den=dx*dx+dy*dy,dot=(int64_t)(q.x-a.x)*dx+(int64_t)(q.y-a.y)*dy;
 int64_t t=den&&dot>0?(dot>=den?65536:dot*65536/den):0;
 int64_t rx=q.x-(a.x+dx*t/65536),ry=q.y-(a.y+dy*t/65536),r=margin*10;
 return rx*rx+ry*ry<=r*r;
}
static __attribute__((noinline)) int classify(const uint8_t *z,int32_t lat,int32_t lon,int margin){
 int32_t lat0=(int32_t)u32(z+16),lon0=(int32_t)u32(z+20);
 if(lat<-8500000||lat>8500000||lon<-18000000||lon>18000000)return PG_UNKNOWN;
 pt q={lon-lon0,lat-lat0};if(q.x>18000000||q.x<-18000000)return PG_UNKNOWN;
 if(q.x>100000||q.x<-100000||q.y>100000||q.y<-100000)return PG_OUTSIDE;
 int c=cos1000(lat0),inside=0,n=z[12];pt qd=dm(q,c);
 for(int i=0,j=n-1;i<n;j=i++){
  pt a=vertex(z,j),b=vertex(z,i);if(near(qd,dm(a,c),dm(b,c),margin))return PG_EDGE;
  if((a.y>q.y)!=(b.y>q.y)){int64_t cr=cross(a,b,q);if((cr>0)==(b.y>a.y))inside=!inside;}
 }
 return inside?PG_INSIDE:PG_OUTSIDE;
}
void pg_pause(int v){paused=(uint8_t)!!v;reset_states();}
int pg_paused(void){return paused;}
void pg_tick(uint32_t dt,uint32_t seq,int good,int32_t lat,int32_t lon,int error_m,uint32_t owner){
 pg_init();if(!pg_count()||paused||owner!=pg_owner()||!good||dt>5000){reset_states();seen_seq=seq;return;}
 elapsed=dt>=6000||elapsed>=6000-dt?6000:elapsed+dt;
 for(int i=0;i<PG_ZONES;i++)if(pending&(1u<<i)){uint32_t t=wait_ms[i]+dt;if(t>=10000)pending&=(uint8_t)~(1u<<i);else wait_ms[i]=(uint16_t)t;}
 if(seq==seen_seq){if(elapsed>=5000)reset_states();return;}
 // A queued burst does not count as multiple distinct, spaced GPS samples.
 if(elapsed<700)return;
 seen_seq=seq;
 if(elapsed>=5000)reset_states();
 elapsed=0;
 for(int i=0;i<pg_count();i++){
  const uint8_t *z=zone(i);int margin=z[13];if(error_m<=0)error_m=15;if(error_m>margin)margin=error_m;if(margin>100)margin=100;
  int s=classify(z,lat,lon,margin);visible[i]=(uint8_t)(s==PG_EDGE?PG_EDGE:PG_UNKNOWN);
  if(s==PG_UNKNOWN){side[i]=streak[i]=candidate[i]=0;pending&=(uint8_t)~(1u<<i);continue;}
  if(s==PG_EDGE){streak[i]=0;candidate[i]=0;pending&=(uint8_t)~(1u<<i);continue;}
  if(candidate[i]!=s){candidate[i]=(uint8_t)s;streak[i]=1;pending&=(uint8_t)~(1u<<i);continue;}
  if(streak[i]<3)streak[i]++;
  if(streak[i]<3)continue;
  visible[i]=(uint8_t)s;
  if(side[i]&&side[i]!=s&&(z[14]==2||(z[14]==0&&s==PG_INSIDE)||(z[14]==1&&s==PG_OUTSIDE))){pending|=(uint8_t)(1u<<i);wait_ms[i]=0;last_zone=(uint8_t)i;last_arrived=(uint8_t)(s==PG_INSIDE);}
  side[i]=(uint8_t)s;
 }
}
int pg_last(int *i,int *arrived){if(last_zone>=pg_count())return 0;*i=last_zone;*arrived=last_arrived;return 1;}
int pg_take(int *i,int *arrived){for(int j=0;j<pg_count();j++)if(pending&(1u<<j)){pending&=(uint8_t)~(1u<<j);*i=j;*arrived=side[j]==PG_INSIDE;return 1;}return 0;}
#ifdef PCGEO_TEST
void pg_test_reboot(void){loaded=0;slot=255;ready=paused=0;seen_seq=0;reset_states();memset(active,0,sizeof active);}
int pg_test_classify(const uint8_t *z,int32_t lat,int32_t lon,int margin){return classify(z,lat,lon,margin);}
#endif
