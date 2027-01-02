# DM-32UV Homestead Firmware

[![Website: features and one-click browser installer](https://img.shields.io/badge/WEBSITE-Features%20%2B%20one--click%20browser%20installer-2ea44f?style=for-the-badge)](https://zorro1978.github.io/DM-32UV-Homestead/)

### 👉 [zorro1978.github.io/DM-32UV-Homestead](https://zorro1978.github.io/DM-32UV-Homestead/)

> [!CAUTION]
> **Known exploits in Baofeng's stock DM-32UV firmware:** [read the warning](#warning-known-exploits-in-baofengs-stock-dm-32uv-firmware).

**DM-32UV Homestead Firmware** is an independent fork of **WaveX 1.8** for the Baofeng DM-32UV handheld. It keeps everything WaveX does (DMR, P25, NXDN, YSF, M17, D-STAR, APRS, GPS and the rest) and turns a group of DM-32UVs into an off-grid fleet built for a farm, ranch or field team.

- **Mesh with no extra hardware.** The radios relay encrypted farm messages for each other, up to 4 hops, and one radio can relay voice. A parked radio or a base radio can act as a relay, with a VHF/UHF bridge.
- **Base station.** A Base Relay screen plus a Fleet Command Center that shows every radio's battery, distance and when it was last heard, along with a NOAA weather alert watch.
- **Find and track your people.** Find Radio beacons, Live Homing, Status Ping, Rally Recall, Speed Watch, GPS Check and a 3-bearing direction-finding fix.
- **Fleet security.** AES-256 key rotation and over-the-air rekey, lost-radio stun and wipe, Fleet Go Dark and EMCON, duress alerts, and Fleet Move with GPS-timed channel rotation.
- **Safety and reliability.** Distress alerts, range HOT/COLD with a firing-fan alarm, an RF jam watch with one-tap channel hop, a stuck-PTT detector, a missed-call list with voice replay, and fixes for GPS, audio and the newer FD6818B radios.
- **Hardened.** Automatic replies are rate-limited, only your own fleet can trigger Find, Status or mesh, and known upstream crash bugs are patched.

Install it in your browser with one click, no software to download.

> **Built on WaveX.** This project is derived from [uv32-wavex/wavex-dm32](https://github.com/uv32-wavex/wavex-dm32) version 1.8, by the WaveX authors and contributors. It is licensed under the **GNU GPL-3.0**, the same license as upstream. The upstream README is kept as [docs/README-wavex-upstream.md](docs/README-wavex-upstream.md), and the upstream guide is in [docs/GUIDE.md](docs/GUIDE.md). Homestead is **not** an official WaveX release and is not supported by the WaveX project.

Current version: **`1.8-homestead9`** · [![Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20this%20project-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/zorro1978)

![Homestead feature screens](screenshots/field-ui-features.png)

## What's new in homestead9

**This release comes from a full safety audit, covering not just the Homestead additions but the original WaveX code it's built on.** I went through 62 buffers and parsers: the PC link, everything the radio receives over the air (APRS, DMR data, mesh packets, FM texts and the digital modes), GPS, the message lists and the text handling. On top of that, I threw more than 580,000 random and oversized inputs at the main parsers with memory checkers running. Nothing received over the air or from the PC could crash the radio. The few real bugs were in the GPS parser, and they're fixed below. Hopefully this is one of the last bug-fix releases and we can get back to features.

### Bug fixes

- **GPS: a cut-off coordinate could produce a garbage position.** If the GPS chip sent a truncated latitude or longitude, the parser could read past the end of the field.
- **GPS: very long number fields could overflow.** A number over 9 digits or an absurd speed reading could wrap around into nonsense values.
- **GPS: a very short sentence could be misread** as the previous sentence type.
- **GPS satellites screen: negative values wrapped around,** showing things like 251 dB signal or 246° elevation. They now read 0.
- **Extra safety checks** on a message copy on the Home screen and on two length checks in the PC link.

These fixes add only 368 bytes, change no memory use, and don't touch your settings, channels or keys.

## What's new in homestead8

### Bug fixes

- **FM texts over 25 characters arrive garbled.** A long FM text goes out as two packets, and the radio's send buffer was too small for both, so the end of the message overwrote the beginning. The buffer now stores the data more compactly and holds both packets. Every length from 1 to 50 characters now comes through intact. As a bonus, the fix frees about 5.6 KB of memory for future features. (WaveX issue #333)
- **Dim looks like the screen turned off.** The idle Dim level was 6% brightness, which looks black on this screen, and Reset Display & Audio and leaving night mode both landed on it. Dim is now 15%, still below the lowest brightness setting. Night mode is unchanged. (WaveX issue #330, same level as WaveX PR #288)

Everything in homestead7, including the PC link for Homestead Base Station 1.0, works the same.

## What's new in homestead7

**A lot of you were interested in the Base Relay capability. It's been working really well on my own fleet, so I'm now building a standalone PC Base Station app.** Plug your base DM-32UV into a Windows PC with the programming cable, and the app will let you:

- See your whole fleet at a glance, with each radio's battery, signal, last-heard time and GPS position on a map.
- Read and send DMR text messages and browse contacts from the PC.
- Draw geofence zones on a map and push them to your handhelds, which chime when someone enters or leaves.
- Build a coverage map of your property from your own radios' signal reports, so you can find dead spots and check whether moving an antenna actually helped.
- Get a warning before a handheld's battery dies, and spot battery packs that are wearing out.
- Keep a searchable log of every call the base hears, with a chart of the busiest hours.

It runs fully offline, with no internet or account needed. It's out now: see Homestead Base Station below. This firmware already includes the radio side.

### New in 1.8-homestead7

- **Reset Display & Audio.** A new Settings option puts screen and sound settings back to their defaults without touching your channels, contacts or keys. It asks twice before doing anything.
- **Farm Tools categories.** Farm Tools is now organized into categories: Calls & Messages, Navigation, Safety, Radio Health, Battery & Display, and Base & Admin. Hold OK inside a category for plain-English help, and hold Back to jump straight to Home. The full list is still there under Other Tools.
- **Sunlight Home theme.** A high-contrast theme for reading the screen outdoors.
- **Key guide.** The first Reference page shows what your side and P keys are mapped to right now.
- **PC geofences.** Up to 4 zones loaded from the PC. The radio chimes and shows "Entered" or "Left" on its own screen only, and nothing is transmitted.
- **PC link for the Base Station app.** The app can read status, messages, contacts, fleet status and the heard-call list, and send texts. Every command is read-only except texts and geofence uploads, and the PC can't send texts while the radio is in Go Dark mode or stunned.

## Homestead Base Station

A lot of you were interested in the Base Relay capability. It's been working really well on my own fleet, so here's the standalone PC Base Station app.

Plug your base DM-32UV into a Windows 10 or 11 PC with the K-plug cable, open the app and connect. From the PC you can:

- See your whole fleet at a glance, with each radio's battery, signal, last-heard time and GPS position on a map.
- Read and send DMR text messages and browse contacts.
- Draw geofence zones on a map and push them to your handhelds, which chime when someone enters or leaves.
- Build a coverage map of your property from your own radios' signal reports, so you can find dead spots and check whether moving an antenna actually helped.
- Get a warning before a handheld's battery dies, and spot battery packs that are wearing out.
- Keep a searchable log of every call the base hears, with a chart of the busiest hours.

It runs fully offline, with no internet or account needed. For every feature, the base radio needs DM-32UV-Homestead firmware 1.8-homestead7 or newer. On stock WaveX 1.8 you still get status and messages, and the app hides the screens your firmware doesn't support.

A few limits, so you know what you're looking at:
- The coverage map shows what the base heard from the handhelds, not what the handhelds heard from the base.
- Battery percentage is estimated from the pack voltage.
- The radio itself remembers its last 32 calls. The app keeps up to 2,000 and can export them.

[**Download Homestead Base Station 1.0 (exe)**](https://github.com/zorro1978/DM-32UV-Homestead/releases/download/base-v1.0/Homestead-Base-Station-1.0.exe) | [**Download the HTML app**](https://github.com/zorro1978/DM-32UV-Homestead/releases/download/base-v1.0/Homestead-Base-Station-1.0.html) | [**Download the ZIP**](https://github.com/zorro1978/DM-32UV-Homestead/releases/download/base-v1.0/Homestead-Base-Station-1.0.zip)

The exe isn't code-signed, so if Windows SmartScreen warns you, choose More info, then Run anyway. You can also open the HTML file directly in Edge or Chrome.

The app is GPL-3.0, same as the firmware. Homestead is built on WaveX 1.8 and is not an official WaveX release.

## What's new in homestead6

Changes since 1.8-homestead5.

### Bug fixes

- **SSDV pictures:** Opening a small SSDV picture, such as 64x64, could write past the end of a buffer and corrupt memory. Each row is now drawn in safe pieces. Pictures look the same, and no extra memory is used. (Upstream WaveX #324)
- **Nested APRS packets:** A third-party APRS packet wrapped inside another one is no longer unwrapped again, so a single crafted packet can't eat the radio's stack. Normal third-party packets work as before. (Upstream WaveX #325)

### Security hardening (upstream WaveX #327)

- **Automatic DMR answers are capped.** Replies the radio sends on its own (radio check, call alert, private-call setup, data and text acknowledgments, automatic busy and check replies) share one limit: a burst of 6, then one every 2.5 seconds. A stranger can't keep your radio transmitting. Distress traffic and anything you send yourself are never limited.
- **Find Radio and Status Ping answer only your fleet.** Radios outside your fleet can no longer make your radio beacon or report its status and position. Your fleet radios still work with each other on clear and encrypted farm channels, and Fleet Check keeps working.
- **Mesh only relays your fleet.** Older-style status and link messages are forwarded only from trusted fleet radios.
- **An empty contact list no longer trusts everyone.** If a radio has no Private Call contacts, nobody is treated as a fleet member. Before, everybody was.

## What's new in homestead5

Changes since 1.8-homestead4.

### Bug fixes

- **Quick Settings shortcut:** If SK2 hold is set to **Quick settings**, holding SK2 on Home now opens Quick Settings. Before, that choice was treated as Encrypt TX. The default for SK2 hold is still **Encrypt TX**.
- **Screen flicker:** The Farm Tools menu and the Base Command Center no longer blink when you scroll or change the selected radio.
- **VFO / mode on SK1:** The older VFO / channel mode switch is back as an optional SK1 key assignment, **VFO / mode**. The SK1 default is still **Next zone**.

### Removals

- **FM broadcast radio and RDS removed.** We pulled it to free up room for upcoming features and keep the build comfortably inside its flash area. **FM Radio** is gone from the menu. The old FM radio shortcut does nothing and is labeled **No action**. The default SK2 key is labeled **TX power**. Analog FM voice, NOAA weather, and the digital modes are unchanged.

### Base station

- Entering Base mode opens the original **Base Relay** screen first. Up/Down still picks the relay mode.
- Key **5** on the Base Relay screen opens the **Fleet Command Center**. The Base Relay screen shows **5: Fleet Command Center**.
- The Command Center lists each fleet radio with its battery, its distance from the base, and how long ago it was last heard. The bottom line shows the last DMR caller.
- A NOAA weather alert stays on the Command Center until you press **4** to acknowledge it.
- On the Command Center, **5** or a short **Back** returns to the Base Relay screen.
- While a Base page is showing, the screen stays lit, unless EMCON is on.
- Holding **Back** for 1.5 seconds still asks to exit Base mode.

## v4 updates (1.8-homestead4)

> ### Mesh networking on a stock DM-32UV — no add-on hardware
>
> **The radios themselves relay for each other, Meshtastic-style, over encrypted DMR.** A farm message, and a voice call through one relay radio, can reach a radio that is out of range of the sender by hopping through the rest of the fleet. No extra mesh board, no LoRa radio.
>
> This is **not Meshtastic**. It does not talk to Meshtastic or LoRa nodes. It is like Meshtastic, but on the DM-32UV you already own.

![Mesh networking on a stock DM-32UV — no add-on hardware](docs/img/homestead4/mesh-hero.png)


The picture is a diagram of one relay hop. The radio screens in it are from the desktop firmware simulator running 1.8-homestead4, with demo radio IDs.

- **Farm Mesh:** Other radios in the fleet pass along encrypted farm data they hear, so a distress, fleet move, waypoint, rally, rekey or similar farm message can get to a radio the sender cannot reach directly. Each radio remembers messages it has already handled, so the same message is not passed around forever. You set a hop limit from 1 to 4 (default 3). A hop limit of 3 lets the message be relayed up to 3 times after the original send. Mesh is **Off** until you turn it on. It relays the encrypted farm data messages, not ordinary DMR text messages and not voice. While EMCON is on, a radio only relays Distress and Duress. **How to open:** **Menu → Farm Tools → Mesh** (OK turns it on or off, Up/Down sets the hop limit).
- **Voice Relay:** One radio you choose records an encrypted DMR call on a farm channel, up to 8 seconds, and sends it again after the call ends, re-encrypted with AES. Calls that were already relayed are not relayed again, so voice gets one relay hop, not a chain. Only encrypted calls from your fleet are relayed. The screen says to enable it on 1 relay radio only. Voice Relay is **Off** until you turn it on. **How to open:** **Menu → Farm Tools → Voice Relay**.
- **Smart Relay Pick / Reach:** Shows each fleet radio as heard directly, heard through another radio, or not reachable, using neighbor beacons. When a directed farm message needs a relay, the radio picks one, preferring a parked relay or a base relay, and skipping a candidate under 20% battery. If no receipt comes back, it tries again, up to 3 tries. **How to open:** **Menu → Farm Tools → Reach / Relay** (OK sends a beacon).
- **Parked Relay and Base Relay:** A radio left sitting still can become a relay for the fleet. Parked Relay can ask first (10 seconds, then it accepts), switch on by itself, or be turned on by hand, and it drops out if the radio starts moving. Base Relay is the permanent version for a radio left at the house or shop. On Base Relay, key **1** turns on a VHF ↔ UHF bridge, so farm data heard on one band is sent again on the other, and a Voice Relay call can be sent out on the opposite band. Key **2** turns on a watch for the NOAA 1050 Hz alert tone. A parked or base relay can pass mesh data along even if Farm Mesh is switched off on that radio. **How to open:** **Menu → Farm Tools → Parked Relay** (Up/Down picks the mode, including BASE).

![Homestead v4 feature screens](screenshots/homestead4-features.png)

All screenshots and clips in this section are from the desktop firmware simulator running 1.8-homestead4, not on-air camera footage. Radio IDs shown are demo IDs.

### Fleet security

- **Fleet Go Dark:** Sends an encrypted command that puts the fleet into EMCON, or brings it back. **OK** sends Go Dark, **\*** sends a silent Go Dark that asks for no acknowledgements, and **#** sends Go Light. The screen shows which radios confirmed. Up/Down can set a daily dark window by the hour. **How to open:** **Menu → Farm Tools → Fleet Go Dark**.
- **Key Rotation and OTA Rekey:** Keeps a small keyring and can hand the fleet a new AES key over the air. The new key is committed only after every targeted radio acknowledges, and **#** aborts safely before that commit. After a switch, the previous key is still accepted for 24 hours. Optional rotation can be every 7, 14, 30 or 90 days, and is Off by default. Keys are never shown on the screen, only a short fingerprint. **How to open:** **Menu → Farm Tools → Rekey**.
- **Lost-Radio Stun / Wipe:** The commander radio can stun a lost radio (PIN lock, transmit disabled), wipe its keys and farm secrets, or mark it untrusted or trusted again. A wipe clears the AES keys, waypoints, geofence, duress PIN and farm logs. It leaves the channels and the firmware in place. Only the radio you mark as commander can send these commands, and each radio only accepts them from the Private Call contact you choose as commander. Until a commander is chosen, remote commands are refused. Hold **#** for 3 seconds on this screen for a local panic zeroize. **The default Stun PIN is 1234. Change it** with key **1** before you rely on it. **How to open:** **Menu → Farm Tools → Stun / Wipe**. Key **2** marks this radio as the commander. Key **3** picks which contact is the commander.

### Reliability fixes

- **GPS stays read while the radio is busy:** Follow-up to upstream WaveX PR #287, so GPS data is read on the 2 ms timer.
- **Digital voice audio:** Upstream WaveX PR #294: digital voice playback level, a limiter, and repair of damaged DMR frames.
- **Dual watch zone name:** Upstream WaveX PR #310: the lower Home card shows the zone of the channel it is actually on.
- **Simplex reply clip:** On a direct (simplex) call, the receive timing is released as the last burst goes out, so the start of the reply is less likely to be cut off.
- **AES fade at the start of a call:** If the first voice bursts are lost in a fade, later encrypted audio can still decrypt instead of staying garbled.
- **Stuck-PTT detector:** If the radio has been transmitting with no speech for about 10 seconds, it shows **PTT STUCK?** and unkeys about 3 seconds later unless speech or a key press comes. On by default. Turn it off with key **7** on the Parked Relay screen.
- **Transmit fixes for the FD6818 and FD6818B:** Transmit audio stays muted until the synthesizer locks, and split versus simplex transmit is handled for the newer RF section (upstream WaveX issues #314, #317 and #302).
- **Fixed position for a base radio:** With key **6** on the Parked Relay screen, a base radio with no live GPS fix can answer with the saved Home waypoint, marked as a fixed position. Off by default.

### Everyday

- **Rally Recall:** Sends the fleet to a saved point, with an optional countdown of 5, 10 or 15 minutes. Radios acknowledge, then report Moving and Arrived (within 30 m). The sender sees a board of **--**, **ACK**, **MOV** and **ARR**. **#** sends Stand Down. **How to open:** **Menu → Farm Tools → Rally Recall**.

![Rally Recall board](docs/img/homestead4/rally-board.png)

- **Missed-Call Badge:** Keeps the last five missed DMR calls. Home shows the latest missed caller and how long ago, and the LED flashes green twice every 3 seconds while a missed call is unseen. Hold **OK** on Home for 0.7 seconds to open the list. **PTT** talks back to the selected caller on that channel. **OK** replays the call if it is still in Voice Replay. The list is kept in RAM and is lost when the radio is turned off. **How to open:** **Menu → Farm Tools → Missed Calls**, or hold **OK** on Home.

![Missed-call badge on Home](docs/img/homestead4/home-missed-badge.png)

- **GPS Check:** Puts **GPS?** on Home when a position jump would need more than 120 mph, when a stationary radio loses its fix, or when GPS time disagrees with the radio clock by more than 5 seconds. While it is showing, the radio uses the last good position. On by default. **How to open:** **Menu → Farm Tools → GPS Check**.

![GPS? flag on Home](docs/img/homestead4/gps-flag.png)

- **Fleet Check:** Compares farm channel settings with the other radios: frequency, color code, timeslot, encryption on or off, and a short fingerprint of the key. The key itself is not sent. A mismatch shows up as a line such as **R3: VH1 cc differs**. Both radios need this version or later to exchange the reports. On by default. **How to open:** **Menu → Farm Tools → Fleet Check**.

![Fleet Check](docs/img/homestead4/fleet-check.png)

- **VOR and Games removed:** The VOR screen and the Games menu are no longer in this firmware.

## v3 updates (1.8-homestead3)

Eight new field and farm tools have been added to **Menu → Farm Tools**, along with faster menu navigation (**Farm Tools** now sits right under **Zone** in the main menu, **Back** returns to the Farm Tools list, and live screens no longer flicker).

- **Fleet Move:** Sends an encrypted move command on your current DMR channel so every radio that hears it switches to your backup channel together (for example, VHF1 to UHF1). The sender waits 5 seconds, shows which radios acknowledged, and then switches itself. **How to open:** **Menu → Farm Tools → Fleet Move** (or assign Fleet Move to a side key).
- **RFI / Jam Watch with one-tap hop:** Samples the idle noise floor on your DMR channel and raises an **RF JAM / RFI!** alert if strong interference sits on the channel for 8 seconds with no valid DMR sync—handy when grain dryers, VFDs, or fence chargers swamp a channel. Press **#** to hop to the next channel in your band cycle. **How to open:** **Menu → Farm Tools → RFI Watch** (OK toggles on/off, Up/Down adjusts threshold, **#** hops).
- **Speed Watch and session max log:** Watches your GPS speed against a limit you pick (10 to 45 mph). If a radio stays over the limit for 10 seconds, it beeps locally, logs the session top speed with time and grid square, and sends one short alert to the designated parent radio. **How to open:** **Menu → Farm Tools → Speed Watch**.
- **Range HOT / COLD with firing-fan alarm:** Marks a shooting range **HOT** across the fleet with a red banner and tracks which radios have pressed **OK** to acknowledge. You set the firing direction, distance (0.25 to 2.0 mi), and fan width (±15°, ±30°, or ±45°); any team radio whose GPS enters that fan triggers an **IN FIRING FAN!** alarm on both the walker's radio and the shooter's radio until you call **COLD**. **How to open:** **Menu → Farm Tools → Range HOT/COLD** (or assign Range HOT/COLD to a side key).
- **EMCON (Go Dark):** Turns off everything the radio would transmit or light up on its own—auto-replies, ACKs, GPS pings, beacons, echo, roger beeps, LEDs, and tones—so the radio only listens until you turn it back off. Manual PTT and Distress still work, and the setting resets on reboot. **How to open:** **Menu → Farm Tools → EMCON (Go Dark)** (or assign EMCON to a side key).
- **GPS-time synced channel rotation:** Steps all team radios through your four farm channels together on a shared schedule (every 5, 10, 15, or 30 minutes) calculated from GPS UTC time and your AES-256 key, with no move command transmitted over the air. It waits if a call is in progress, and Fleet Move or a Jam Hop automatically turns rotation off so nobody gets left behind. **How to open:** **Menu → Farm Tools → Ch Rotation**.
- **Duress code (covert distress):** Lets a radio send a silent, encrypted distress alert with GPS without showing an alarm on the sender's screen. You can trigger it either by holding **1** on the Status Ping screen (which looks like a normal **COPY** to anyone watching) or by entering a separate 4-digit Duress PIN on the lock screen; the rest of the fleet gets a red **DURESS** banner marked **COVERT - DO NOT ACK**. **How to open:** **Menu → Farm Tools → Duress PIN** to set or clear the 4-digit PIN, or hold **1** inside **Menu → Farm Tools → Status Ping**.
- **3-bearing DF Fix:** Helps track down a signal on your channel by combining two or three compass bearings taken from different GPS spots. Type a bearing or use your walking GPS heading, toggle ***** for body-shield null mode (+180°), and the radio solves the likely transmitter distance, bearing, and accuracy in metres—press **#** to save the fix as a waypoint. **How to open:** **Menu → Farm Tools → DF Fix (3-Brg)**.

## v2 updates (1.8-homestead2)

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

**The easiest way is to use the one-click browser installer on our website: [open the installer](https://zorro1978.github.io/DM-32UV-Homestead/#install).**

Takes about 10 minutes. You can't break the radio doing this. The part that lets you reinstall is never touched, so if anything goes wrong you just start over.

**What you need**
- Your Baofeng DM-32UV with a **charged** battery
- The programming cable that plugs into the side of the radio (K-plug)
- A Windows, Mac or Linux computer with **Chrome** or **Edge** (Firefox and Safari won't work)
- Baofeng's own firmware file for the DM-32 (a file ending in `.bin`). The installer pulls the digital voice part out of it, because we're not allowed to include that part ourselves.

**Step 1: Download two files**
From the [Releases page](https://github.com/zorro1978/DM-32UV-Homestead/releases/latest), download `dm32uv-homestead-v1.8-homestead9-installer.html` and `dm32-backup.html`. Save both somewhere easy to find, like your Desktop.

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
1. Double-click `dm32uv-homestead-v1.8-homestead9-installer.html` so it opens in Chrome or Edge.
2. Under **1. Choose what to install**, keep **WaveX 1.8-homestead9** picked, then choose your Baofeng `.bin` file.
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
python3 tools/make_flasher.py 1.8-homestead9   # -> build/wavex-dm32-installer.html
make sim                                  # desktop simulator
make test                                 # upstream WaveX tests on the PC
```

Homestead host tests are in [tests/homestead](tests/homestead); the build commands are in [tests/homestead/BUILD.md](tests/homestead/BUILD.md).

## Warning: known exploits in Baofeng's stock DM-32UV firmware

**1. Remote takeover over the air.** Security researchers published in December 2026 that the stock firmware puts received DMR data messages back together in a fixed-size buffer without checking their length. A specially crafted DMR data transmission can overflow it and run the attacker's own code on the radio. The radio only has to be on and listening on that channel: no cable, and the owner does not press anything. A separate route uses a malformed APRS position packet. Demonstrated effects include taking over the screen, keying the transmitter, a covert hot mic that transmits the radio's live microphone, and rewriting part of flash so a change survives power-off. The vulnerable code was found in every stock image checked, including `L01.048`, `049` and `NRFB.050`; working exploits have been shown on `032` and `049`. There is no CVE, no response from Baofeng and no patch. Details: [independent verification write-up](https://github.com/RegulusArms/BaoFengMemoryCorruption/blob/main/WHITEPAPER-verification.md).

**2. Encryption that repeats itself.** Older stock firmware sent the same IV on every AES-256 transmission, so the same keystream was reused and roughly 30 recorded calls were enough to recover it and listen without the key. It was shown fixed on the Taiwan `049` build; other stock versions, including `L01.048`, have not been tested on the air, and Baofeng has never acknowledged the bug. Details: [RadioReference thread](https://forums.radioreference.com/threads/dm-32uv-aes-256-constant-iv-bug-verified-fixed-in-firmware-049-on-air-test-36-captures.500405/).

**What this means for Homestead.** Homestead replaces Baofeng's DMR and APRS code completely and only takes the digital voice codec from Baofeng's file, so the stock reassembly bug above is not in Homestead. Homestead sends a new random IV on every encrypted call.

## License and attribution

DM-32UV Homestead Firmware is free software under the **GNU General Public License v3.0 or later**. See [LICENSE](LICENSE).

- Derived from **WaveX for the Baofeng DM-32**, <https://github.com/uv32-wavex/wavex-dm32> (WaveX 1.8). All upstream copyright notices are kept.
- Third-party parts keep their own notices, as listed in the upstream README: [docs/README-wavex-upstream.md](docs/README-wavex-upstream.md#license).
- Under GPL-3.0 you may use, modify and redistribute this firmware, including commercially, as long as you pass on the source under GPL-3.0 and keep the notices. If you distribute a binary or a pre-flashed radio, you must also provide the corresponding source.

## As-is / experimental

This firmware is **experimental and provided as-is, with no warranty**, as stated in GPL-3.0. It is a fork, not a WaveX release. **You assume all responsibility for RF operation and for licensing and regulatory compliance** when you install or transmit with it. Back up your radio before installing.
