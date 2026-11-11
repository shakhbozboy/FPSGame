#!/usr/bin/env bash
# Installs a new fps-backend binary read from stdin, restarts the service and checks /health.
# If the new version is unhealthy, the previous one is put back.
# Usage: fps-backend-deploy [git-sha] < fps-backend
# Installed as /usr/local/bin/fps-backend-deploy; CI reaches it through the deploy user's
# forced SSH command.
set -euo pipefail

APP=/opt/fps-backend
RELEASES="$APP/releases"
SERVICE=fps-backend
HEALTH_URL=http://127.0.0.1:8080/health
KEEP=5
MAX_BYTES=$((200 * 1024 * 1024))

version="${1:-}"
[[ "$version" =~ ^[0-9a-f]{7,40}$ ]] || version=manual
dir="$RELEASES/$(date +%Y%m%d-%H%M%S)-${version:0:12}"

mkdir -p "$dir"
head -c "$MAX_BYTES" > "$dir/fps-backend"
if [ "$(head -c 4 "$dir/fps-backend" | od -An -tx1 | tr -d ' \n')" != "7f454c46" ]; then
    echo "deploy: upload is not a Linux binary, aborting" >&2
    rm -rf "$dir"
    exit 1
fi
chmod 755 "$dir/fps-backend"
restorecon -R "$dir" 2>/dev/null || true

previous="$(readlink -f "$APP/current" 2>/dev/null || true)"

activate() {
    ln -sfn "$1" "$APP/current.new"
    mv -T "$APP/current.new" "$APP/current"
    systemctl restart "$SERVICE"
}

healthy() {
    for _ in $(seq 1 15); do
        sleep 1
        curl -fsS -m 2 "$HEALTH_URL" >/dev/null 2>&1 && return 0
    done
    return 1
}

echo "deploy: activating $dir"
activate "$dir"

if healthy; then
    echo "deploy: healthy - $(curl -fsS -m 2 "$HEALTH_URL")"
    # Keep the newest $KEEP releases for manual rollback.
    ls -1dt "$RELEASES"/*/ | tail -n +$((KEEP + 1)) | xargs -r rm -rf --
    exit 0
fi

echo "deploy: new version failed its health check" >&2
journalctl -u "$SERVICE" -n 30 --no-pager >&2 || true
if [ -n "$previous" ] && [ -x "$previous/fps-backend" ]; then
    echo "deploy: rolling back to $previous" >&2
    activate "$previous"
    healthy && echo "deploy: rollback healthy" >&2 || echo "deploy: rollback ALSO unhealthy" >&2
fi
rm -rf "$dir"
exit 1
