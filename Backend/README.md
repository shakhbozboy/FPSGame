# FPSBackend

Server browser and matchmaking service for FPSGame, written in Rust (axum + tokio).
It does not run matches: the matches themselves are Unreal game servers
(`StartServer.bat` in the game project, or a player typing `Host`). This service only
keeps track of which servers exist and sends players to them.

## Run

```
StartBackend.bat
```

or `cargo run --release`. It listens on `0.0.0.0:8080`; allow TCP 8080 in the firewall
if game servers or players are on other PCs.

| Variable | Default | Meaning |
|---|---|---|
| `FPS_BACKEND_ADDR` | `0.0.0.0:8080` | Address to listen on |
| `FPS_MIN_MATCH` | `2` | Players in the queue before a match is made |
| `FPS_FILL_AFTER_SECS` | `10` | After this wait, a lone player is put into any server with room |

## How the game uses it

- Game servers (dedicated or a player's `Host`) register on start and send a heartbeat every
  5 s with their player count. A server that misses heartbeats for 15 s disappears.
  Start the game with `-Backend=http://<backend-ip>:8080` (default `http://127.0.0.1:8080`),
  `-ServerName=...`, and `-PublicAddress=...` if players must use a different IP than the one
  the backend sees.
- Players, in the game console:
  - `Servers` lists running servers on the HUD, then `JoinServer 1` joins the first one.
  - `FindMatch` queues; once enough players are waiting you are sent to the fullest server
    that still has room. `CancelMatch` leaves the queue.

## API

| Method | Path | Body | Result |
|---|---|---|---|
| GET | `/health` | | `{ok, servers, queue}` |
| GET | `/servers` | | list of servers |
| POST | `/servers/register` | `{name, port, map?, max_players?, address?}` | `{id, token, heartbeat_secs}` |
| POST | `/servers/{id}/heartbeat` | `{token, players}` | 204; 404 = register again; 403 = bad token |
| POST | `/servers/{id}/unregister` | `{token}` | 204 |
| POST | `/matchmaking/queue` | `{player_name}` | `{ticket, poll_secs}` |
| GET | `/matchmaking/{ticket}` | | `{status:"waiting", position, waited_secs}` or `{status:"matched", address, server_name}` |
| DELETE | `/matchmaking/{ticket}` | | 204 |

Matched players get a slot reserved on the server for 30 s. Tickets that stop being
polled for 30 s are dropped. State is in memory: restarting the backend clears it, and
servers re-register on their next heartbeat.

## Test

```
cargo test
```

## Deploy (Linux server)

One-time setup, as root: `bash deploy/setup-server.sh`. It installs the `fps-backend`
systemd service and opens TCP 8080.

To update the server to the latest code on GitHub, as root:

```
bash Backend/update.sh
```

It pulls, runs clippy and the tests, builds, restarts the service and checks `/health`.
If the new version is unhealthy, the previous one is restored. Logs: `journalctl -u fps-backend -f`.

## Always-on game server on this machine

The game itself can also run here, headless, so there is always a server to join.
It is a normal Linux build of the game started as a listen server with `-HeadlessHost`
(the server's own player is a hidden spectator, not a player).

1. On the Windows PC: install the UE 5.8 Linux cross-compile toolchain, then in the editor
   *Platforms > Linux > Package Project* with the **Development** configuration.
2. Copy the resulting `Linux` folder (zipped is fine) to this machine.
3. `bash Backend/deploy/install-gameserver.sh /path/to/Linux.zip`

It runs as the `fps-gameserver` service from `/home/fpsgame/current`, on UDP 7777, and registers
with the backend as `192.168.10.226:7777`. Settings (`PORT`, `PUBLIC_ADDRESS`, `SERVER_NAME`)
go in `/etc/fps-gameserver.env`. Logs: `journalctl -u fps-gameserver -f`.
