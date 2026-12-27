# Plex Now Playing for the Waveshare ESP32-S3-Touch-LCD-3.49

A small desk or TV-side display that shows what one Plex user is watching or listening to, with a
progress bar across the top.

![The display in a blue case, showing an episode 10 minutes in, with 47 minutes left](docs/photo.jpg)

- Title, episode or artist, time played and time left, updated every 2 seconds
- Set up from your phone: no code to edit and no Plex token to look up
- Finds your Plex server by itself
- Tap to dim, and automatic dimming when nothing is playing

> **For the V2 board only.** V2 has "Rev1.1" printed on the circuit board. Do not flash this on a
> V1 board: the backlight and screen reset are wired to different pins there.

## You need

- A Waveshare ESP32-S3-Touch-LCD-3.49 **V2** and a USB-C data cable
- 2.4 GHz Wi-Fi
- A Plex Media Server, and the sign-in of the account that **owns** it. Plex shows sessions only
  to the owner. The user you follow can be anyone on that server.

## Install

Flashing replaces whatever is on the board. To be able to go back, save a full copy first:

    pip install "esptool<5"
    esptool.py --chip esp32s3 read_flash 0 0x1000000 backup.bin

Writing `backup.bin` back at address `0x0` restores it. Keep that file private: it can contain your
Wi-Fi password.

1. Download [`plex-now-playing.bin`](firmware/plex-now-playing.bin): open it here, then press the download button.
2. Plug the board in, then open https://espressif.github.io/esptool-js/ in Chrome or Edge. Press
   Connect and pick the board (usually "USB JTAG/serial debug unit"). If it does not connect, hold
   BOOT, press RESET once, let go of BOOT, then try again. The buttons are on the back.
3. Set the flash address to `0x0`, choose the file and press Program.
4. Unplug the board and plug it in again.

Or from a terminal: `esptool.py --chip esp32s3 write_flash 0x0 plex-now-playing.bin`

**Updating:** write [`plex-now-playing-update.bin`](firmware/plex-now-playing-update.bin) at
`0x10000` instead. That keeps your Wi-Fi and Plex sign-in.

The files in `firmware/` are version 1.0.0. That exact build has been tested in an emulator, not on a
board. Its screen, touch and dimming code is the same as in an earlier build that runs on a V2 board.

## Set up

1. Scan the QR code on the display to join its own Wi-Fi. The setup page should open by itself; if
   not, open http://192.168.4.1.
2. Enter your Wi-Fi network and the Plex user to follow, as the name appears in Plex, then save.
3. The display shows a four-character code. Enter it at https://plex.tv/link, signed in as the
   account that owns the server.

## Use

| Action | Result |
|---|---|
| Tap the screen | Brightness 100, 40, 10 percent |
| Hold BOOT for 3 seconds | Setup page: Wi-Fi, Plex user, server address, brightness, picture upside down, sign out |
| Hold PWR for 2 seconds | Switch off, on battery only |

The screen dims after a minute with nothing playing. Playing something or tapping brightens it.

Playing is orange and paused is gray (rendered on a PC):

![Two example screens: an episode playing and a film paused](docs/screens.png)

## If something is wrong

| The display says | Try |
|---|---|
| Can't join Wi-Fi | Check the password, and that the network is 2.4 GHz. Hold BOOT to change it. |
| Nothing playing, but something is | Check the Plex user's name on the setup page. |
| No Plex server on this account, or Plex refused access | Sign out on the setup page, then sign in as the server's owner. |
| Can't reach the Plex server | Enter its address on the setup page, such as `http://192.168.1.10:32400`. |

## Privacy and security

The display talks only to plex.tv and your own Plex server. The Wi-Fi password and Plex token are
stored **unencrypted** on the board. Before giving it away, run
`esptool.py --chip esp32s3 erase_flash`, and remove the display from your account's authorized devices in
Plex. If the server can't be reached over HTTPS on your network, the display uses plain HTTP there.

## Limits

- Letters are Latin only. Titles in other scripts, such as Japanese or Cyrillic, show missing characters.
- Follows one user. If they play on several devices, it shows one that is playing before a paused one.

## Build

With ESP-IDF v5.5:

    idf.py set-target esp32s3
    idf.py build flash monitor

`idf.py flash` keeps the saved settings. `test/run.sh` tests the Plex parsing on a PC.

| File | Contents |
|---|---|
| `main/main.c` | Start-up, buttons, taps, dimming, polling |
| `main/plex_client.c`, `now_playing.c` | Plex sign-in, finding the server, reading sessions |
| `main/setup_portal.c`, `settings.c`, `network.c` | Setup page, saved settings, Wi-Fi |
| `main/display.c`, `expander.c`, `board.h` | Screen, touch, backlight, pins |
| `main/ui.c` | Screen layout |

## Credits and license

Licensed under [Apache-2.0](LICENSE). Pins, panel start-up and touch reading are adapted from
[Waveshare's examples](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-3.49-V2). Fonts are
Montserrat and Font Awesome 5 Free (SIL OFL 1.1). Built with ESP-IDF and LVGL. See
[NOTICE](NOTICE) for details. The code was written with Claude, an AI assistant.

This is an unofficial project, not affiliated with or endorsed by Plex or Waveshare.
