//! FPSGame backend: server browser + matchmaking over a small JSON HTTP API.
//!
//! Game servers:  POST /servers/register, POST /servers/{id}/heartbeat (every 5 s), POST /servers/{id}/unregister
//! Players:       GET /servers, POST /matchmaking/queue, GET /matchmaking/{ticket}, DELETE /matchmaking/{ticket}

mod state;

use axum::{
    extract::{ConnectInfo, Path, Request, State},
    http::StatusCode,
    middleware::{self, Next},
    response::{IntoResponse, Response},
    routing::{delete, get, post},
    Json, Router,
};
use serde::Deserialize;
use serde_json::json;
use state::{AuthError, Backend, Config, TicketStatus};
use std::{
    net::SocketAddr,
    sync::{Arc, Mutex},
    time::{Duration, Instant},
};
use uuid::Uuid;

type Shared = Arc<Mutex<Backend>>;

#[derive(Deserialize)]
struct RegisterRequest {
    name: String,
    port: u16,
    #[serde(default = "default_map")]
    map: String,
    #[serde(default = "default_max_players")]
    max_players: u32,
    /// Address players should connect to. Defaults to the address the request came from.
    address: Option<String>,
    /// Host's LAN address, used by players behind the same NAT.
    #[serde(default)]
    local_address: Option<String>,
}

fn default_map() -> String {
    "TestMap".into()
}
fn default_max_players() -> u32 {
    10
}

#[derive(Deserialize)]
struct HeartbeatRequest {
    token: Uuid,
    players: u32,
}

#[derive(Deserialize)]
struct TokenRequest {
    token: Uuid,
}

#[derive(Deserialize)]
struct QueueRequest {
    player_name: String,
}

fn auth_error(e: AuthError) -> Response {
    match e {
        AuthError::NotFound => (StatusCode::NOT_FOUND, Json(json!({"error": "unknown server, register again"}))).into_response(),
        AuthError::BadToken => (StatusCode::FORBIDDEN, Json(json!({"error": "bad token"}))).into_response(),
    }
}

async fn health(State(b): State<Shared>) -> impl IntoResponse {
    let b = b.lock().unwrap();
    Json(json!({"ok": true, "servers": b.list_servers().len(), "queue": b.queue_len()}))
}

async fn list_servers(State(b): State<Shared>, ConnectInfo(peer): ConnectInfo<SocketAddr>) -> impl IntoResponse {
    Json(b.lock().unwrap().list_servers_for(&peer.ip().to_string()))
}

async fn register(State(b): State<Shared>, ConnectInfo(peer): ConnectInfo<SocketAddr>, Json(req): Json<RegisterRequest>) -> impl IntoResponse {
    let address = req.address.map(|a| a.trim().to_string()).filter(|a| !a.is_empty()).unwrap_or_else(|| peer.ip().to_string());
    if !is_valid_server_address(&address) || req.port == 0 {
        return (StatusCode::BAD_REQUEST, "invalid address or port").into_response();
    }
    let name = if req.name.trim().is_empty() { format!("Server {address}") } else { req.name.chars().take(48).collect() };
    let mut backend = b.lock().unwrap();
    let (id, token) = backend.register_server(name.clone(), address.clone(), req.port, req.map, req.max_players.min(64), Instant::now());
    // Only trust a LAN address from the host itself (its registered address is the address it is
    // connecting from) and only if it is private, so nobody can redirect another network's players.
    if address == peer.ip().to_string() {
        if let Some(local) = req.local_address.as_deref().and_then(|a| a.trim().parse::<std::net::IpAddr>().ok()).filter(is_lan_ip) {
            backend.set_local_address(id, local.to_string());
        }
    }
    drop(backend);
    tracing::info!(%id, %name, endpoint = %format!("{address}:{}", req.port), "server registered");
    Json(json!({"id": id, "token": token, "heartbeat_secs": 5})).into_response()
}

async fn heartbeat(State(b): State<Shared>, Path(id): Path<Uuid>, Json(req): Json<HeartbeatRequest>) -> Response {
    match b.lock().unwrap().heartbeat(id, req.token, req.players, Instant::now()) {
        Ok(()) => StatusCode::NO_CONTENT.into_response(),
        Err(e) => auth_error(e),
    }
}

async fn unregister(State(b): State<Shared>, Path(id): Path<Uuid>, Json(req): Json<TokenRequest>) -> Response {
    match b.lock().unwrap().unregister(id, req.token) {
        Ok(()) => {
            tracing::info!(%id, "server unregistered");
            StatusCode::NO_CONTENT.into_response()
        }
        Err(e) => auth_error(e),
    }
}

async fn enqueue(State(b): State<Shared>, Json(req): Json<QueueRequest>) -> impl IntoResponse {
    let name: String = req.player_name.chars().take(32).collect();
    let ticket = b.lock().unwrap().enqueue(name.clone(), Instant::now());
    tracing::info!(%ticket, player = %name, "queued");
    Json(json!({"ticket": ticket, "poll_secs": 1}))
}

async fn poll(State(b): State<Shared>, ConnectInfo(peer): ConnectInfo<SocketAddr>, Path(ticket): Path<Uuid>) -> Response {
    let mut b = b.lock().unwrap();
    match b.poll(ticket, Instant::now()) {
        Some(TicketStatus::Matched { address, server_name }) => {
            let address = b.endpoint_for(&address, &peer.ip().to_string());
            Json(TicketStatus::Matched { address, server_name }).into_response()
        }
        Some(status) => Json(status).into_response(),
        None => (StatusCode::NOT_FOUND, Json(json!({"error": "unknown or expired ticket"}))).into_response(),
    }
}

async fn cancel(State(b): State<Shared>, Path(ticket): Path<Uuid>) -> StatusCode {
    if b.lock().unwrap().cancel(ticket) { StatusCode::NO_CONTENT } else { StatusCode::NOT_FOUND }
}

fn env_or<T: std::str::FromStr>(key: &str, default: T) -> T {
    std::env::var(key).ok().and_then(|v| v.parse().ok()).unwrap_or(default)
}

pub fn router(shared: Shared) -> Router {
    Router::new()
        .route("/health", get(health))
        .route("/servers", get(list_servers))
        .route("/servers/register", post(register))
        .route("/servers/:id/heartbeat", post(heartbeat))
        .route("/servers/:id/unregister", post(unregister))
        .route("/matchmaking/queue", post(enqueue))
        .route("/matchmaking/:ticket", get(poll))
        .route("/matchmaking/:ticket", delete(cancel))
        .with_state(shared)
        .layer(middleware::from_fn(log_request))
}

/// Probe a game sends to find backends on the LAN: "FPS_DISCOVER_V1 <nonce>" (nonce: 16-32 hex digits).
/// Reply: "FPS_BACKEND_V1 <http port> <nonce>". The echoed nonce lets the game ignore replies to probes
/// it never sent; the reply is tiny and only sent to well-formed probes, so it can't amplify traffic.
const DISCOVERY_PREFIX: &str = "FPS_DISCOVER_V1 ";

fn discovery_reply(packet: &[u8], http_port: u16) -> Option<String> {
    let nonce = std::str::from_utf8(packet).ok()?.strip_prefix(DISCOVERY_PREFIX)?;
    let valid = (16..=32).contains(&nonce.len()) && nonce.bytes().all(|c| c.is_ascii_hexdigit());
    valid.then(|| format!("FPS_BACKEND_V1 {http_port} {nonce}"))
}

/// A server address players will be sent to: an IP literal, or a plain host name (letters, digits, '-', '.').
/// Nothing that could add URL options or a path to the travel URL (no '?', '/', '#', ':', spaces).
fn is_valid_server_address(address: &str) -> bool {
    if address.parse::<std::net::IpAddr>().is_ok() {
        return true;
    }
    !address.is_empty()
        && address.len() <= 253
        && address.split('.').all(|label| {
            !label.is_empty() && label.len() <= 63 && !label.starts_with('-') && !label.ends_with('-')
                && label.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-')
        })
}

fn is_lan_ip(ip: &std::net::IpAddr) -> bool {
    match ip {
        std::net::IpAddr::V4(v4) => v4.is_private() || v4.is_loopback() || v4.is_link_local(),
        std::net::IpAddr::V6(v6) => v6.is_loopback() || (v6.segments()[0] & 0xfe00) == 0xfc00 || (v6.segments()[0] & 0xffc0) == 0xfe80,
    }
}

/// Logs every request: method, path, client, status and duration.
async fn log_request(req: Request, next: Next) -> Response {
    let method = req.method().clone();
    let path = req.uri().path().to_string();
    let peer = req.extensions().get::<ConnectInfo<SocketAddr>>().map(|c| c.0.to_string()).unwrap_or_default();
    let started = Instant::now();
    let response = next.run(req).await;
    let status = response.status().as_u16();
    let ms = started.elapsed().as_secs_f64() * 1000.0;
    if response.status().is_success() {
        tracing::debug!(%method, %path, %peer, status, ms, "request");
    } else {
        tracing::warn!(%method, %path, %peer, status, ms, "request failed");
    }
    response
}

#[tokio::main]
async fn main() {
    tracing_subscriber::fmt()
        .with_env_filter(tracing_subscriber::EnvFilter::try_from_default_env().unwrap_or_else(|_| "info".into()))
        .init();

    let config = Config {
        min_match_size: env_or("FPS_MIN_MATCH", 2usize),
        fill_after: Duration::from_secs(env_or("FPS_FILL_AFTER_SECS", 10u64)),
        ..Config::default()
    };
    let bind: SocketAddr = env_or("FPS_BACKEND_ADDR", "0.0.0.0:8080".parse().unwrap());
    let shared: Shared = Arc::new(Mutex::new(Backend::new(config.clone())));

    // Housekeeping + matchmaking once a second.
    let ticker = shared.clone();
    tokio::spawn(async move {
        let mut interval = tokio::time::interval(Duration::from_secs(1));
        loop {
            interval.tick().await;
            for (player, endpoint) in ticker.lock().unwrap().tick(Instant::now()) {
                tracing::info!(%player, %endpoint, "matched");
            }
        }
    });

    // LAN discovery: games on the same network broadcast a probe and learn this backend's HTTP port.
    let discovery_port: u16 = env_or("FPS_DISCOVERY_PORT", 8081u16);
    let http_port = bind.port();
    tokio::spawn(async move {
        match tokio::net::UdpSocket::bind(("0.0.0.0", discovery_port)).await {
            Ok(socket) => {
                tracing::info!(discovery_port, "answering LAN discovery");
                let mut buf = [0u8; 64];
                loop {
                    let Ok((len, from)) = socket.recv_from(&mut buf).await else { continue };
                    if let Some(reply) = discovery_reply(&buf[..len], http_port) {
                        let _ = socket.send_to(reply.as_bytes(), from).await;
                    }
                }
            }
            Err(e) => tracing::warn!(discovery_port, error = %e, "LAN discovery disabled (port in use?)"),
        }
    });

    let listener = tokio::net::TcpListener::bind(bind).await.expect("could not bind backend address");
    tracing::info!(%bind, min_match = config.min_match_size, fill_after = ?config.fill_after, "FPSGame backend listening");
    axum::serve(listener, router(shared).into_make_service_with_connect_info::<SocketAddr>())
        .with_graceful_shutdown(async {
            let _ = tokio::signal::ctrl_c().await;
        })
        .await
        .unwrap();
}

#[cfg(test)]
mod discovery_tests {
    use super::discovery_reply;

    #[test]
    fn echoes_the_nonce_of_well_formed_probes_only() {
        assert_eq!(discovery_reply(b"FPS_DISCOVER_V1 0123456789abcdef", 8080).as_deref(), Some("FPS_BACKEND_V1 8080 0123456789abcdef"));
        assert_eq!(discovery_reply(b"FPS_DISCOVER_V1", 8080), None); // old probe without nonce
        assert_eq!(discovery_reply(b"FPS_DISCOVER_V1 short", 8080), None);
        assert_eq!(discovery_reply(b"FPS_DISCOVER_V1 0123456789abcdefXYZ", 8080), None);
        assert_eq!(discovery_reply(b"FPS_DISCOVER_V1 0123456789abcdef0123456789abcdef00", 8080), None);
        assert_eq!(discovery_reply(b"hello", 8080), None);
        assert_eq!(discovery_reply(b"", 8080), None);
    }

    #[test]
    fn server_addresses_cannot_carry_url_parts() {
        use super::is_valid_server_address as ok;
        assert!(ok("192.168.1.10") && ok("::1") && ok("game.example.com") && ok("my-pc"));
        for bad in ["", "1.2.3.4?listen", "host/evil", "host#x", "a b", "host:7777", "-bad.com", "a..b", "evil?game=x"] {
            assert!(!ok(bad), "{bad}");
        }
    }
}

#[cfg(test)]
mod lan_ip_tests {
    use super::is_lan_ip;

    #[test]
    fn accepts_only_private_addresses() {
        for ok in ["192.168.1.5", "10.0.0.2", "172.27.24.2", "127.0.0.1", "169.254.1.1", "fd00::1", "fe80::1"] {
            assert!(is_lan_ip(&ok.parse().unwrap()), "{ok}");
        }
        for bad in ["8.8.8.8", "1.2.3.4", "2001:4860::1"] {
            assert!(!is_lan_ip(&bad.parse().unwrap()), "{bad}");
        }
    }
}
