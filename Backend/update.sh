#!/usr/bin/env bash
# Updates the backend on this server: pulls the latest code from GitHub, runs the checks
# and tests, builds a release binary and deploys it. If the new version fails its health
# check, the previous version is restored automatically.
# Usage (as root):  bash /root/FPSGame/Backend/update.sh
set -euo pipefail
cd "$(dirname "$0")"

[ "$EUID" -eq 0 ] || exec sudo bash "$0" "$@"

echo "==> Pulling latest code"
git pull --ff-only

echo "==> Checking (clippy)"
cargo clippy --all-targets --locked -- -D warnings

echo "==> Testing"
cargo test --locked

echo "==> Building release"
cargo build --release --locked

echo "==> Deploying $(git rev-parse --short HEAD)"
/usr/local/bin/fps-backend-deploy "$(git rev-parse HEAD)" < target/release/fps-backend

echo "==> Done. Backend is running: $(curl -fsS -m 2 http://127.0.0.1:8080/health)"
