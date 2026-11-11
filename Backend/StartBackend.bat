@echo off
rem FPSGame backend: server browser + matchmaking. Listens on all network interfaces, port 8080.
rem Optional settings (environment variables):
rem   FPS_BACKEND_ADDR     bind address, default 0.0.0.0:8080
rem   FPS_MIN_MATCH        players needed before matchmaking starts a match, default 2
rem   FPS_FILL_AFTER_SECS  after this long, a lone player is put into any server with room, default 10
cd /d "%~dp0"
if not exist target\release\fps-backend.exe cargo build --release
target\release\fps-backend.exe
