// SPDX-License-Identifier: GPL-3.0-or-later
// Local USB Dispatch extension. PC-link only. No settings/codeplug writes,
// radio control, automatic transmissions, remote location queries or key access.
// The only transmitting command is an explicit plain-text DMR send using the
// already selected channel and existing radio_text_send_to() path.
#include "farm.h"
#include "calllog.h"
#define HD_MSG_PAGE 10
#define HD_CT_PAGE 25
static uint32_t hd_get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static void hd_put32(uint8_t *p,uint32_t v) {
    p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);
}
static uint8_t hd_flags(void) {
    return (uint8_t)((radio_call_ready()?1:0)|(rv.rx?2:0)|(rv.tx?4:0)|(rv.scan?8:0)|(radio_monitoring()?16:0));
}
static int hd_dispatch(uint8_t cmd,const uint8_t *p,int n) {
    if (cmd!='s'&&cmd!='m'&&cmd!='t'&&cmd!='b'&&cmd!='a'&&cmd!='l') return 0;
    if (port_mode()!=PORT_PC) { uint8_t bad=0;reply(cmd,&bad,1);return 1; }
    if(cmd=='s'&&n==0) {
        uint8_t o[40]={0}; memcpy(o,"HDB1",4);
        hd_put32(o+4,radio_dmr_id_now());hd_put32(o+8,rv.hz);hd_put32(o+12,radio_tx_hz());
        hd_put32(o+16,radio_quick_tg());hd_put32(o+20,dmr_msg_seq);
        hd_put32(o+24,dmr_pos_seq);hd_put32(o+28,radio_farm_ms());
        o[32]=(uint8_t)!!radio_dst_group();o[33]=rv.ts;o[34]=rv.cc;o[35]=hd_flags();o[36]=rv.mode;
        reply(cmd,o,sizeof o);return 1;
    }
    if(cmd=='m'&&n==1) {
        int total=dmr_nmsg;
        if(total<0||total>DMR_NMSG||p[0]>total) goto refuse;
        int count=total-p[0];if(count>HD_MSG_PAGE)count=HD_MSG_PAGE;
        uint8_t *o=pc_reply_buf+5;memset(o,0,8+80*HD_MSG_PAGE);
        hd_put32(o,dmr_msg_seq);o[4]=(uint8_t)total;o[5]=p[0];o[6]=(uint8_t)count;
        for(int i=0;i<count;i++){
            const dmr_msg_t *m=&dmr_msgs[total-1-p[0]-i];uint8_t *r=o+8+80*i;
            hd_put32(r,m->src);hd_put32(r+4,m->dst);r[8]=!!m->group;r[9]=!!m->mine;r[10]=!!m->unread;r[11]=m->st;
            r[12]=(uint8_t)m->at;r[13]=(uint8_t)(m->at>>8);memcpy(r+16,m->text,64);
        }
        reply(cmd,o,8+80*count);return 1;
    }
    if(cmd=='l'&&n==1) {
        int total=calllog_count();
        if(total<0||total>CALLLOG_MAX||p[0]>total) goto refuse;
        int count=total-p[0];if(count>CALLLOG_PAGE)count=CALLLOG_PAGE;
        uint8_t *o=pc_reply_buf+5;memset(o,0,16+24*count);
        memcpy(o,"HDL1",4);hd_put32(o+4,calllog_seq());hd_put32(o+8,radio_farm_ms());
        o[12]=(uint8_t)total;o[13]=p[0];o[14]=(uint8_t)count;
        for(int i=0;i<count;i++){
            calllog_entry_t e;if(!calllog_get(p[0]+i,&e))goto refuse;
            uint8_t *r=o+16+24*i;
            hd_put32(r,e.id);hd_put32(r+4,e.src);hd_put32(r+8,e.dst);
            hd_put32(r+12,e.hz);hd_put32(r+16,e.start_ms);
            r[20]=(uint8_t)e.dur_ds;r[21]=(uint8_t)(e.dur_ds>>8);
            r[22]=e.flags;r[23]=e.cc;
        }
        reply(cmd,o,16+24*count);return 1;
    }
    if(cmd=='a'&&n==1) {
        int total=contacts_count();if(total<0||total>CT_MAX||p[0]>total)goto refuse;
        int count=total-p[0];if(count>HD_CT_PAGE)count=HD_CT_PAGE;
        uint8_t *o=pc_reply_buf+5;memset(o,0,4+20*HD_CT_PAGE);
        o[0]=(uint8_t)total;o[1]=p[0];o[2]=(uint8_t)count;
        for(int i=0;i<count;i++){
            contact_t c;if(!contacts_get(p[0]+i,&c))goto refuse;
            uint8_t *r=o+4+20*i;hd_put32(r,c.id);r[4]=(uint8_t)!c.priv;memcpy(r+5,c.name,CT_NAME);
        }
        reply(cmd,o,4+20*count);return 1;
    }
    if(cmd=='b'&&n==0) {
        uint8_t o[4+24*FARM_FLEET_N]={0};o[0]=FARM_FLEET_N;
        uint32_t now=radio_farm_ms(),me=radio_dmr_id_now();
        for(int i=0;i<FARM_FLEET_N;i++){
            uint8_t *r=o+4+24*i;uint32_t id=farm_fleet_slot_id(i);hd_put32(r,id);r[5]=255;hd_put32(r+8,UINT32_MAX);
            const farm_nbr_t *nb=farm_nbr_entry(i);
            if(id&&id==me){r[4]=16;r[5]=rv.battery<=100?rv.battery:255;hd_put32(r+8,0);}
            else if(nb&&nb->id==id&&(nb->flags&FARM_NBR_FLAG_VALID)){
                r[4]=(uint8_t)(nb->flags&15);r[5]=nb->batt_pct>0&&nb->batt_pct<=100?nb->batt_pct:255;
                r[6]=(uint8_t)nb->rssi_dbm;hd_put32(r+8,now-nb->last_seen_ms);
            }
            const dmr_pos_t *pos=dmr_pos_of(id);
            if(pos&&id&&id!=me){r[7]=1;hd_put32(r+12,(uint32_t)pos->lat_e5);hd_put32(r+16,(uint32_t)pos->lon_e5);}
            // Position age is not supplied by dmr_pos; never equate last-heard age with position age.
        }
        reply(cmd,o,sizeof o);return 1;
    }
    if(cmd=='t'&&n>=20&&n<=69) {
        // dest u32, rx Hz u32, tx Hz u32, expected own ID u32, group, slot, color code, 1..50 printable ASCII.
        uint32_t dst=hd_get32(p);int len=n-19;uint8_t result[5]={0};
        if(!dst||dst>0xffffffu||p[16]>1||p[17]<1||p[17]>2||p[18]>15)goto refuse;
        if(hd_get32(p+12)!=radio_dmr_id_now()||hd_get32(p+4)!=rv.hz||hd_get32(p+8)!=radio_tx_hz()||p[17]!=rv.ts||p[18]!=rv.cc)goto refuse;
        if(rv.mode!=1||rv.am||hd_flags()!=1||farm_emcon_is_on()||farm_sec_is_stunned())goto refuse;
        char text[51];int useful=0;
        for(int i=0;i<len;i++){if(p[19+i]<32||p[19+i]>126)goto refuse;text[i]=(char)p[19+i];if(text[i]!=' ')useful=1;}
        text[len]=0;
        if(!useful||(len>=2&&text[0]=='#'&&(text[1]=='W'||text[1]=='w')))goto refuse;
        result[0]=(uint8_t)!!radio_text_send_to(text,dst,p[16]);hd_put32(result+1,dmr_msg_seq);
        reply(cmd,result,sizeof result);return 1;
    }
refuse:
    { uint8_t bad=0;reply(cmd,&bad,1);return 1; }
}
