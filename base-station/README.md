# Homestead Base Station 1.0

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

## What it does

- Shows the base radio status: channel, frequency, activity, signal, battery voltage and GPS fix.
- Reads DMR text messages from the base radio and can send a plain-text message after you confirm it.
- On firmware with the extended PC link, it can address a radio ID or talkgroup directly, show fleet cards (battery, signal, last heard, and a shared position when one was received), and read the radio contact list.
- Lets you draw geofence boundaries on a local coordinate map and, when the connected radio supports PC geofences, push those boundaries to that radio over the cable.
- Builds a coverage map from the uplink signal the base radio heard.
- Estimates battery runtime from voltage history and can warn before a low battery.
- Keeps a searchable log of calls the base radio heard, when the firmware provides that log.
- Can read the user-channel area and save a verified backup. It does not write the codeplug.

## Requirements

- Windows 10 or Windows 11, with Microsoft Edge or Google Chrome.
- A K-plug programming cable.
- A Baofeng DM-32UV running DM-32UV-Homestead firmware 1.8-homestead7 or newer for the extended features.
- Stock WaveX 1.8 can be used for basic status and messages. Extended tabs stay hidden, and the app says those features are not supported by this firmware.

The app identifies features by asking the radio, not by trusting the version name alone. The public homestead7 identity reply is cut to 24 bytes (`WAVEX DM-32 1.8-homestea`). That is expected, and the extended features still turn on when the radio answers the read-only checks.

## Install and run

Use either download:

1. `Homestead-Base-Station-1.0.exe` — double-click it. It opens the app in Edge or Chrome.
2. `Homestead-Base-Station-1.0.html` — open that file in Edge or Chrome.

The exe is not code-signed. If Windows SmartScreen appears, choose **More info**, then **Run anyway**.

The zip contains the exe, the HTML file, this README and the GPL-3.0 license.

## Connect

1. Power the base DM-32UV on normally.
2. Set the cable mode on the radio to PC link.
3. Connect the K-plug cable to the radio and the PC.
4. Close any other program that might be using the serial port.
5. Open Homestead Base Station and choose **Connect**. Pick the cable's serial port.
6. Put the base radio on an idle DMR channel before sending a message.

Disconnect before using the radio's own PTT. Serial polling can briefly interfere with manual transmit.

## Features

**Dispatch.** Read the messages stored on the base radio. Type a reply, or pick a saved phrase, and confirm before anything is sent. Directed send to a chosen ID or talkgroup is available only when the extended PC link is detected.

**Fleet and map.** Fleet cards and the shared-position plot use reports the base already received. They are not live tracking requests.

**Geofences.** Draw polygons or circles on the offline coordinate map, assign them, and review enter/exit advisories from cached positions. Pushing boundaries writes only the geofence data on the connected radio, and only after you inspect it and confirm. Offline planning works without a radio.

**Contacts.** Read the contact list from a radio with the extended PC link. The local address book stays on this computer.

**Channels and backup.** Read programmed zones and channels, and export a verified copy of the user-channel area. This is not a full codeplug backup.

**Call log.** Lists calls the base heard, with search and a busiest-hours view, when the firmware supports the call-log read.

**Coverage and battery.** The coverage overlay uses uplink RSSI samples tied to positions the base received. Battery percentage and runtime are estimated from voltage.

**Demo.** The Demo button runs a simulation. It does not open the serial port or transmit.

## Limits

- Coverage is the uplink signal the base radio heard, not what a handheld heard.
- Battery percent is estimated from voltage.
- The call log is the last 32 calls held in the radio's RAM. It is lost when the radio loses that memory, and it is not a permanent archive unless you export it.
- Shared positions do not include a fix timestamp, so their age is unknown.
- A send confirmation means the radio accepted the request. It is not a delivery receipt.
- The app is offline. It has no accounts and does not upload your data.
- Do not rely on it for emergency communications.

## License

Homestead Base Station is licensed under the GNU General Public License v3.0. See LICENSE.

It is part of DM-32UV-Homestead, an independent fork of [WaveX 1.8](https://github.com/uv32-wavex/wavex-dm32). It is not an official WaveX release.
