# PS3 In-Game Music Streaming - v1.0.0

> [!CAUTION]
> # <span style="color:#e63946;">⚠️ CRITICAL DISCLAIMER & HARDWARE NOTICE</span>
>
> <span style="color:#e63946;">**ALL TESTS HAVE BEEN CONDUCTED EXCLUSIVELY ON MY SPECIFIC CONSOLE CONFIGURATION (PS3 SUPER SLIM, HFW / PS3HEN 4.93) WITH NO OTHER ACTIVE PLUGINS AND WITHOUT WEBMAN. ANY OTHER SETUP OR CONFIGURATION THAT EXPERIENCES ISSUES IS STRICTLY OUTSIDE MY RESPONSIBILITY AND WILL NOT BE ADDRESSED.**</span>
>
> <span style="color:#e63946;">**ANY AND ALL ISSUES OR BUG REPORTS MUST BE SUBMITTED DIRECTLY VIA GITHUB ISSUES. FROM NOW ON, ANY REQUESTS FOR HELP OR SUPPORT ON REDDIT WILL BE STRICTLY IGNORED.**</span>
>
> <span style="color:#e63946;">**I ACCEPT ABSOLUTELY NO RESPONSIBILITY FOR WHAT YOU DO TO YOUR CONSOLES. YOU ARE FULLY CONSCIOUS AND AWARE OF YOUR OWN ACTIONS. PROCEED AT YOUR OWN RISK.**</span>

[![Platform](https://img.shields.io/badge/Platform-PS3_CFW-orange.svg)]()
[![Tested Firmware](https://img.shields.io/badge/Tested%20on-Evilnat%204.93%20CEX-success.svg)]()
[![iPhone](https://img.shields.io/badge/iPhone-AirPlay%20%7C%20DLNA-blue.svg)]()
[![Android](https://img.shields.io/badge/Android-DLNA-blue.svg)]()

**AirPlay and DLNA music receiver for the PS3. Stream music from your phone while you play.**

Pick a song on your iPhone or Android phone and it plays on the PS3, in the XMB or in the middle of a game. In games that support the PS3's own background music, the game's music goes silent and the sound effects stay. You choose songs and set the volume on your phone.

![PS3 In-Game Music Streaming on the PS3](docs/screenshot.png)

| Your phone | Works with |
|---|---|
| iPhone | **AirPlay** and **DLNA** |
| Android | **DLNA** |

---

## 🌟 Key Features

* **AirPlay**: Works from an iPhone (AirPlay 1), using the normal AirPlay button in music apps.
* **DLNA**: Works from any app that can send music to a DLNA player, on iPhone and Android.
* **XMB and Games**: Music plays in the XMB and in games.
* **Game Music Off**: Turns the game's own music off while yours plays, and keeps the sound effects. This works only in games that support the PS3's own background music.
* **Now Playing**: Shows "Now Playing: Track - Artist" when the song changes.
* **Automatic Pause and Resume**: Pauses when a game starts or ends, then continues by itself. Songs continue where they stopped. Live streams continue with what is on air now.
* **Volume Control**: Set the volume from the phone.

---

## 📋 Requirements

* A PS3 with custom firmware that can load VSH plugins, for example Cobra with webMAN MOD. Tested on Evilnat 4.93 CEX.
* The PS3 and the phone on the same home network.

---

## 🚀 Installation Guide

The ready-made plugin is on the Releases page and in the [`ps3_ready/`](ps3_ready/) folder.

### Step 1: Copy the File to the Console

Copy `ingame_music_streaming.sprx` to the PS3, for example to:

```text
/dev_hdd0/plugins/ingame_music_streaming.sprx
```

### Step 2: Load the Plugin

1. In a browser, open webMAN MOD's plugin page and load the plugin:
   ```text
   http://<PS3 address>/vshplugin.ps3mapi
   ```
2. Wait for the message **"In-Game Music Streaming ready (AirPlay + DLNA)"**.
3. Closing the webMAN page is recommended. It uses memory that the plugin and the game need, so the music may stutter.

### Step 3: Play Music

* **AirPlay (iPhone)**: Open your music app, tap the AirPlay button and choose **PlayStation 3**.
* **DLNA (iPhone and Android)**: Open any DLNA-compatible music app, choose **PlayStation 3** as the player and start a song.

If both are used, the one that started last plays.

---

## 🎵 Supported Formats

| Source | Formats |
|---|---|
| AirPlay | Any music your iPhone can send over AirPlay |
| DLNA | FLAC and AAC |

---

## ⚠️ Known Limits

* **Music pauses for about 10 seconds after you quit a game**, to leave memory free for the PS3. **It continues by itself**, so there is no need to select the PS3 again. If a game starts while the plugin is loaded, the pause is at least 10 seconds, and up to about 30 while memory is low. In recorded game starts, memory was back after 8 to 11 seconds.
  * **Songs over DLNA** continue where they stopped. The app is told that the song is paused.
  * **Songs over AirPlay** continue close to where they stopped, but a short part may be repeated or skipped: the PS3 presses pause on the phone, and play when it is ready. If the phone does not take the pause, the PS3 tries again for about 2.5 seconds. If that fails too, the phone keeps playing silently and you miss that part. If the phone does not answer when the music should continue, the PS3 keeps trying for about a minute.
  * If you pause the music on the phone during this time, the PS3 may still start it again.
* Tested with iOS 27.
* The PS3 may not be found on guest networks, or on routers that keep devices apart.

---

## 🛡️ Troubleshooting

| Problem | Try this |
|---|---|
| PlayStation 3 is not in the list | Check that both devices are on the same network, then close the app completely and open it again |
| "Music Streaming: only AAC, FLAC and WAV for now" | The song is in a format the plugin cannot play. Choose another format or quality in the app |
| "Music Streaming: could not play this track" | Start the song again. If it keeps failing, look at the log |
| The music stops when you quit a game | Wait about 10 seconds without touching the phone |
| The music keeps pausing | Close all webMAN pages in your browser |
| The sound is quiet | Raise the volume on the phone or in the app |

> [!NOTE]
> **Log file:** `/dev_hdd0/tmp/ps3dlna.txt`. It contains song names, links to the songs you played and your PS3's network address.

---

## 🛠️ Building from Source

### Prerequisites

* `clang` with the PowerPC target
* Python 3

There is no PS3 toolchain: `sfoedit/cc.py` and `plugin/prx.py` turn clang's output into a PS3 module.

### Build Steps

1. The AirPort Express key is not included. Save it as `airplay/airport_key.pem`, then create `plugin/airkey.h`:
   ```bash
   cd plugin
   python3 mkkey.py
   cd ..
   ```
2. Build the plugin. This creates `plugin/ingame_music_streaming.prx`:
   ```bash
   sh build.sh
   ```
3. Sign the file as a VSH plugin (`.sprx`), for example with scetool. `plugin/sign.py` shows the settings used for the release; its paths have to be adapted.

---

## 📜 Credits and Legal Notes

* The AAC code tables come from FFmpeg (LGPL 2.1 or later).
