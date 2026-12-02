#!/bin/sh
# One-time setup: webOS SDK (in Docker, or on this machine when WEBOS_SDK is set),
# pinned dependencies, and a copy of the TV's libraries when TV is set. Each step
# is skipped when done.
set -e
. "$(dirname "$0")/lib.sh"
DEPS=$ROOT/.deps
SDK_RELEASE=2026.08-webos
SDK_FILE=arm-webos-linux-gnueabi_sdk-buildroot-aarch64.tar.gz
OPUS=opus-1.5.2
OPUS_SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
CHIAKI_TAG=v1.10.1
HELPER_VERSION=0.8.1
HELPER_SHA256=80147c2c50c68911dd69015785d1096778deefff605b22128a80e5da3213a3f5
mkdir -p "$DEPS"

sha256() { shasum -a 256 "$1" | cut -d' ' -f1; }

echo "== webOS SDK ($SDK_RELEASE)"
if [ -n "$WEBOS_SDK" ]; then
  # An SDK on this machine: the release has one for x86_64 and one for aarch64 Linux.
  if [ ! -x "$CROSS-gcc" ]; then
    SDK_FILE=arm-webos-linux-gnueabi_sdk-buildroot-$(uname -m).tar.gz
    [ -f "$DEPS/$SDK_FILE" ] || gh release download "$SDK_RELEASE" -R openlgtv/buildroot-nc4 -p "$SDK_FILE" -D "$DEPS"
    mkdir -p "$(dirname "$WEBOS_SDK")"
    tar xzf "$DEPS/$SDK_FILE" -C "$(dirname "$WEBOS_SDK")"
    rm -f "$DEPS/$SDK_FILE"
    "$WEBOS_SDK/relocate-sdk.sh" >/dev/null
  fi
else
  docker build --platform linux/arm64 -q -t "$IMAGE" "$ROOT/docker" >/dev/null
  docker volume create "$SDK_VOLUME" >/dev/null
  if ! in_sdk "test -x $CROSS-gcc" 2>/dev/null; then
    [ -f "$DEPS/$SDK_FILE" ] || gh release download "$SDK_RELEASE" -R openlgtv/buildroot-nc4 -p "$SDK_FILE" -D "$DEPS"
    docker run --rm --platform linux/arm64 -v "$SDK_VOLUME":/sdk -v "$DEPS":/deps:ro "$IMAGE" tar xzf "/deps/$SDK_FILE" -C /sdk
  fi
fi

echo "== chiaki-ng $CHIAKI_TAG"
if [ ! -d "$DEPS/chiaki-ng" ]; then
  # Only the submodules the protocol library needs.
  git clone -q --depth 1 -b "$CHIAKI_TAG" https://github.com/streetpea/chiaki-ng.git "$DEPS/chiaki-ng"
  git -C "$DEPS/chiaki-ng" submodule update -q --init --depth 1 third-party/nanopb third-party/jerasure third-party/gf-complete
fi

echo "== $OPUS"
if [ ! -d "$DEPS/$OPUS" ]; then
  curl -sSL -o "$DEPS/$OPUS.tar.gz" "https://downloads.xiph.org/releases/opus/$OPUS.tar.gz"
  [ "$(sha256 "$DEPS/$OPUS.tar.gz")" = "$OPUS_SHA256" ] || { echo "$OPUS: checksum mismatch"; exit 1; }
  tar xzf "$DEPS/$OPUS.tar.gz" -C "$DEPS"
fi

echo "== PS5 helper $HELPER_VERSION"
ELF=$ROOT/assets/orbit-play.elf
if [ ! -f "$ELF" ] || [ "$(sha256 "$ELF")" != "$HELPER_SHA256" ]; then
  gh release download "v$HELPER_VERSION" -R saawant12/orbit-play-ps5 -p "orbit-play-$HELPER_VERSION-ps5.elf" -O "$ELF" --clobber
  [ "$(sha256 "$ELF")" = "$HELPER_SHA256" ] || { echo "helper: checksum mismatch"; exit 1; }
fi

echo "== TV libraries (to update the symbol list)"
if [ -z "$TV" ]; then
  echo "   skipped: TV is not set"
elif [ ! -f "$DEPS/tvlibs/libSDL2-2.0.so.0" ]; then
  mkdir -p "$DEPS/tvlibs"
  for lib in /usr/lib/libSDL2-2.0.so.0 /usr/lib/libSDL2_ttf-2.0.so.0 /usr/lib/libSDL2_image-2.0.so.0 \
             /lib/libc.so.6 /lib/libm.so.6 /lib/libpthread.so.0 /lib/libdl.so.2 /lib/librt.so.1; do
    scp -q "root@$TV:$lib" "$DEPS/tvlibs/" || echo "   could not copy $lib from $TV (check-symbols.sh --update needs it)"
  done
fi
echo "setup complete"
