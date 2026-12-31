# Proposed Website Copy — DM-32UV-Homestead Firmware (v1.8-homestead3)

*Draft for approval. Nothing has been published.*

---

## Section: What's new in 1.8-homestead3

Eight new field and farm tools have been added to **Menu → Farm Tools**, along with faster menu navigation (**Farm Tools** now sits right under **Zone** in the main menu, **Back** returns to the Farm Tools list, and live screens no longer flicker).

All screenshots and clips below are recordings from the desktop firmware simulator running 1.8-homestead3, not on-air camera footage.

### Fleet Move
Sends an encrypted move command on your current DMR channel so every radio that hears it switches to your backup channel together (for example, VHF1 to UHF1). The sender waits 5 seconds, shows which radios acknowledged, and then switches itself.
**How to open:** **Menu → Farm Tools → Fleet Move** (or assign Fleet Move to a side key).

### RFI / Jam Watch with one-tap hop
Samples the idle noise floor on your DMR channel and raises an **RF JAM / RFI!** alert if strong interference sits on the channel for 8 seconds with no valid DMR sync—handy when grain dryers, VFDs, or fence chargers swamp a channel. Press **#** to hop to the next channel in your band cycle.
**How to open:** **Menu → Farm Tools → RFI Watch** (OK toggles on/off, Up/Down adjusts threshold, **#** hops).

### Speed Watch and session max log
Watches your GPS speed against a limit you pick (10 to 45 mph). If a radio stays over the limit for 10 seconds, it beeps locally, logs the session top speed with time and grid square, and sends one short alert to the designated parent radio.
**How to open:** **Menu → Farm Tools → Speed Watch**.

### Range HOT / COLD with firing-fan alarm
Marks a shooting range **HOT** across the fleet with a red banner and tracks which radios have pressed **OK** to acknowledge. You set the firing direction, distance (0.25 to 2.0 mi), and fan width (±15°, ±30°, or ±45°); any team radio whose GPS enters that fan triggers an **IN FIRING FAN!** alarm on both the walker's radio and the shooter's radio until you call **COLD**.
**How to open:** **Menu → Farm Tools → Range HOT/COLD** (or assign Range HOT/COLD to a side key).

### EMCON (Go Dark)
Turns off everything the radio would transmit or light up on its own—auto-replies, ACKs, GPS pings, beacons, echo, roger beeps, LEDs, and tones—so the radio only listens until you turn it back off. Manual PTT and Distress still work, and the setting resets on reboot.
**How to open:** **Menu → Farm Tools → EMCON (Go Dark)** (or assign EMCON to a side key).

### GPS-time synced channel rotation
Steps all team radios through your four farm channels together on a shared schedule (every 5, 10, 15, or 30 minutes) calculated from GPS UTC time and your AES-256 key, with no move command transmitted over the air. It waits if a call is in progress, and Fleet Move or a Jam Hop automatically turns rotation off so nobody gets left behind.
**How to open:** **Menu → Farm Tools → Ch Rotation**.

### Duress code (covert distress)
Lets a radio send a silent, encrypted distress alert with GPS without showing an alarm on the sender's screen. You can trigger it either by holding **1** on the Status Ping screen (which looks like a normal **COPY** to anyone watching) or by entering a separate 4-digit Duress PIN on the lock screen; the rest of the fleet gets a red **DURESS** banner marked **COVERT - DO NOT ACK**.
**How to open:** **Menu → Farm Tools → Duress PIN** to set or clear the 4-digit PIN, or hold **1** inside **Menu → Farm Tools → Status Ping**.

### 3-bearing DF Fix
Helps track down a signal on your channel by combining two or three compass bearings taken from different GPS spots. Type a bearing or use your walking GPS heading, toggle ***** for body-shield null mode (+180°), and the radio solves the likely transmitter distance, bearing, and accuracy in metres—press **#** to save the fix as a waypoint.
**How to open:** **Menu → Farm Tools → DF Fix (3-Brg)**.

---

## Section: Every Homestead feature on top of WaveX 1.8

Built on **WaveX 1.8** by the WaveX authors and contributors. Homestead keeps everything WaveX already does and adds the full field and farm suite below. All screens shown are simulator recordings.

### Main Menu & Home Screen Additions
- **Farm Tools right under Zone:** Press **Menu** then **4** to jump straight into Farm Tools, with **Back** returning to the Farm Tools list.
- **Last Talker banner, honest TX power, and Auto-Power:** The Home screen keeps the last caller's name, age, and GPS distance/bearing visible after the call ends, shows the real TX power in use (**L** / **M** / **H**) with an **AUTO** indicator when Link-Margin Auto-Power is active, and flags incoming DMR emergency calls across the full caller row in red.
- **Also on Home and Settings:** **NO KEY** warning on encrypted calls without a matching key, per-channel encryption lock (Force AES / Force Clear), Talk Group and Dual Watch reply hang windows, per-zone last-channel memory, and an idle low-battery beep under 15%.

### Complete Farm Tools Suite (25 Tools)
1. **Voice Replay:** Keeps the last incoming DMR transmission (up to 8 seconds of AMBE+2 audio) in RAM for local speaker playback with zero RF transmit. Open with **0** on idle Home or **Menu → Farm Tools → Voice Replay**.
2. **Battery Diag (Cold-Sag Auto-Stepdown):** Compares idle battery voltage against voltage under transmit load, rates the pack **OK**, **COLD**, or **WEAK**, and automatically steps TX power down (H → M → L) if the pack sags below 6800 mV so your call finishes instead of browning out. Open via **Menu → Farm Tools → Battery Diag**.
3. **Fleet Guard:** On encrypted channels, only answers farm data messages that decrypt cleanly under AES-256 and come from your Private Call contacts. Counts unauthorized and repeated-IV (replay) traffic in the Activity Log. Open via **Menu → Farm Tools → Fleet Guard**.
4. **RFI Watch:** Monitors the idle noise floor for interference and provides one-tap **#** cross-band hopping. Open via **Menu → Farm Tools → RFI Watch**.
5. **Live Homing (DMR & UV-32 FM TEXT):** Locks onto a moving team radio—either a DM-32UV over encrypted DMR or a UV-32 over FM TEXT—and shows a large direction arrow with distance, speed, heading, and fix age, chiming inside 50 m. Open via **Menu → Farm Tools → Live Homing** or press **6** in Contacts / Talk Group.
6. **Link Check:** One-tap AES-256 probe that checks whether another radio can hear you and returns both signal levels, motion, and battery percentage with no audio on the other end. Open via **Menu → Farm Tools → Link Check** or press **5** in Contacts / Talk Group.
7. **Geofence:** Alerts when a tracked radio enters or leaves a set radius (0.25 to 5.0 mi) around your current spot, a saved waypoint, or your moving position. Open via **Menu → Farm Tools → Geofence**.
8. **Breadcrumbs:** Keeps the last 5 GPS positions and signal levels for up to 4 team radios and shows which way each one is moving. Open via **Menu → Farm Tools → Breadcrumbs**.
9. **Distress:** Hold **OK** for 2 seconds to force high power and broadcast an encrypted GPS distress burst every 30 seconds until acknowledged or cancelled. Open via **Menu → Farm Tools → Distress**.
10. **Waypoints & Send Pin:** Save up to 6 GPS spots on the radio, get bearing/distance guidance back to any of them, and send a saved pin to another radio as an encrypted waypoint. Open via **Menu → Farm Tools → Waypoints**.
11. **Daylight:** Calculates local sunrise, sunset, and last light (civil twilight) completely offline from your GPS position and date. Open via **Menu → Farm Tools → Daylight**.
12. **Echo Test:** Leave a base or house radio armed in Echo Test and key up from the field; it replies with the signal level you were heard at so you can check coverage solo. Open via **Menu → Farm Tools → Echo Test**.
13. **Night Mode:** Dims the backlight and softens chimes manually or automatically after sunset (Distress alarms still sound at full volume). Open via **Menu → Farm Tools → Night Mode**.
14. **Activity Log:** Keeps the newest 8 missed calls, status pings, alerts, and Fleet Guard events with distance and signal level, and lets you send a quick **COPY** reply. Open via **Menu → Farm Tools → Activity Log**.
15. **Check-In Watch:** Watches a chosen radio on a 15, 30, or 60 minute timer; any voice call or GPS reply resets the clock, and a missed check-in raises a local alert. Open via **Menu → Farm Tools → Check-In Watch**.
16. **Coverage Map:** Logs VHF and UHF signal levels across 8 compass sectors around your property so you can see which band works best in each direction. Open via **Menu → Farm Tools → Coverage Map**.
17. **Find Radio:** Triggers a 60-second locating beacon on a misplaced radio and shows a live RSSI meter with rising-pitch beeps as you get closer. Open via **Menu → Farm Tools → Find Radio**.
18. **Status Ping:** Sends a one-key encrypted **COPY**, **ON MY WAY**, or **CALL ME** message with your GPS position, speed, and heading attached. Open via **Menu → Farm Tools → Status Ping**.
19. **Fleet Move:** Coordinated encrypted channel switch across the fleet with live ACK tracking. Open via **Menu → Farm Tools → Fleet Move**.
20. **Speed Watch:** GPS speed limit monitor, session top-speed log, and parent radio alert. Open via **Menu → Farm Tools → Speed Watch**.
21. **Range HOT/COLD:** Fleet-wide live-fire status banner, ACK tracking, and GPS firing-fan intrusion alarm. Open via **Menu → Farm Tools → Range HOT/COLD**.
22. **EMCON (Go Dark):** One-switch receive-only silent mode that suppresses all automatic transmissions, LEDs, and beeps. Open via **Menu → Farm Tools → EMCON (Go Dark)**.
23. **Ch Rotation:** Automatic GPS-UTC synced channel rotation across your four farm channels. Open via **Menu → Farm Tools → Ch Rotation**.
24. **DF Fix (3-Brg):** Two- or three-bearing signal triangulation with live RSSI meter and waypoint save. Open via **Menu → Farm Tools → DF Fix (3-Brg)**.
25. **Duress PIN:** Covert 4-digit unlock PIN and hidden Status Ping trigger for silent distress alerts. Open via **Menu → Farm Tools → Duress PIN**.

---

## Section: Coming soon: UV-32 Homestead

**Coming soon: UV-32 Homestead.** A companion Homestead firmware for the analog Baofeng UV-32 is currently in private field testing. It will be posted here once testing is finished.
