#!/usr/bin/env bash
# One-time (and re-runnable) server setup for the backend's CI/CD deploys. Run as root.
# Creates the service user, the systemd unit, the restricted "deploy" SSH user used by
# GitHub Actions, and opens TCP 8080. Prints the values to store as GitHub secrets.
set -euo pipefail
cd "$(dirname "$0")"

# Service account that runs the backend.
id fpsbackend >/dev/null 2>&1 || useradd --system --no-create-home --shell /sbin/nologin fpsbackend
install -d -m 755 /opt/fps-backend /opt/fps-backend/releases

install -m 755 fps-backend-deploy.sh /usr/local/bin/fps-backend-deploy
install -m 644 fps-backend.service /etc/systemd/system/fps-backend.service
systemctl daemon-reload
systemctl enable fps-backend >/dev/null

# Deploy account: its key can do nothing except run the deploy script.
id deploy >/dev/null 2>&1 || useradd --create-home --shell /bin/bash deploy
passwd -l deploy >/dev/null
echo 'deploy ALL=(root) NOPASSWD: /usr/local/bin/fps-backend-deploy' > /etc/sudoers.d/fps-backend-deploy
chmod 440 /etc/sudoers.d/fps-backend-deploy
visudo -cf /etc/sudoers.d/fps-backend-deploy >/dev/null

KEY=/root/.ssh/fps-backend-deploy
[ -f "$KEY" ] || ssh-keygen -q -t ed25519 -N "" -C "github-actions-fps-backend" -f "$KEY"
install -d -m 700 -o deploy -g deploy /home/deploy/.ssh
echo "restrict,command=\"sudo /usr/local/bin/fps-backend-deploy \\\"\$SSH_ORIGINAL_COMMAND\\\"\" $(cat "$KEY.pub")" \
    > /home/deploy/.ssh/authorized_keys
chown deploy:deploy /home/deploy/.ssh/authorized_keys
chmod 600 /home/deploy/.ssh/authorized_keys
restorecon -R /home/deploy/.ssh 2>/dev/null || true

if systemctl is-active --quiet firewalld; then
    firewall-cmd --quiet --permanent --add-port=8080/tcp
    firewall-cmd --quiet --reload
fi

HOST="$(curl -fsS -m 5 https://ifconfig.me || hostname -I | awk '{print $1}')"
echo
echo "Server ready. GitHub secrets (repo Settings > Secrets and variables > Actions):"
echo "  DEPLOY_HOST        = $HOST"
echo "  DEPLOY_KNOWN_HOSTS = output of: ssh-keyscan -t ed25519 $HOST"
echo "  DEPLOY_SSH_KEY     = contents of $KEY"
