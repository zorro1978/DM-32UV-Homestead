# SPDX-License-Identifier: GPL-3.0-or-later
# WaveX for the Baofeng DM-32
#   make            firmware: build/wavex-dm32.bin (raw image for 0x0300C000) and build/wavex-dm32-baofeng.bin
#   make sim        the PC simulator: build/sim
#   make test       the APRS tests on the PC (AX.25, FX.25, IL2P, the AFSK demodulator, the APRS formats)
#   make demo       build and serve the local browser emulator
TC     ?= $(HOME)/tc/csky-elf/bin/csky-elf-
DEMO_PORT ?= 8766
CC      = $(TC)gcc
OBJCOPY = $(TC)objcopy
SIZE    = $(TC)size
UI_SRC  = src/ui/app_views.c src/ui/aprs_app.c src/ui/assets.c src/ui/chrome.c src/ui/clock.c src/ui/core.c src/ui/diagnostics.c src/ui/draw.c src/ui/format.c \
          src/ui/home.c src/ui/launcher.c src/ui/list.c src/ui/monitors.c src/ui/morse.c src/ui/navigation.c src/ui/overlay.c src/ui/pc_progress.c \
          src/ui/pin.c src/ui/preferences.c src/ui/receiver_tools.c src/ui/settings_view.c src/ui/ssdv_app.c src/ui/sweep_tools.c src/ui/tick.c src/ui/weather_view.c \
          src/ui/tool_menu.c src/ui/utility_tools.c src/ui/signal_meters.c src/ui/wiresx_view.c src/ui/navigation_tools.c src/ui/morse_view.c \
          src/ui/channel_views.c src/ui/name_entry.c src/ui/number_entry.c src/ui/call_view.c src/ui/farm_view.c src/ui/sstv_view.c \
          src/ui/contacts_view.c src/ui/gateway_view.c src/ui/text_view.c src/ui/inbox_view.c src/ui/pager_view.c src/ui/radio_views.c
SIM_OUT ?= build/sim
SIM_FLAGS ?= -O1 -Wall -Wextra -Wno-unused-parameter
CFLAGS  = $(EXTRA) -mcpu=ck803s -Os -g -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter \
          -ffreestanding -fno-builtin -std=gnu11 -Isrc
LDFLAGS = -nostdlib -nostartfiles -Wl,--gc-sections -Wl,-Map=build/wavex-dm32.map -T src/link.ld
SRC     = src/start.S src/irq.S src/mini.c src/main.c src/led.c src/missed.c src/fleetcheck.c src/boot.c src/board.c src/lcd.c src/keys.c src/gfx.c $(UI_SRC) src/gps.c src/pcgeo.c src/calllog.c src/geo.c src/region.c src/bandplan.c src/tonefind.c src/rf.c src/radio.c src/ssdv.c src/rs8.c src/chans.c src/chmode.c src/track.c src/flash.c src/cal.c src/c7000.c src/settings.c src/repeaters.c src/contacts.c src/waypts.c src/aprs.c src/afsk.c src/ax25.c src/fx25.c src/il2p.c src/aprs_fmt.c src/pocsag.c src/flex.c src/same.c src/sstv.c src/sstvtx.c src/sats.c src/sgp4.c src/fmath.c src/codec.c src/ambe.c src/dmr.c src/farm.c src/voice.c src/fsk4.c src/nxdn.c src/p25.c src/p25fec.c src/p25tx.c src/phy.c src/nxdnfec.c src/nxdntx.c src/analog.c src/dpmr.c src/ysf.c src/ysf_gps.c src/ysftx.c src/conceal.c src/wxtext.c src/crypt.c src/iddb.c src/net.c src/port.c src/pcread.c src/hotspot.c src/rf/dmrFec.c src/rf/dmr_lc.c src/rf/dmrDataFrame.c src/t3.c src/m17.c src/dstar.c src/c2/codec2_fixed_3200.c src/c2/codec2_hifi_3200_dec.c src/c2/pack.c src/mbe/mbe2400.c src/mbe/mbe2400_frame.c src/mbe/mbe2400_tab.c src/mbe/mbe_dsp.c src/mbe/mbe_est.c src/mbe/mbe_q.c src/mbe/mbe_synth.c src/mbe/mbe_tab.c src/mbe/golay.c src/mbe/imbe_enc.c src/mbe/imbe_tab.c src/mbe/imbe_dec.c src/inbox.c src/msgkeep.c
IMBE    = $(wildcard src/imbe/*.c)
# EA7JRS: the signal path built for speed (-O2) and the rest for size (-Os). The demodulators, the FEC and the
# vocoders run all the time in the digital modes (Radio check's DSP %: half the CPU on P25), and the flash has room
# (+12 KB). Loops are not turned into calls to mini.c's byte-at-a-time memset / memcpy
# (1.5: not the DMR path, which stays built as in 1.4: dmr.c, ambe.c, rf/dmrFec.c and the speaker side, voice.c)
FAST    = src/fsk4.c src/p25.c src/p25fec.c src/p25tx.c src/phy.c src/nxdn.c src/nxdnfec.c src/nxdntx.c \
          src/conceal.c src/m17.c src/m17meta.c src/dstar.c src/ysf.c src/ysftx.c src/dpmr.c src/dpmrfec.c src/dpmrtx.c src/afsk.c \
          src/analog.c src/gfx.c src/c2/codec2_fixed_3200.c src/c2/codec2_hifi_3200_dec.c \
          src/mbe/mbe2400.c src/mbe/mbe2400_frame.c src/mbe/mbe_dsp.c src/mbe/mbe_est.c src/mbe/mbe_q.c \
          src/mbe/mbe_synth.c src/mbe/golay.c src/mbe/imbe_enc.c src/mbe/imbe_dec.c
FASTOBJ = $(patsubst src/%.c,build/fast/%.o,$(FAST))
# 1.7: dPMR transmit, and the channel coding it shares with the receiver
SRC    += src/dpmrfec.c src/dpmrtx.c

all: build/wavex-dm32.bin build/wavex-dm32-baofeng.bin

# the IMBE vocoder (third-party, GPL-3.0): its own object, warnings off
build/imbe.o: $(IMBE) src/imbe/*.h | build
	# one unit at -O2: the many small fixed-point helpers (basicop2.c) inline into the vocoder's loops
	cat $(IMBE) > build/imbe_all.c
	$(CC) -mcpu=ck803s -O2 -ffreestanding -std=gnu11 -w -Isrc/imbe -c -o $@ build/imbe_all.c

build/fast/%.o: src/%.c src/*.h | build
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O2 -fno-tree-loop-distribute-patterns -Wno-maybe-uninitialized -c -o $@ $<

build/wavex-dm32.elf: $(filter-out $(FAST),$(SRC)) $(FASTOBJ) build/imbe.o $(wildcard src/*.h src/*.inc src/ui/*.h) | build
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(filter-out $(FAST),$(SRC)) $(FASTOBJ) build/imbe.o -lgcc
	$(SIZE) $@

build/wavex-dm32.bin: build/wavex-dm32.elf
	$(OBJCOPY) -O binary $< $@

# The Baofeng firmware file layout: "BFUV32-V2", 0xFF to 0xFD, "END", then the image at 0x100
build/wavex-dm32-baofeng.bin: build/wavex-dm32.bin
	python3 -c "import sys; h=bytearray(b'\xff'*256); h[0:9]=b'BFUV32-V2'; h[0xFD:0x100]=b'END'; \
	open('$@','wb').write(bytes(h)+open('$<','rb').read())"

sim: | build
	gcc $(EXTRA) $(SIM_FLAGS) -Isrc -o "$(SIM_OUT)" sim/sim.c sim/sim_hw.c src/missed.c src/fleetcheck.c src/gfx.c $(UI_SRC) src/gps.c src/pcgeo.c src/calllog.c src/geo.c src/region.c src/bandplan.c src/tonefind.c src/radio.c src/farm.c src/ssdv.c src/rs8.c src/chans.c src/chmode.c src/track.c src/settings.c src/repeaters.c src/contacts.c src/waypts.c src/aprs.c src/m17meta.c src/afsk.c src/ax25.c src/fx25.c src/il2p.c src/aprs_fmt.c src/pocsag.c src/flex.c src/same.c src/sstv.c src/sstvtx.c src/sats.c src/sgp4.c src/fmath.c src/mini.c src/analog.c src/wxtext.c src/crypt.c src/t3.c src/boot.c src/iddb.c src/pcread.c src/inbox.c

ui-sources:
	@echo $(UI_SRC)

APRS_TEST = src/ax25.c src/fx25.c src/il2p.c src/afsk.c src/aprs_fmt.c
# EA7JRS: the WA8LMF TNC Test CD through the APRS receiver (tests/tnc_cd_test.c says how to make its tracks)
tnccd: | build
	gcc -O2 -Wall -Wextra -Isrc -o build/tnc_cd_test tests/tnc_cd_test.c src/afsk.c src/ax25.c src/fx25.c src/il2p.c

# The tests that run on the PC (the ones that need other projects' reference code are not here)
test: sim
	# 1.8 (#241): dual watch looks, the tone finder's channel, squelch per side; a waypoint at latitude -0.00001
	sh tests/sides241_test.sh
	# #333: FM texts over 25 characters must keep the first packet
	gcc -O1 -w -Isrc -o build/wxtext_len_test tests/wxtext_len_test.c src/wxtext.c
	./build/wxtext_len_test
	gcc -O1 -w -Isrc -o build/audit_boundary_test tests/audit_boundary_test.c src/fmath.c -lm
	./build/audit_boundary_test
	sh tests/no_broadcast_test.sh
	# 1.8-homestead5: Base Command Center
	gcc -O1 -ffunction-sections -fdata-sections -Wl,--gc-sections -Isrc -o build/homestead19g_test tests/homestead19g_test.c src/farm.c src/crypt.c src/geo.c src/fmath.c tests/homestead/fleet_contacts_stub.c -lm
	./build/homestead19g_test
	sh tests/homestead19g_ui_test.sh
	# 1.8 test10 (wavex-uv32 #203): what the radio may send by itself on a DMR channel
	sh tests/selftx_test.sh
	# 1.8-homestead4: Missed-Call Badge, GPS Truth Check and Fleet Settings Check
	gcc -O1 -Wall -Wextra -Isrc -o build/homestead19e_test tests/homestead19e_test.c src/missed.c src/led.c
	./build/homestead19e_test
	gcc -O1 -Wall -Wextra -Isrc -o build/homestead19e_checks_test tests/homestead19e_checks_test.c src/gps.c src/fleetcheck.c -lm
	./build/homestead19e_checks_test
	# 1.8-homestead4: Farm Mesh, Voice Relay, Fleet Go Dark, OTA Rekey, Smart Relay Pick, Parked/Base Relay, Rally Recall, Stun/Wipe, fixed position, stuck-PTT
	gcc -O1 -w -Isrc -o build/homestead18_test tests/homestead18_test.c src/farm.c src/crypt.c src/geo.c src/fmath.c tests/homestead/fleet_contacts_stub.c -lm
	./build/homestead18_test
	gcc -O1 -w -Isrc -o build/homestead19_test tests/homestead19_test.c src/farm.c src/crypt.c src/geo.c src/fmath.c tests/homestead/fleet_contacts_stub.c -lm
	./build/homestead19_test
	gcc -O1 -w -Isrc -o build/homestead19c_test tests/homestead19c_test.c src/farm.c src/crypt.c src/geo.c src/fmath.c tests/homestead/fleet_contacts_stub.c -lm
	./build/homestead19c_test
	gcc -O2 -Wall -Wextra -Isrc -o build/waypts_test tests/waypts_test.c src/waypts.c
	./build/waypts_test
	gcc -O2 -Wall -Wextra -Isrc -o build/msgkeep_test tests/msgkeep_test.c src/msgkeep.c src/inbox.c
	./build/msgkeep_test
	gcc -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o build/net_regression tests/net_regression_test.c
	./build/net_regression
	gcc -O2 -Isrc -o build/knobsim tests/knobsim.c
	./build/knobsim | tail -1 | grep ": 0 of 12 clicks wrong"
	gcc -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o build/aprs_test tests/aprs_test.c tests/aprs_fmt_test.c $(APRS_TEST) -lm
	./build/aprs_test
	# #324 #327: SSDV row chunks, automatic-answer limiter, fleet-only find beacon
	gcc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -o build/ssdv324_test tests/ssdv324_test.c
	./build/ssdv324_test
	gcc -O1 -w -ffunction-sections -fdata-sections -Wl,--gc-sections -Isrc -DFLEET0=1000001u -o build/fix327_test tests/fix327_test.c tests/dmr_host_c7.c src/farm.c src/crypt.c src/geo.c src/fmath.c src/fleetcheck.c src/conceal.c tests/homestead/fleet_contacts_stub.c -lm
	./build/fix327_test
	gcc -O1 -w -ffunction-sections -fdata-sections -Wl,--gc-sections -Isrc -DEMPTY_CONTACTS -o build/fix327_empty tests/fix327_test.c tests/dmr_host_c7.c src/farm.c src/crypt.c src/geo.c src/fmath.c src/fleetcheck.c src/conceal.c src/contacts.c -lm
	./build/fix327_empty
	# EA7JRS (PR #107): AX.25 S and U frames (15 bytes: SABM, UA, RR, DISC) through AX.25, FX.25 and IL2P
	gcc -O2 -Wall -Wextra -Isrc -o build/ax25_short_test tests/ax25_short_test.c $(APRS_TEST)
	./build/ax25_short_test
	gcc -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o build/aprs_core_test tests/aprs_core_test.c src/aprs.c src/gps.c src/geo.c src/fmath.c $(APRS_TEST) -lm
	./build/aprs_core_test
	gcc -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o build/ysf_gps_test tests/ysf_gps_test.c src/ysf_gps.c $(APRS_TEST) -lm
	./build/ysf_gps_test
	gcc -O2 -w -DYSFTX_TEST -Isrc -o build/ysf_gm_test tests/ysf_gm_test.c src/ysf_gps.c src/ysftx.c src/ambe.c src/conceal.c src/p25fec.c -lm
	./build/ysf_gm_test
	gcc -O1 -w -DYSFTX_TEST -Isrc -o build/ysfvw_test tests/ysfvw_test.c src/ysftx.c src/ysf_gps.c src/ambe.c src/conceal.c src/p25fec.c -lm
	./build/ysfvw_test
	gcc -O1 -w -DYSFTX_TEST -Isrc -o build/ysf_dgid_test tests/ysf_dgid_test.c src/ysftx.c src/ysf_gps.c src/ambe.c src/conceal.c src/p25fec.c -lm
	./build/ysf_dgid_test
	gcc -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o build/gps_test tests/gps_test.c src/gps.c
	./build/gps_test
	gcc -O2 -Wall -Wextra -Isrc -o build/geo_test tests/geo_test.c src/geo.c -lm
	./build/geo_test
	gcc -O2 -Wall -Wextra -Isrc -o build/dstar_gw_test tests/dstar_gw_test.c src/dstar.c src/fsk4.c -lm
	./build/dstar_gw_test
	gcc -O2 -Wall -Wextra -Isrc -o build/led_test tests/led_test.c src/led.c
	./build/led_test
	gcc -O2 -Wall -Wextra -Isrc -o build/sats_test tests/sats_test.c src/sats.c src/sgp4.c -lm
	./build/sats_test
	gcc -O2 -Wall -Wextra -Isrc -o build/tonefind_test tests/tonefind_test.c src/tonefind.c -lm
	./build/tonefind_test
	gcc -O2 -Wall -Wextra -Isrc -o build/fmpre_test tests/fmpre_test.c
	./build/fmpre_test
	gcc -O2 -Wall -Wextra -Isrc -o build/rds_test tests/rds_test.c src/rds.c
	./build/rds_test
	gcc -O2 -Wall -Wextra -Isrc -o build/inbox_test tests/inbox_test.c src/inbox.c
	./build/inbox_test
	sh tests/removed_tools_test.sh
	gcc -O2 -Wall -Wextra -Isrc -o build/same_test tests/same_test.c src/same.c src/mini.c
	./build/same_test
	gcc -O2 -Wall -Wextra -Isrc -o build/ssdv_test tests/ssdv_test.c src/ssdv.c src/rs8.c -lm
	./build/ssdv_test
	gcc -O2 -Wall -Wextra -Isrc -o build/sstvtx_test tests/sstvtx_test.c src/sstvtx.c src/sstv.c src/ui/assets.c -lm
	./build/sstvtx_test
	gcc -O2 -Wall -Wextra -Isrc -o build/region_test tests/region_test.c src/region.c
	./build/region_test
	gcc -O2 -w -Isrc -o build/dstar_lock_test tests/dstar_lock_test.c src/dstar.c src/fsk4.c src/mbe/*.c -lm
	./build/dstar_lock_test
	gcc -O2 -w -Isrc -o build/dstar_end_test tests/dstar_end_test.c src/dstar.c src/fsk4.c src/mbe/*.c -lm
	./build/dstar_end_test
	gcc -O2 -w -DDSTAR_TEST -Isrc -o build/dstar_air_test tests/dstar_air_test.c src/dstar.c src/fsk4.c src/mbe/*.c -lm
	./build/dstar_air_test -c
	gcc -O2 -Wall -Wextra -Isrc -o build/bandplan_test tests/bandplan_test.c src/bandplan.c
	./build/bandplan_test
	gcc -O1 -w -Isrc -o build/rf_test tests/rf_test.c
	./build/rf_test
	gcc -O1 -w -Isrc -o build/m17_loop tests/m17_loop.c src/m17.c src/m17meta.c src/fsk4.c src/c2/codec2_fixed_3200.c src/c2/codec2_hifi_3200_dec.c src/c2/pack.c src/mini.c -lm
	./build/m17_loop
	gcc -O1 -w -Isrc -o build/c2enc_test tests/c2enc_test.c src/c2/codec2_fixed_3200.c src/c2/pack.c -lm
	./build/c2enc_test
	gcc -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o build/m17meta_test tests/m17meta_test.c src/m17meta.c src/m17.c src/fsk4.c src/c2/codec2_fixed_3200.c src/c2/codec2_hifi_3200_dec.c src/c2/pack.c src/mini.c -lm
	./build/m17meta_test
	gcc -O1 -w -Isrc -o build/chans_test tests/chans_test.c src/chans.c src/mini.c
	./build/chans_test
	gcc -O1 -Wall -Wextra -Isrc -o build/chfields_test tests/chfields_test.c src/chans.c src/chmode.c src/mini.c
	./build/chfields_test
	# DMR contacts made on the radio (David Arroyo, PR #151): the store, the sector the PC page writes, the Contacts app
	gcc -O1 -Wall -Wextra -Isrc -o build/contacts_host tests/contacts_host.c src/contacts.c
	if command -v node >/dev/null; then node tests/contacts_web.mjs build/contacts_web.bin && ./build/contacts_host build/contacts_web.bin; else ./build/contacts_host; fi
	sh tests/contacts_test.sh
	sh tests/chats_test.sh
	sh tests/quick_test.sh
	gcc -O1 -w -ffunction-sections -fdata-sections -Wl,--gc-sections -Isrc -o build/dmr_host tests/dmr_host.c tests/dmr_host_c7.c src/farm.c src/crypt.c src/geo.c src/fmath.c src/fleetcheck.c src/conceal.c src/contacts.c -lm
	./build/dmr_host
	gcc -O1 -w -Isrc -o build/conceal_test tests/conceal_test.c tests/conceal_stubs.c src/conceal.c src/p25.c src/p25fec.c src/ambe.c src/mini.c
	./build/conceal_test
	gcc -O1 -w -Isrc -o build/txpace_test tests/txpace_test.c src/p25tx.c src/p25fec.c src/mbe/*.c src/mini.c -lm
	./build/txpace_test
	gcc -O2 -Wall -Wextra -Isrc -o build/cat_test tests/cat_test.c
	./build/cat_test
	gcc -O1 -w -Isrc -o build/nxdn_loop tests/nxdn_loop.c src/nxdn.c src/nxdntx.c src/nxdnfec.c src/fsk4.c src/ambe.c src/conceal.c src/mini.c -lm
	./build/nxdn_loop
	gcc -O2 -w -DM17_TEST -Isrc -o build/dig_air_test tests/dig_air_test.c src/m17.c src/m17meta.c src/fsk4.c src/c2/codec2_fixed_3200.c src/c2/codec2_hifi_3200_dec.c src/c2/pack.c src/nxdn.c src/nxdntx.c src/nxdnfec.c src/ambe.c src/conceal.c -lm
	./build/dig_air_test -c
	sh tests/rows_test.sh
	sh tests/aprsf_test.sh
	sh tests/dmrroute_test.sh
	sh tests/beeplvl_test.sh
	sh tests/notes_test.sh
	sh tests/privcall_test.sh
	sh tests/scan_test.sh
	sh tests/chmode_test.sh
	sh tests/dual_test.sh
	sh tests/flex_test.sh
	sh tests/flicker_test.sh
	sh tests/roam_test.sh
	sh tests/keylock_test.sh
	sh tests/call_test.sh
	sh tests/irq_test.sh
	sh tests/vox_test.sh
	sh tests/autooffs_test.sh
	sh tests/cbmod_test.sh
	sh tests/dgid_test.sh
	sh tests/xlx_test.sh
	sh tests/dmrplus_test.sh
	sh tests/dstar_refl_test.sh
	sh tests/sat_test.sh
	gcc -O2 -w -Isrc -o build/sstv_test tests/sstv_test.c src/sstv.c -lm
	./build/sstv_test
	gcc -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o build/dpmr_test tests/dpmr_test.c src/dpmrfec.c
	./build/dpmr_test
	gcc -O1 -w -Isrc -o build/dpmr_loop tests/dpmr_loop.c src/dpmr.c src/dpmrtx.c src/dpmrfec.c src/fsk4.c src/ambe.c src/conceal.c src/mini.c -lm
	./build/dpmr_loop
	sh tests/dpmrtx_test.sh
	gcc -O2 -w -DP25_AIRTEST -Isrc -o build/p25_air_test tests/p25_air_test.c src/p25.c src/fsk4.c src/p25fec.c src/conceal.c src/mini.c -lm
	gcc -O2 -w -DYSFTX_TEST -Isrc -o build/wiresx_test tests/wiresx_test.c src/ysftx.c src/ysf_gps.c src/ambe.c src/conceal.c src/p25fec.c -lm
	./build/wiresx_test
	./build/p25_air_test -c
	python3 tests/asan_ui.py quick

wasm: | build
	sh wasm/build.sh

demo: wasm
	@echo "Local demo: http://127.0.0.1:$(DEMO_PORT)/local-demo/"
	python3 -u -m http.server $(DEMO_PORT) --bind 127.0.0.1

build:
	mkdir -p build

clean:
	rm -rf build
.PHONY: all sim test wasm demo asan clean tnccd ui-sources

# the whole interface under the sanitizers, in full (a few minutes); "make test" runs the short form
asan:
	python3 tests/asan_ui.py
