# DM-32UV Homestead Firmware

**DM-32UV Homestead Firmware** is an independent fork of **WaveX 1.8** for the Baofeng DM-32UV handheld. It adds a field and farm suite on top of everything WaveX already does: DMR, P25, NXDN, YSF, M17, D-STAR, APRS, GPS and the rest.

> **Built on WaveX.** This project is derived from [uv32-wavex/wavex-dm32](https://github.com/uv32-wavex/wavex-dm32) version 1.8, by the WaveX authors and contributors. It is licensed under the **GNU GPL-3.0**, the same license as upstream. The upstream README is kept as [docs/README-wavex-upstream.md](docs/README-wavex-upstream.md), and the upstream guide is in [docs/GUIDE.md](docs/GUIDE.md). Homestead is **not** an official WaveX release and is not supported by the WaveX project.

Current version: **`1.8-homestead`** · [![Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20this%20project-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/zorro1978)

![Homestead feature screens](screenshots/field-ui-features.png)

## What Homestead adds on top of WaveX 1.8

Most of these live under **Menu → Farm Tools**.

| Feature | What it does |
|---|---|
| **Last-Call AMBE+2 Voice Replay** | Keeps the last incoming DMR transmission (about 8 s of compressed AMBE+2 frames) in RAM. Press **0** on the idle Home screen, or open **Farm Tools → Voice Replay**, to play it back on the speaker. Playback is local and transmits nothing. |
| **Battery Cold-Sag Auto-Stepdown** | Compares battery voltage at idle with the voltage under transmit load. **Farm Tools → Battery Diag** rates the pack `OK`, `COLD` or `WEAK`. If a cold or worn pack sags below 6800 mV while transmitting, the radio steps TX power down (H→M→L) so the call finishes instead of the radio browning out. Link Check replies also carry the other radio's battery %. |
| **Fleet Guard allowlist and IV replay alert** | On encrypted channels, GPS ping auto-replies, Link Check, Send Pin and the other farm data messages are answered only when they decrypt correctly under AES-256 **and** come from a radio in the allowlist. The allowlist is **your own Private Call contacts**, so you set it up by adding your team's radios as Private Call contacts. If no Private Call contacts are saved, the ID check is skipped and only AES-256 authentication is enforced. Clear, wrong-key, unknown-ID and repeated-IV (replayed) traffic is counted as `UNAUTH` / `REPLAY` and recorded in the Activity Log. **Farm Tools → Fleet Guard**: OK toggles it, # resets the counters. |
| **Silent RFI Watch and Cross-Band Hop** | DMR goes quiet when interference swamps the channel. RFI Watch samples the idle noise floor and raises `RF JAM / RFI` when the noise stays high (about 8 s) with no valid DMR sync. Press **#** to hop to the next band in the cycle VHF1 → UHF1 → VHF2 → UHF2. |
| **Live Homing** | Locks onto a moving radio and shows a large arrow with distance, speed, heading and fix age. It refreshes with silent encrypted GPS pings every 30 or 60 s and chimes inside 50 m. Start it with **6** in Contacts / Talk Group, or from **Farm Tools → Live Homing**. |
| **Silent Link Check** | A one-tap, AES-256 authenticated probe (**5** in Contacts / Talk Group) that reports whether the other radio can hear you, with signal levels and battery. |
| **LRRP GPS Ping, with distance, bearing and speed** | Standard Motorola LRRP position requests (UDP 4001) with auto-reply. The Home screen caller line and the Last Talker banner show distance and bearing. |
| **GPS Geofence** | Alerts when a tracked radio leaves or enters a radius around a saved point. |
| **Breadcrumbs** | A short position trail for each radio, with a movement direction. |
| **Saved Waypoints and Send Pin** | Save positions on the radio, get guidance back to one, and send a saved pin to another radio as an encrypted waypoint. |
| **Offline Sunrise/Sunset and Auto-Sunset Night Mode** | Calculates sunrise and sunset from the GPS position and date with no network, and can dim the screen and soften chimes automatically after sunset. |
| **Solo Auto-Echo** | Replies to a lone radio's transmission with the signal level it was heard at, so you can check coverage by yourself. |
| **Missed Activity Log** | An 8-entry newest-first log of missed calls, pings, alerts and Fleet Guard events. |
| **Issue #260 TX power fix** | The TX power actually in use is shown and applied consistently (L/M/H badges, SK2 toggle). |

Also carried from the same development line: Auto-Power, Check-In Watch, Coverage Map, Find-Radio Beacon, Status Pings, encrypted Distress, Last Talker, TG reply, per-zone last channel, low-battery warning and the received-emergency alarm. The start-up screen is upstream WaveX 1.8's original WaveX logo.

### Settings storage

The Homestead settings live in their own flash sector. `sizeof(saved_t)` is unchanged at 2120 bytes, so channels, zones, contacts and encryption keys already on the radio are left alone when you install it.

## Install with the codec-free browser installer

Use **`dm32uv-homestead-v1.8-installer.html`** from the GitHub Release (or build it yourself, see below). It is a single HTML file that runs in **Chrome or Edge** on a computer, over Web Serial.

**The installer contains no Baofeng voice codec.** WaveX does not ship Baofeng's proprietary AMBE+2 codec, and neither does this fork. In the installer, click **Get the free codec** or choose your own stock Baofeng DM-32 firmware file. The installer takes the codec out of that file on your own computer and writes it to the codec's slot on the radio.

1. **Back up first.** While the radio still runs Baofeng firmware, save its calibration and channels with the backup page ([tools/dm32-backup.html](tools/dm32-backup.html), or <https://wavexradio.com/dm32/backup>).
2. Close Baofeng CPS and CHIRP.
3. Put the radio in update mode: turn it off, plug in the K-plug cable, then hold **PTT** and **SK1** while turning it on, until the green light shows.
4. Open the installer, provide your stock Baofeng firmware file for the codec, click **Connect and install**, and pick the cable's serial port.
5. When it finishes, turn the radio off and on again.

To add your team to Fleet Guard, save each of their radios as a **Private Call** contact.

## Build from source

```sh
sh tools/build-csky-toolchain.sh          # C-SKY GCC, installs to ~/tc
make                                      # -> build/wavex-dm32.bin (no codec)
python3 tools/make_flasher.py 1.8-homestead   # -> build/wavex-dm32-installer.html
make sim                                  # desktop simulator
make test                                 # upstream WaveX tests on the PC
```

Homestead host tests are in [tests/homestead](tests/homestead); the build commands are in [tests/homestead/BUILD.md](tests/homestead/BUILD.md).

## License and attribution

DM-32UV Homestead Firmware is free software under the **GNU General Public License v3.0 or later**. See [LICENSE](LICENSE).

- Derived from **WaveX for the Baofeng DM-32**, <https://github.com/uv32-wavex/wavex-dm32> (WaveX 1.8). All upstream copyright notices are kept.
- Third-party parts keep their own notices, as listed in the upstream README: [docs/README-wavex-upstream.md](docs/README-wavex-upstream.md#license).
- Under GPL-3.0 you may use, modify and redistribute this firmware, including commercially, as long as you pass on the source under GPL-3.0 and keep the notices. If you distribute a binary or a pre-flashed radio, you must also provide the corresponding source.

## As-is / experimental

This firmware is **experimental and provided as-is, with no warranty**, as stated in GPL-3.0. It is a fork, not a WaveX release. **You assume all responsibility for RF operation and for licensing and regulatory compliance** when you install or transmit with it. Back up your radio before installing.
