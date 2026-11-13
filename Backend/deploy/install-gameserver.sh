#!/usr/bin/env bash
# Installs (or updates) the headless Linux game server on this machine. Run as root.
# Usage: bash install-gameserver.sh <packaged build: Linux.zip | .tar.gz | folder>
# The build is the "Linux" folder made by Platforms > Linux > Package Project
# (Development configuration, so the server keeps its logs).
set -euo pipefail
cd "$(dirname "$0")"
[ "$EUID" -eq 0 ] || exec sudo bash "$0" "$@"

SRC="${1:?usage: install-gameserver.sh <Linux.zip | .tar.gz | folder>}"
HOME_DIR=/home/fpsgame          # /home has the free space; / is nearly full
RELEASES="$HOME_DIR/releases"
SERVICE=fps-gameserver
KEEP=3

id fpsgame >/dev/null 2>&1 || useradd --system --home-dir "$HOME_DIR" --create-home --shell /sbin/nologin fpsgame
install -d -o fpsgame -g fpsgame "$HOME_DIR" "$RELEASES"

dir="$RELEASES/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$dir"
case "$SRC" in
    *.zip)            unzip -q "$SRC" -d "$dir" ;;
    *.tar.gz|*.tgz)   tar -xzf "$SRC" -C "$dir" ;;
    *)                [ -d "$SRC" ] || { echo "not a zip, tar.gz or folder: $SRC" >&2; exit 1; }
                      cp -a "$SRC"/. "$dir"/ ;;
esac

# The package may be wrapped in a Linux/ folder; point at whichever folder holds FPSGame.sh.
launcher="$(find "$dir" -maxdepth 3 -name FPSGame.sh -print -quit)"
[ -n "$launcher" ] || { echo "FPSGame.sh not found in $SRC - is this a Linux package?" >&2; rm -rf "$dir"; exit 1; }
root="$(dirname "$launcher")"
find "$root" -name FPSGame.sh -o -path '*/Binaries/Linux/*' -type f | xargs -r chmod 755
chown -R fpsgame:fpsgame "$dir"
# SELinux: systemd may not run programs labelled as home-directory files. (semanage is not
# installed here, so a full relabel would undo this; re-run this script after one.)
chcon -R -t bin_t "$dir" 2>/dev/null || true

ln -sfn "$root" "$HOME_DIR/current.new"
mv -T "$HOME_DIR/current.new" "$HOME_DIR/current"
chown -h fpsgame:fpsgame "$HOME_DIR/current"

install -m 644 fps-gameserver.service /etc/systemd/system/$SERVICE.service
systemctl daemon-reload
systemctl enable $SERVICE >/dev/null

if systemctl is-active --quiet firewalld; then
    firewall-cmd --quiet --permanent --add-port=7777/udp
    firewall-cmd --quiet --reload
fi

echo "==> Starting $SERVICE from $root"
systemctl restart $SERVICE

# Healthy = the server registered itself with the backend.
for _ in $(seq 1 60); do
    sleep 2
    if curl -fsS -m 2 http://127.0.0.1:8080/servers | grep -q '"port":7777'; then
        echo "==> Game server is up and listed: $(curl -fsS -m 2 http://127.0.0.1:8080/servers)"
        ls -1dt "$RELEASES"/*/ | tail -n +$((KEEP + 1)) | xargs -r rm -rf --
        exit 0
    fi
    systemctl is-active --quiet $SERVICE || break
done
echo "==> Game server did not register with the backend. Last log lines:" >&2
journalctl -u $SERVICE -n 40 --no-pager >&2
exit 1
