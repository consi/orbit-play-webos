# Shared by the scripts: paths, the build container and the TV connection.
# Source it; do not run it.
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TV=${TV:-}
APP_ID=${APP_ID:-io.github.consi.orbitplay}
IMAGE=${ORBIT_IMAGE:-orbit-lg-build}
SDK_VOLUME=${ORBIT_SDK_VOLUME:-orbit-lg-sdk}

# The cross toolchain. By default it is in a Docker volume and commands run in the
# build container. With WEBOS_SDK set to an SDK on this machine (Linux, as in CI),
# commands run here.
if [ -n "$WEBOS_SDK" ]; then
  SDK=$WEBOS_SDK
  CROSS=$SDK/bin/arm-webos-linux-gnueabi
  in_sdk() { (cd "$ROOT" && CROSS="$CROSS" sh -c "$1"); }
else
  SDK=/sdk/arm-webos-linux-gnueabi_sdk-buildroot
  CROSS=$SDK/bin/arm-webos-linux-gnueabi
  in_sdk() {
    docker run --rm --platform linux/arm64 -v "$SDK_VOLUME":/sdk:ro -v "$ROOT":/work -w /work \
      -e CROSS="$CROSS" "$IMAGE" sh -c "$1"
  }
fi

need_tv() {
  [ -n "$TV" ] || { echo "Set TV to the address of your TV (README.md: mise.local.toml)." >&2; exit 2; }
}

on_tv() {
  need_tv
  ssh -tt "root@$TV" "$1; exit" 2>&1 | grep -v '^Connection to' | tr -d '\r'
}

luna() { # luna <uri> <json>
  on_tv "luna-send -n 1 '$1' '$2'"
}
