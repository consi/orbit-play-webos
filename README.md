# Orbit Play for LG webOS

[Orbit Play](https://github.com/saawant12/orbit-play-ps5) client for LG webOS TVs. It streams a
jailbroken PS5 to the TV over PS Remote Play.

It talks to the Orbit Play helper on the PS5 (protocol 3, version 0.8.1) and can start the helper
for you. A DualSense paired with the TV over Bluetooth is supported.

![The main menu of Orbit Play on the TV](docs/home.jpg)

## Requirements

| Item | Requirement |
| --- | --- |
| TV | LG webOS 5 or later, with root access (webosbrew) and SSH. Tested on webOS 10 (OLED C5). |
| PS5 | Jailbroken, with Payload Manager or an ELF loader |
| Network | The TV and the PS5 on the same home network. Ethernet is best. |
| Computer (to build) | Docker (arm64), [mise](https://mise.jdx.dev), `gh`, `git` |

## Install a release

Get the files from the [latest release](https://github.com/consi/orbit-play-webos/releases/latest).

- With webOS Dev Manager or `ares-install`: install the `.ipk` file. `SHA256SUMS` contains its
  checksum.
- With webOS Homebrew Channel tools: use the manifest,
  `https://github.com/consi/orbit-play-webos/releases/latest/download/io.github.consi.orbitplay.manifest.json`.

## Build and install

1. Put the address of your TV in `mise.local.toml`. Git ignores this file.

   ```toml
   [env]
   TV = "192.168.1.50"
   ```

2. Install the tools and the dependencies. Do this one time.

   ```sh
   mise install
   mise run setup
   ```

3. Build the app, install it on the TV, and start it.

   ```sh
   mise run deploy
   ```

## Tasks

| Command | Result |
| --- | --- |
| `mise run setup` | Gets the build image, the webOS SDK, the dependencies and the TV libraries |
| `mise run test` | Runs the unit tests on your computer |
| `mise run build` | Compiles the app for the TV |
| `mise run check` | Makes sure that the app uses only functions that are known to be on a TV |
| `mise run check-tv` | Does the check against the libraries of your TV, and updates `tests/tv-symbols.txt` |
| `mise run package` | Makes the `.ipk` file, `SHA256SUMS` and the Homebrew Channel manifest in `dist/` |
| `mise run release` | Does `test`, `check` and `package` |
| `mise run install` | Installs the `.ipk` file on the TV |
| `mise run launch` / `close` | Starts or stops the app on the TV |
| `mise run deploy` | Does `test`, `check`, `package`, `install` and `launch` |
| `mise run log` / `follow` | Shows the app log from the TV |
| `mise run screenshot` | Saves an image of the TV screen in `dist/` |
| `mise run clean` | Removes the build output |

GitHub Actions does `mise run release` for each push. A version tag, for example `0.8.1`, also
publishes the release. The tag must be the same as the version in `appinfo.json`.

## Use

1. Start the jailbreak on the PS5. Open Payload Manager or the ELF loader.
2. On the TV, open **Console setup**. Select your PS5, or enter its address.
3. Select **Start helper on PS5**.
4. Enter the six-digit trust code that the PS5 shows.
5. Select **Pair with PS5**.
6. Select **Start playing**.

| Control | Function |
| --- | --- |
| D-pad, or the arrows on the remote | Move |
| ✕, or OK | Select |
| ○, or BACK | Go back |
| Left / Right in **Playback** | Change a setting |
| Create + Options, or BACK, while you play | Open the stream menu |
| Create + Options in **Controller** | Go back. All other buttons only show their state. |

While you play, the app holds Create and Options for 120 ms before it sends them to the PS5. Thus
the PS5 does not see one half of Create + Options.

## Latency

Measured on an OLED C5 with a wired PS5, 1080p, 60 fps:

| Part | Time |
| --- | --- |
| Network round trip | 1 ms |
| A video frame in the app, from the network to the TV decoder | 0.1 ms to 0.2 ms (maximum 2 ms) |
| Frames that wait in the TV decoder | 0 to 1 |
| Button to changed picture data from the PS5 | 90 ms to 100 ms |

The last value is the response time of the PS5. It is the same for all resolutions and for both
codecs. To keep the TV fast, the app selects the Game picture mode while a stream shows.
**Statistics while playing** shows these values during a stream.

## Structure

| Directory | Contents |
| --- | --- |
| `src/core` | Log, JSON, HTTP, small utilities. No platform code. |
| `src/platform` | TV video and audio (NDL), controller (evdev), Luna bus, screen saver, picture mode, libchiaki glue |
| `src/net` | Helper protocol, helper loader, PS5 discovery |
| `src/media` | The Remote Play session, and a change to HEVC frames for the TV decoder |
| `src/app` | Event loop, saved data, connection flow |
| `src/ui` | Drawing, widgets, one file for each screen |
| `tests` | Unit tests for `core`, the saved data and the HEVC change. The list of TV functions that the app uses. |
| `scripts`, `cmake`, `docker` | Build, package and TV tools |

## Design rules

- Video and audio go to the TV decoder on their own threads. The network thread does not wait.
- The controller thread sends each change to the PS5 immediately.
- The stream threads have a higher priority than the user interface.
- The app draws a frame only when the screen changes.
- Each message shows in a notice box. An error tells you the next step.
- The app asks before it does an action that you cannot undo.
- The app stops the TV screen saver only while a stream shows.
- The app selects the Game picture mode of the TV while a stream shows. Then it selects your mode again.
- The log does not contain codes, keys or PINs.

### HEVC

The PS5 lists nine reference pictures in each HEVC frame, but a frame uses one. The LG decoder
stops when the list is long. The app removes the pictures that the frame does not use
(`src/media/hevc.c`). The decoded picture does not change.

## Files on the TV

| File | Storage | Contents |
| --- | --- | --- |
| `/tmp/orbitplay.log`, `/tmp/orbitplay.log.1` | RAM | The app log and the log before it. Each has a maximum of 256 KiB. |
| `/media/developer/apps/usr/palm/data/io.github.consi.orbitplay/state.json` | Flash | Settings, trust keys and pairings. The app writes it only when the contents change. An update does not remove it. |
| `/media/developer/apps/usr/palm/data/io.github.consi.orbitplay/picture-mode` | Flash | Your picture mode, during a stream only |

## Limits

- The app connects only on your home network.
- A Bluetooth controller on the TV has no speaker, no haptics channel and no light bar. Haptics
  play as rumble. Game audio plays on the TV.
- The app does not support HDR.
- The app does not start a PS5 that is in rest mode.

## Licence

The app is AGPL-3.0-only, the same as Orbit Play and chiaki-ng. See `LICENSE` and
`THIRD_PARTY_NOTICES.md`. `mise run setup` gets the PS5 helper (GPL-3.0-or-later) from the Orbit
Play release. This project is not affiliated with Sony, with LG or with Orbit Play.
