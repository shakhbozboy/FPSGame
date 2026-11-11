#!/usr/bin/env bash
# One-time (and re-runnable) server setup for the backend. Run as root.
# Creates the service user and the systemd unit, installs the deploy script used by
# update.sh, and opens TCP 8080.
set -euo pipefail
cd "$(dirname "$0")"

# Service account that runs the backend.
id fpsbackend >/dev/null 2>&1 || useradd --system --no-create-home --shell /sbin/nologin fpsbackend
install -d -m 755 /opt/fps-backend /opt/fps-backend/releases

install -m 755 fps-backend-deploy.sh /usr/local/bin/fps-backend-deploy
install -m 644 fps-backend.service /etc/systemd/system/fps-backend.service
systemctl daemon-reload
systemctl enable fps-backend >/dev/null

if systemctl is-active --quiet firewalld; then
    firewall-cmd --quiet --permanent --add-port=8080/tcp
    firewall-cmd --quiet --reload
fi

echo "Server ready. Deploy with: bash Backend/update.sh"
