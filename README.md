# DM-32UV Homestead Firmware

[![Website: features and one-click browser installer](https://img.shields.io/badge/WEBSITE-Features%20%2B%20one--click%20browser%20installer-2ea44f?style=for-the-badge)](https://zorro1978.github.io/DM-32UV-Homestead/)

### 👉 [zorro1978.github.io/DM-32UV-Homestead](https://zorro1978.github.io/DM-32UV-Homestead/)

**DM-32UV Homestead Firmware** is an independent fork of **WaveX 1.8** for the Baofeng DM-32UV handheld. It adds a field and farm suite on top of everything WaveX already does: DMR, P25, NXDN, YSF, M17, D-STAR, APRS, GPS and the rest.

> **Built on WaveX.** This project is derived from [uv32-wavex/wavex-dm32](https://github.com/uv32-wavex/wavex-dm32) version 1.8, by the WaveX authors and contributors. It is licensed under the **GNU GPL-3.0**, the same license as upstream. The upstream README is kept as [docs/README-wavex-upstream.md](docs/README-wavex-upstream.md), and the upstream guide is in [docs/GUIDE.md](docs/GUIDE.md). Homestead is **not** an official WaveX release and is not supported by the WaveX project.

Current version: **`1.8-homestead3`** · [![Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20this%20project-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/zorro1978)

![Homestead feature screens](screenshots/field-ui-features.png)

## What's new in 1.8-homestead3

Eight new field and farm tools have been added to **Menu → Farm Tools**, along with faster menu navigation (**Farm Tools** now sits right under **Zone** in the main menu, **Back** returns to the Farm Tools list, and live screens no longer flicker).

- **Fleet Move:** Sends an encrypted move command on your current DMR channel so every radio that hears it switches to your backup channel together (for example, VHF1 to UHF1). The sender waits 5 seconds, shows which radios acknowledged, and then switches itself. **How to open:** **Menu → Farm Tools → Fleet Move** (or assign Fleet Move to a side key).
- **RFI / Jam Watch with one-tap hop:** Samples the idle noise floor on your DMR channel and raises an **RF JAM / RFI!** alert if strong interference sits on the channel for 8 seconds with no valid DMR sync—handy when grain dryers, VFDs, or fence chargers swamp a channel. Press **#** to hop to the next channel in your band cycle. **How to open:** **Menu → Farm Tools → RFI Watch** (OK toggles on/off, Up/Down adjusts threshold, **#** hops).
- **Speed Watch and session max log:** Watches your GPS speed against a limit you pick (10 to 45 mph). If a radio stays over the limit for 10 seconds, it beeps locally, logs the session top speed with time and grid square, and sends one short alert to the designated parent radio. **How to open:** **Menu → Farm Tools → Speed Watch**.
- **Range HOT / COLD with firing-fan alarm:** Marks a shooting range **HOT** across the fleet with a red banner and tracks which radios have pressed **OK** to acknowledge. You set the firing direction, distance (0.25 to 2.0 mi), and fan width (±15°, ±30°, or ±45°); any team radio whose GPS enters that fan triggers an **IN FIRING FAN!** alarm on both the walker's radio and the shooter's radio until you call **COLD**. **How to open:** **Menu → Farm Tools → Range HOT/COLD** (or assign Range HOT/COLD to a side key).
- **EMCON (Go Dark):** Turns off everything the radio would transmit or light up on its own—auto-replies, ACKs, GPS pings, beacons, echo, roger beeps, LEDs, and tones—so the radio only listens until you turn it back off. Manual PTT and Distress still work, and the setting resets on reboot. **How to open:** **Menu → Farm Tools → EMCON (Go Dark)** (or assign EMCON to a side key).
- **GPS-time synced channel rotation:** Steps all team radios through your four farm channels together on a shared schedule (every 5, 10, 15, or 30 minutes) calculated from GPS UTC time and your AES-256 key, with no move command transmitted over the air. It waits if a call is in progress, and Fleet Move or a Jam Hop automatically turns rotation off so nobody gets left behind. **How to open:** **Menu → Farm Tools → Ch Rotation**.
- **Duress code (covert distress):** Lets a radio send a silent, encrypted distress alert with GPS without showing an alarm on the sender's screen. You can trigger it either by holding **1** on the Status Ping screen (which looks like a normal **COPY** to anyone watching) or by entering a separate 4-digit Duress PIN on the lock screen; the rest of the fleet gets a red **DURESS** banner marked **COVERT - DO NOT ACK**. **How to open:** **Menu → Farm Tools → Duress PIN** to set or clear the 4-digit PIN, or hold **1** inside **Menu → Farm Tools → Status Ping**.
- **3-bearing DF Fix:** Helps track down a signal on your channel by combining two or three compass bearings taken from different GPS spots. Type a bearing or use your walking GPS heading, toggle ***** for body-shield null mode (+180°), and the radio solves the likely transmitter distance, bearing, and accuracy in metres—press **#** to save the fix as a waypoint. **How to open:** **Menu → Farm Tools → DF Fix (3-Brg)**.

## What's new in 1.8-homestead2

- **GPS stays locked while receiving or scanning.** Before, the radio could drop GPS data while it was busy and show "No fix" even with satellites locked. Radio Check now shows a `GPS err` count if any data is ever lost. *(From upstream WaveX [PR #287](https://github.com/uv32-wavex/wavex-dm32/pull/287) by Jon Schulman, jonnyborbs.)*
- **FM squelch no longer sticks open after a strong signal.** It now closes within about 2 seconds once the signal is gone, instead of staying open until you change channels. *(From upstream WaveX [PR #263](https://github.com/uv32-wavex/wavex-dm32/pull/263) by wvunderground, KC8TAI.)*
- **Groundwork for UV-32 homing.** Live Homing can now find a Baofeng UV-32 over FM text messages. That needs the upcoming UV-32 Homestead firmware on the UV-32 side.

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

## How to install it (the easy way)

Takes about 10 minutes. You can't break the radio doing this. The part that lets you reinstall is never touched, so if anything goes wrong you just start over.

**What you need**
- Your Baofeng DM-32UV with a **charged** battery
- The programming cable that plugs into the side of the radio (K-plug)
- A Windows, Mac or Linux computer with **Chrome** or **Edge** (Firefox and Safari won't work)
- Baofeng's own firmware file for the DM-32 (a file ending in `.bin`). The installer pulls the digital voice part out of it, because we're not allowed to include that part ourselves.

**Step 1: Download two files**
From the [Releases page](https://github.com/zorro1978/DM-32UV-Homestead/releases/latest), download `dm32uv-homestead-v1.8-homestead3-installer.html` and `dm32-backup.html`. Save both somewhere easy to find, like your Desktop.

**Step 2: Back up your radio (don't skip this)**
1. Turn the radio on normally and plug in the cable.
2. Double-click `dm32-backup.html` so it opens in Chrome or Edge.
3. Click the button to connect, pick your cable from the list, and save the backup file it gives you.
4. Keep that file safe. It holds your radio's channels and its factory tuning.

**Step 3: Close other radio programs**
If Baofeng CPS or CHIRP is open, close it. Only one program can use the cable at a time.

**Step 4: Put the radio in update mode**
1. Turn the radio **off**. Leave the cable plugged in.
2. Press and hold **PTT** (the big talk button) and the small button right below it (**SK1**).
3. While holding both, turn the radio on.
4. When the **green light** comes on, let go. The screen stays dark, and that's normal.

**Step 5: Install**
1. Double-click `dm32uv-homestead-v1.8-homestead3-installer.html` so it opens in Chrome or Edge.
2. Under **1. Choose what to install**, keep **WaveX 1.8-homestead3** picked, then choose your Baofeng `.bin` file.
3. Tick the box that says you have a backup. Also tick the red box that says you understand this is beta software.
4. Click **Connect and install**, then pick your cable from the list.
5. Wait 1 to 2 minutes. **Don't unplug anything or turn off the radio** until it says it's done.

**Step 6: Restart**
Turn the radio off, then back on. That's it. Your channels, contacts and keys are still there.

**If something goes wrong**
- **Your cable doesn't show up in the list:** unplug it and plug it back in. On Windows, cheap cables may need the CH340 driver.
- **The install stopped partway:** nothing's lost. Do Step 4 again and run the install again.
- **You want to go back to stock Baofeng:** do Step 4, then in the installer pick **A firmware file** and choose Baofeng's `.bin` file. Use the version your radio came with. Newer radios came with 01.050.

**Optional: Fleet Guard for a family or team.** In each radio's contacts, add every other radio as a **Private Call** contact with its DMR ID. Fleet Guard then trusts only those radios.

## Build from source

```sh
sh tools/build-csky-toolchain.sh          # C-SKY GCC, installs to ~/tc
make                                      # -> build/wavex-dm32.bin (no codec)
python3 tools/make_flasher.py 1.8-homestead3   # -> build/wavex-dm32-installer.html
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
