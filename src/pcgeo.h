// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#define PG_ZONES 4
#define PG_POINTS 64
#define PG_MAX (4+PG_ZONES*24+PG_POINTS*4)
#define PG_HEAD 24
#define PG_RECORD (PG_HEAD+PG_MAX)
enum { PG_UNKNOWN, PG_INSIDE, PG_OUTSIDE, PG_EDGE };
enum { PG_OK=1, PG_BAD=0, PG_BUSY=2, PG_STORAGE=3, PG_STALE=4, PG_VERIFY=5 };
uint32_t pg_crc(const uint8_t *p, uint32_t n);
int pg_validate(const uint8_t *p,int n);
void pg_init(void);
int pg_count(void);
int pg_name(int i,char name[13]);
int pg_state(int i);
int pg_storage_ready(void);
uint32_t pg_owner(void);
uint32_t pg_revision(void);
uint32_t pg_read(uint8_t *out);
int pg_update(uint32_t owner,uint32_t expected,uint32_t crc,const uint8_t *p,int n);
void pg_wipe(void);
void pg_tick(uint32_t dt,uint32_t fix_seq,int good,int32_t lat,int32_t lon,int error_m,uint32_t owner);
int pg_take(int *zone,int *arrived);
int pg_last(int *zone,int *arrived);
void pg_pause(int pause);
int pg_paused(void);
#ifdef PCGEO_TEST
void pg_test_reboot(void);
int pg_test_classify(const uint8_t *z,int32_t lat,int32_t lon,int margin);
#endif
