#!/bin/sh
# Work with the app on the TV over SSH.
#   tv.sh install | launch | close | log | follow | screenshot [file]
# Installing uses the TV's own installer (appInstallService), like ares-install.
# Nothing else on the TV is changed.
set -e
. "$(dirname "$0")/lib.sh"
need_tv

case "$1" in
  install)
    IPK=$(ls -t "$ROOT"/dist/*.ipk | head -1)
    scp -q "$IPK" "root@$TV:/tmp/orbitplay.ipk"
    on_tv "luna-send -n 1 luna://com.webos.applicationManager/closeByAppId '{\"id\":\"$APP_ID\"}' >/dev/null 2>&1
      luna-send -w 60000 -i luna://com.webos.appInstallService/dev/install '{\"id\":\"$APP_ID\",\"ipkUrl\":\"/tmp/orbitplay.ipk\",\"subscribe\":true}' |
        grep -m1 -oE '\"state\":\"(installed|install failed)[^\"]*\"|\"errorText\":\"[^\"]*\"'
      rm -f /tmp/orbitplay.ipk" | grep -E 'state|errorText' | tee /dev/stderr | grep -q '"installed"'
    ;;
  launch) luna luna://com.webos.applicationManager/launch "{\"id\":\"$APP_ID\"}" ;;
  close) luna luna://com.webos.applicationManager/closeByAppId "{\"id\":\"$APP_ID\"}" ;;
  log) ssh "root@$TV" 'cat /tmp/orbitplay.log' ;;
  follow) ssh "root@$TV" 'tail -n 30 -f /tmp/orbitplay.log' ;;
  screenshot)
    OUT=${2:-$ROOT/dist/screenshot.png}
    luna luna://com.webos.service.capture/executeOneShot \
      '{"path":"/tmp/orbit-shot.png","method":"DISPLAY","width":1920,"height":1080,"format":"PNG"}' >/dev/null
    scp -q "root@$TV:/tmp/orbit-shot.png" "$OUT"
    ssh "root@$TV" 'rm -f /tmp/orbit-shot.png'
    echo "$OUT"
    ;;
  *) echo "usage: $0 install|launch|close|log|follow|screenshot [file]"; exit 2 ;;
esac
