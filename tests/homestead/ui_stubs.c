// Host UI harness: stand-ins for DMR / RF transmit helpers that live in dmr.c / rf.c on the radio
#include <stdint.h>
uint32_t dmr_pos_last_id;
uint8_t dmr_farm_last_tx_seq(void) { return 0; }
void dmr_farm_set_batt(uint8_t pct, int weak) { (void)pct; (void)weak; }
void dmr_farm_set_motion(uint8_t spd_mph, uint8_t hdg16) { (void)spd_mph; (void)hdg16; }
void dmr_replay_poll(void) {}
void rf_tx_set_power(int power) { (void)power; }
int dmr_send_distress(uint32_t tx_hz, int power, uint32_t src, int is_ack, int has_gps, int32_t lat_e5, int32_t lon_e5) { (void)tx_hz; (void)power; (void)src; (void)is_ack; (void)has_gps; (void)lat_e5; (void)lon_e5; return 1; }
int dmr_send_echo_reply(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, int8_t rx_rssi) { (void)tx_hz; (void)power; (void)dst; (void)src; (void)rx_rssi; return 1; }
int dmr_send_homing_ping(uint32_t tx_hz, int power, uint32_t dst, uint32_t src) { (void)tx_hz; (void)power; (void)dst; (void)src; return 1; }
int dmr_send_link_check(uint32_t tx_hz, int power, uint32_t dst, uint32_t src) { (void)tx_hz; (void)power; (void)dst; (void)src; return 1; }
int dmr_send_waypoint(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, uint8_t slot, int32_t lat_e5, int32_t lon_e5) { (void)tx_hz; (void)power; (void)dst; (void)src; (void)slot; (void)lat_e5; (void)lon_e5; return 1; }
