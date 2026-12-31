// SPDX-License-Identifier: GPL-3.0-or-later
// Fixed local provisioning only. No radio-control, tracking requests, or RF.
#include "pcgeo.h"
static int pg_dispatch(uint8_t cmd,const uint8_t *p,int n){
 if(cmd!='q'&&cmd!='j')return 0;
 uint8_t answer[5]={PG_BAD,0,0,0,0};
 if(port_mode()!=PORT_PC){reply(cmd,answer,5);return 1;}
 uint32_t me=radio_dmr_id_now();
 if(cmd=='q'&&n==0){
  uint8_t *o=pc_reply_buf+5;memset(o,0,20);memcpy(o,"HGF1",4);
  hd_put32(o+4,me);hd_put32(o+8,pg_owner());hd_put32(o+12,pg_revision());
  o[16]=(uint8_t)(pg_storage_ready()|(pg_paused()?2:0));
  uint32_t k=pg_read(o+20);hd_put32(o+20+k,pg_crc(o,20+k));
  reply(cmd,o,(int)(24+k));return 1;
 }
 if(cmd=='j'&&n>=16&&n<=PG_MAX+12){
  if(!me||me!=hd_get32(p)||pg_crc(p,(uint32_t)n-4)!=hd_get32(p+n-4))answer[0]=PG_BAD;
  else if(rv.mode!=1||rv.am||hd_flags()!=1||farm_emcon_is_on()||farm_sec_is_stunned()||rv.battery<20||rv.battery>100)answer[0]=PG_BUSY;
  else answer[0]=(uint8_t)pg_update(me,hd_get32(p+4),pg_crc(p+8,(uint32_t)n-12),p+8,n-12);
  hd_put32(answer+1,pg_revision());
 }
 reply(cmd,answer,5);return 1;
}
