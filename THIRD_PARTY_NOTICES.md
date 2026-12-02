# Third-party notices

Orbit Play for LG webOS is licensed under AGPL-3.0-only (see `LICENSE`). The package includes or
links these works.

## In the binary

| Work | Use | Licence |
| --- | --- | --- |
| [chiaki-ng](https://github.com/streetpea/chiaki-ng) v1.10.1 (`lib/`) | Remote Play protocol | AGPL-3.0-only, with an OpenSSL exception |
| [nanopb](https://github.com/nanopb/nanopb) | Protocol buffers in chiaki-ng | zlib |
| [Jerasure](https://github.com/streetpea/jerasure) and [GF-Complete](https://github.com/streetpea/gf-complete) | Error correction in chiaki-ng | BSD 3-Clause |
| [Opus](https://opus-codec.org) 1.5.2 | Audio decoder | BSD 3-Clause |
| [OpenSSL](https://www.openssl.org) 3 (libcrypto) | Cryptography | Apache-2.0 |

The binary also uses these libraries of the TV at run time. They are not in the package: SDL2,
SDL2_ttf, SDL2_image, glibc, and LG's NDL DirectMedia and helper libraries.

## In the package

| File | Source | Licence |
| --- | --- | --- |
| `assets/orbit-play.elf` | PS5 helper from [Orbit Play](https://github.com/saawant12/orbit-play-ps5) 0.8.1, not changed | GPL-3.0-or-later |
| `assets/PixelifySans.ttf` | [Pixelify Sans](https://github.com/eifetx/Pixelify-Sans) | SIL Open Font License 1.1 (`assets/OFL.txt`) |
| `assets/background.jpg`, `wordmark.png`, `mark.png`, `icon.png`, `largeIcon.png` | Artwork from the Orbit Play 0.8.1 source archive, made smaller | As that archive: AGPL-3.0-only |

## Source code

- This app: the repository that holds this file.
- The PS5 helper: `orbit-play-0.8.1-source.tar.gz` in the
  [Orbit Play 0.8.1 release](https://github.com/saawant12/orbit-play-ps5/releases/tag/v0.8.1).
- chiaki-ng, Opus and the other libraries: the links in the table. `scripts/setup.sh` gets the
  exact versions.

This project is not affiliated with Sony Interactive Entertainment, with LG Electronics, or with
the Orbit Play project. PlayStation, PS5 and DualSense are trademarks of Sony Interactive
Entertainment.
