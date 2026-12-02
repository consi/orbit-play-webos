# Changelog

The version number is the Orbit Play version that the app is compatible with.

## 0.8.1

First release.

- Remote Play of a jailbroken PS5 on an LG webOS TV, on the home network, without a PSN account.
- Uses the Orbit Play 0.8.1 helper (protocol 3). The app can send the helper to the PS5 and start
  it through Payload Manager or an ELF loader.
- Finds PS5 consoles on the network. Trust code, pairing and the Remote Play PIN are automatic.
- Account setup and restore, with a review before each change.
- 360p to 1080p, 30 or 60 fps, H.264 or HEVC, 5 to 50 Mbps. The TV decodes in hardware.
- DualSense by Bluetooth: buttons, sticks, triggers, touchpad, motion sensors, rumble. Haptics
  play as rumble.
- Start a game when the stream opens. Turn the PS5 off when the stream stops.
- Stream menu (Create + Options, or BACK): PS button, statistics, stop.
- The TV remote can replace the controller for simple navigation.
- The TV stays out of its screen saver during a stream, and uses its Game picture mode.

Known limits: see `README.md`.
