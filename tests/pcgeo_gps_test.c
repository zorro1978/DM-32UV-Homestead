#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "gps.h"
static void nmea(const char *s){uint8_t chk=0;gps_byte('$');for(const char *p=s;*p;p++){chk^=(uint8_t)*p;gps_byte(*p);}char end[8];snprintf(end,sizeof end,"*%02X\r\n",chk);for(char *p=end;*p;p++)gps_byte(*p);}
int main(void){
 gps_check_enable(0); // isolate the new strict coordinate and raw-fix gate; legacy Truth Check tested elsewhere
 nmea("GNGGA,083015.00,4042.7680,N,07400.3600,W,1,11,0.9,184.0,M,,,,");
 nmea("GNRMC,083015.00,A,4042.7680,N,07400.3600,W,0.0,0.0,061226,,,A");
 assert(gps_zone_good()&&gps_zone_seq==1);
 gps_tick(1000);nmea("GNRMC,083016.00,A,4042.7680,N,07400.3600,W,0.0,0.0,061226,,,A");
 assert(gps_zone_good()&&gps_zone_seq==2);
 gps_tick(1000);nmea("GNRMC,083017.00,A,4042.7680,X,07400.3600,W,0.0,0.0,061226,,,A");
 assert(!gps_zone_good()&&gps_zone_seq==2);
 // Loss cannot turn a retained historical fix into a usable one.
 gps_tick(6000);assert(!gps_zone_good());
 nmea("GNRMC,083025.00,V,,,,,,,061226,,,N");
 assert(!gps_zone_good()&&gps_zone_seq==2);
 nmea("GNRMC,083026.00,A,4042.7680,N,07400.3600,W,0.0,0.0,061226,,,A");
 assert(gps_zone_good()&&gps_zone_seq==3);
 gps_check_power(0);assert(!gps_zone_good());
 puts("New RMC sequence, strict hemisphere, missing/stale fix and GPS power gating PASS");
}
