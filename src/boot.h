// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32: the start-up picture and jingle, and the message chime
#pragma once
#include <stdint.h>
void boot_logo(void);			// the WaveX picture (when the PC page put no picture of its own)
void boot_jingle(int sound, int waves);	// four rising notes; the waves go out with them over the WaveX picture
void chime(void);
void beep_tone(uint32_t hz, uint32_t ms);
void beep_level(int v);			// Settings > Beep level: 0 Mid, 1 Low, 2 High
int beep_scale(int a);			// a beep's amplitude at that level
void beep_quick(uint32_t hz, uint32_t ms);	// one short tone, not waited for (while transmitting)
void beep_done(void);			// a new message
// 1.8-homestead9: received DMR emergency alarm: a two-tone alarm fed one 20 ms frame per main-loop pass, never waited for
void beep_alarm_start(void);
void beep_alarm_stop(void);
int beep_alarm_on(void);
void beep_alarm_tick(uint32_t ms, int busy);	// busy: the speaker has received voice or we transmit: hold the alarm
