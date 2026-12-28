// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32 (1.8-homestead): Farm Tools app (18-item scrollable Field Suite)
#pragma once
#include <stdint.h>

void farm_open(void);
void farm_leave(void);
void farm_draw(void);
void farm_key(int k);
void farm_ui_tick(uint32_t ms, int raw_key);
int farm_ui_send_status(uint32_t dst, uint8_t code);
void farm_ui_open_link_check(uint32_t dst);
void farm_ui_open_homing(uint32_t dst);
void farm_ui_toggle_replay(void);
int farm_ui_key_intercept(int k);	// returns 1 if a key handled Distress ACK / RFI hop / beacon / alert
void farm_ui_open_mode(int mode);	// for UI verification harness
