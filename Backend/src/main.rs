//! FPSGame backend: server browser + matchmaking over a small JSON HTTP API.
//!
//! Game servers:  POST /servers/register, POST /servers/{id}/heartbeat (every 5 s), POST /servers/{id}/unregister
//! Players:       GET /servers, POST /matchmaking/queue, GET /matchmaking/{ticket}, DELETE /matchmaking/{ticket}

mod state;

use axum::{
    extract::{ConnectInfo, Path, State},
    http::StatusCode,
    response::{IntoResponse, Response},
    routing::{delete, get, post},
    Json, Router,
};
use serde::Deserialize;
use serde_json::json;
use state::{AuthError, Backend, Config};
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

async fn list_servers(State(b): State<Shared>) -> impl IntoResponse {
    Json(b.lock().unwrap().list_servers())
}

async fn register(State(b): State<Shared>, ConnectInfo(peer): ConnectInfo<SocketAddr>, Json(req): Json<RegisterRequest>) -> impl IntoResponse {
    let address = req.address.filter(|a| !a.trim().is_empty()).unwrap_or_else(|| peer.ip().to_string());
    let name = if req.name.trim().is_empty() { format!("Server {address}") } else { req.name.chars().take(48).collect() };
    let (id, token) = b.lock().unwrap().register_server(name.clone(), address.clone(), req.port, req.map, req.max_players.min(64), Instant::now());
    tracing::info!(%id, %name, endpoint = %format!("{address}:{}", req.port), "server registered");
    Json(json!({"id": id, "token": token, "heartbeat_secs": 5}))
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

async fn poll(State(b): State<Shared>, Path(ticket): Path<Uuid>) -> Response {
    match b.lock().unwrap().poll(ticket, Instant::now()) {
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

    let listener = tokio::net::TcpListener::bind(bind).await.expect("could not bind backend address");
    tracing::info!(%bind, min_match = config.min_match_size, fill_after = ?config.fill_after, "FPSGame backend listening");
    axum::serve(listener, router(shared).into_make_service_with_connect_info::<SocketAddr>())
        .with_graceful_shutdown(async {
            let _ = tokio::signal::ctrl_c().await;
        })
        .await
        .unwrap();
}
