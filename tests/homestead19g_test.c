// SPDX-License-Identifier: GPL-3.0-or-later
// Command Center position cache: synthetic data, never sends RF.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "farm.h"
#include "settings.h"
#include "rf.h"
#include "gps.h"

saved_t saved;
rf_status_t rf;
gps_t gps;
uint32_t board_ticks(void) { return 20000; }
uint32_t settings_seq(void) { return 9; }
void settings_dirty(void) {}
static uint8_t fake_flash[4096];
int flash_read(uint32_t addr, void *buf, uint32_t n) { (void)addr; memcpy(buf, fake_flash, n < sizeof fake_flash ? n : sizeof fake_flash); return 1; }
int flash_save(uint32_t addr, const void *buf, uint32_t n) { (void)addr; memcpy(fake_flash, buf, n < sizeof fake_flash ? n : sizeof fake_flash); return 1; }
static int count, failed;
#define CHECK(x) do { count++; if (!(x)) { failed++; fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); } } while (0)

int main(void) {
    const int32_t lat = 4100000, lon = -8800000;
    int32_t a=lat,b=lon;
    farm_cmd_pos_t pos;
    memset(fake_flash,255,sizeof fake_flash);
    farm_cov_init();
    farm_bc_clear();
    farm_fixed_pos_set(0);
    CHECK(farm_cmd_origin(0,&a,&b)==FARM_CMD_NO_ORIGIN);
    CHECK(farm_cmd_origin(1,&a,&b)==FARM_CMD_GPS_ORIGIN);
    CHECK(!farm_cmd_position(0,1,a,b,1000,&pos) && pos.metres==FARM_CMD_DIST_UNKNOWN);
    CHECK(!farm_cmd_position(-1,1,a,b,1000,&pos));
    CHECK(!farm_cmd_position(FARM_FLEET_N,1,a,b,1000,&pos));
    farm_wp_set(0,lat,lon);
    CHECK(farm_cmd_origin(0,&a,&b)==FARM_CMD_NO_ORIGIN);
    farm_fixed_pos_set(1);
    a=10;b=20;
    CHECK(farm_cmd_origin(0,&a,&b)==FARM_CMD_HOME_ORIGIN && a==lat && b==lon);
    a=lat+100;b=lon;
    CHECK(farm_cmd_origin(1,&a,&b)==FARM_CMD_GPS_ORIGIN && a==lat+100);
    a=9000001;b=0;
    CHECK(farm_cmd_origin(1,&a,&b)==FARM_CMD_HOME_ORIGIN && a==lat && b==lon);
    farm_bc_record(farm_fleet_slot_id(0),9000001,lon,-80,100);
    CHECK(!farm_cmd_position(0,1,lat,lon,1000,&pos));
    for (int i=0;i<FARM_FLEET_N;i++) farm_bc_record(farm_fleet_slot_id(i),lat+1000*(i+1),lon,-80,100+i);
    for (int i=0;i<9;i++) farm_bc_record(100+i,lat+1000,lon,-80,500+i);
    for (int i=0;i<FARM_FLEET_N;i++) {
        CHECK(farm_cmd_position(i,1,lat,lon,1000,&pos) && pos.age_ms==900u-(uint32_t)i);
        CHECK(pos.metres>1000u*(i+1) && pos.metres<1200u*(i+1));
    }
    CHECK(farm_cmd_position(0,0,lat,lon,1000,&pos) && pos.metres==FARM_CMD_DIST_UNKNOWN);
    CHECK(farm_cmd_position(0,1,lat,lon,1000,&pos));
    uint32_t first=pos.metres;
    farm_bc_record(farm_fleet_slot_id(0),lat+1000,lon,-80,1010);
    CHECK(farm_cmd_position(0,1,lat,lon,1100,&pos) && pos.metres==first && pos.age_ms==90);
    farm_bc_record(farm_fleet_slot_id(0),lat+1009,lon,-80,1110);
    CHECK(farm_cmd_position(0,1,lat,lon,1200,&pos) && pos.metres>first && pos.age_ms==90);
    CHECK(farm_cmd_position(0,1,lat+1009,lon,1200,&pos) && pos.metres==0);
    farm_bc_record(farm_fleet_slot_id(0),lat+1009,lon,-80,UINT32_MAX-999u);
    CHECK(farm_cmd_position(0,1,lat,lon,1000,&pos) && pos.age_ms==2000);
    farm_bc_clear();
    CHECK(!farm_cmd_position(0,1,lat,lon,1000,&pos));
    printf("homestead19g position cache: %d checks, %d failed\n",count,failed);
    return failed!=0;
}
