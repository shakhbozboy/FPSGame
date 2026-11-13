//! Server registry and matchmaking queue. Pure logic (time is passed in) so it can be unit tested.

use serde::Serialize;
use std::collections::{HashMap, VecDeque};
use std::time::{Duration, Instant};
use uuid::Uuid;

#[derive(Clone, Debug)]
pub struct Config {
    /// Servers that miss heartbeats for this long are dropped.
    pub server_timeout: Duration,
    /// A slot held for a matched player expires if they never show up in the player count.
    pub reservation_timeout: Duration,
    /// Tickets that are not polled for this long are dropped.
    pub ticket_timeout: Duration,
    /// Players needed in the queue before a match is made...
    pub min_match_size: usize,
    /// ...unless the oldest ticket has waited this long, then fill any server with room.
    pub fill_after: Duration,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            server_timeout: Duration::from_secs(15),
            reservation_timeout: Duration::from_secs(30),
            ticket_timeout: Duration::from_secs(30),
            min_match_size: 2,
            fill_after: Duration::from_secs(10),
        }
    }
}

#[derive(Debug)]
pub struct GameServer {
    pub id: Uuid,
    pub token: Uuid,
    pub name: String,
    pub address: String,
    /// Host's LAN address, handed to players who come from the same public IP (same NAT).
    pub local_address: String,
    pub port: u16,
    pub map: String,
    pub players: u32,
    pub max_players: u32,
    pub last_seen: Instant,
    /// Expiry times of slots promised to matched players.
    pub reservations: Vec<Instant>,
}

impl GameServer {
    pub fn free_slots(&self) -> u32 {
        self.max_players
            .saturating_sub(self.players)
            .saturating_sub(self.reservations.len() as u32)
    }
    pub fn endpoint(&self) -> String {
        format!("{}:{}", self.address, self.port)
    }
}

#[derive(Serialize, Debug, Clone)]
pub struct ServerInfo {
    pub id: Uuid,
    pub name: String,
    pub address: String,
    pub port: u16,
    pub map: String,
    pub players: u32,
    pub max_players: u32,
    pub reserved: u32,
}

#[derive(Debug, Clone, PartialEq, Serialize)]
#[serde(tag = "status", rename_all = "lowercase")]
pub enum TicketStatus {
    Waiting { position: usize, waited_secs: u64 },
    Matched { address: String, server_name: String },
}

#[derive(Debug)]
struct Ticket {
    player_name: String,
    created: Instant,
    last_polled: Instant,
    matched: Option<(String, String)>,
}

#[derive(Debug, PartialEq)]
pub enum AuthError {
    NotFound,
    BadToken,
}

#[derive(Debug, Default)]
pub struct Backend {
    pub config: Config,
    servers: HashMap<Uuid, GameServer>,
    tickets: HashMap<Uuid, Ticket>,
    queue: VecDeque<Uuid>,
}

impl Backend {
    pub fn new(config: Config) -> Self {
        Self { config, ..Default::default() }
    }

    pub fn register_server(&mut self, name: String, address: String, port: u16, map: String, max_players: u32, now: Instant) -> (Uuid, Uuid) {
        // Re-registering the same address:port replaces the old entry (server restarted).
        self.servers.retain(|_, s| !(s.address == address && s.port == port));
        let id = Uuid::new_v4();
        let token = Uuid::new_v4();
        self.servers.insert(id, GameServer {
            id, token, name, address, local_address: String::new(), port, map, players: 0, max_players: max_players.max(1),
            last_seen: now, reservations: Vec::new(),
        });
        (id, token)
    }

    pub fn set_local_address(&mut self, id: Uuid, local_address: String) {
        if let Some(s) = self.servers.get_mut(&id) {
            s.local_address = local_address;
        }
    }

    /// Address a player at `peer` should use for a server: its LAN address when the player
    /// shares the host's public IP (a public address behind NAT is usually unreachable from inside).
    pub fn address_for(&self, address: &str, local_address: &str, peer: &str) -> String {
        if !local_address.is_empty() && address == peer { local_address.to_string() } else { address.to_string() }
    }

    /// Rewrites a matched "addr:port" endpoint for the requesting player.
    pub fn endpoint_for(&self, endpoint: &str, peer: &str) -> String {
        self.servers.values()
            .find(|s| s.endpoint() == endpoint)
            .map(|s| format!("{}:{}", self.address_for(&s.address, &s.local_address, peer), s.port))
            .unwrap_or_else(|| endpoint.to_string())
    }

    pub fn list_servers_for(&self, peer: &str) -> Vec<ServerInfo> {
        let mut list = self.list_servers();
        for info in &mut list {
            if let Some(s) = self.servers.get(&info.id) {
                info.address = self.address_for(&s.address, &s.local_address, peer);
            }
        }
        list
    }

    fn server_mut(&mut self, id: Uuid, token: Uuid) -> Result<&mut GameServer, AuthError> {
        let server = self.servers.get_mut(&id).ok_or(AuthError::NotFound)?;
        if server.token != token {
            return Err(AuthError::BadToken);
        }
        Ok(server)
    }

    pub fn heartbeat(&mut self, id: Uuid, token: Uuid, players: u32, now: Instant) -> Result<(), AuthError> {
        let server = self.server_mut(id, token)?;
        // New arrivals use up reservations first.
        let joined = players.saturating_sub(server.players) as usize;
        let drop = joined.min(server.reservations.len());
        server.reservations.drain(..drop);
        server.players = players;
        server.last_seen = now;
        Ok(())
    }

    pub fn unregister(&mut self, id: Uuid, token: Uuid) -> Result<(), AuthError> {
        self.server_mut(id, token)?;
        self.servers.remove(&id);
        Ok(())
    }

    pub fn list_servers(&self) -> Vec<ServerInfo> {
        let mut list: Vec<ServerInfo> = self.servers.values().map(|s| ServerInfo {
            id: s.id, name: s.name.clone(), address: s.address.clone(), port: s.port, map: s.map.clone(),
            players: s.players, max_players: s.max_players, reserved: s.reservations.len() as u32,
        }).collect();
        list.sort_by(|a, b| b.players.cmp(&a.players).then(a.name.cmp(&b.name)));
        list
    }

    pub fn enqueue(&mut self, player_name: String, now: Instant) -> Uuid {
        let ticket = Uuid::new_v4();
        self.tickets.insert(ticket, Ticket { player_name, created: now, last_polled: now, matched: None });
        self.queue.push_back(ticket);
        ticket
    }

    pub fn poll(&mut self, ticket: Uuid, now: Instant) -> Option<TicketStatus> {
        let position = self.queue.iter().position(|t| *t == ticket);
        let entry = self.tickets.get_mut(&ticket)?;
        entry.last_polled = now;
        Some(match &entry.matched {
            Some((address, server_name)) => TicketStatus::Matched { address: address.clone(), server_name: server_name.clone() },
            None => TicketStatus::Waiting {
                position: position.map(|p| p + 1).unwrap_or(0),
                waited_secs: now.duration_since(entry.created).as_secs(),
            },
        })
    }

    pub fn cancel(&mut self, ticket: Uuid) -> bool {
        self.queue.retain(|t| *t != ticket);
        self.tickets.remove(&ticket).is_some()
    }

    pub fn queue_len(&self) -> usize {
        self.queue.len()
    }

    /// Drops dead servers, expired reservations and abandoned tickets, then makes matches.
    /// Returns the (player name, endpoint) pairs that were matched this tick.
    pub fn tick(&mut self, now: Instant) -> Vec<(String, String)> {
        let cfg = self.config.clone();
        self.servers.retain(|_, s| now.duration_since(s.last_seen) < cfg.server_timeout);
        for server in self.servers.values_mut() {
            server.reservations.retain(|expiry| *expiry > now);
        }
        let stale: Vec<Uuid> = self.tickets.iter()
            .filter(|(_, t)| now.duration_since(t.last_polled) >= cfg.ticket_timeout)
            .map(|(id, _)| *id).collect();
        for id in stale {
            self.cancel(id);
        }
        self.make_matches(now)
    }

    fn make_matches(&mut self, now: Instant) -> Vec<(String, String)> {
        let mut matched = Vec::new();
        loop {
            let waiting = self.queue.len();
            if waiting == 0 {
                break;
            }
            let oldest_wait = self.queue.front()
                .and_then(|t| self.tickets.get(t))
                .map(|t| now.duration_since(t.created))
                .unwrap_or_default();
            let ready = waiting >= self.config.min_match_size || oldest_wait >= self.config.fill_after;
            if !ready {
                break;
            }
            // Prefer the fullest server that still has room, so games fill up instead of spreading thin.
            let Some(server) = self.servers.values_mut()
                .filter(|s| s.free_slots() > 0)
                .max_by_key(|s| (s.players + s.reservations.len() as u32, std::cmp::Reverse(s.free_slots())))
            else {
                break;
            };
            let take = (server.free_slots() as usize).min(waiting);
            let endpoint = server.endpoint();
            let server_name = server.name.clone();
            for _ in 0..take {
                server.reservations.push(now + self.config.reservation_timeout);
                let ticket_id = self.queue.pop_front().expect("queue length checked");
                if let Some(ticket) = self.tickets.get_mut(&ticket_id) {
                    ticket.matched = Some((endpoint.clone(), server_name.clone()));
                    matched.push((ticket.player_name.clone(), endpoint.clone()));
                }
            }
        }
        matched
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn backend() -> Backend {
        Backend::new(Config::default())
    }

    #[test]
    fn register_list_and_heartbeat() {
        let mut b = backend();
        let now = Instant::now();
        let (id, token) = b.register_server("A".into(), "10.0.0.2".into(), 7777, "TestMap".into(), 10, now);
        assert_eq!(b.list_servers().len(), 1);
        assert_eq!(b.heartbeat(id, Uuid::new_v4(), 3, now), Err(AuthError::BadToken));
        b.heartbeat(id, token, 3, now).unwrap();
        assert_eq!(b.list_servers()[0].players, 3);
    }

    #[test]
    fn same_endpoint_replaces_old_registration() {
        let mut b = backend();
        let now = Instant::now();
        b.register_server("old".into(), "1.2.3.4".into(), 7777, "m".into(), 10, now);
        b.register_server("new".into(), "1.2.3.4".into(), 7777, "m".into(), 10, now);
        let list = b.list_servers();
        assert_eq!(list.len(), 1);
        assert_eq!(list[0].name, "new");
    }

    #[test]
    fn dead_servers_are_dropped() {
        let mut b = backend();
        let now = Instant::now();
        b.register_server("A".into(), "x".into(), 1, "m".into(), 10, now);
        b.tick(now + Duration::from_secs(16));
        assert!(b.list_servers().is_empty());
    }

    #[test]
    fn waits_for_min_match_size() {
        let mut b = backend();
        let now = Instant::now();
        b.register_server("A".into(), "10.0.0.2".into(), 7777, "m".into(), 10, now);
        let t1 = b.enqueue("p1".into(), now);
        assert!(b.tick(now).is_empty());
        assert_eq!(b.poll(t1, now), Some(TicketStatus::Waiting { position: 1, waited_secs: 0 }));
        let t2 = b.enqueue("p2".into(), now);
        assert_eq!(b.tick(now).len(), 2);
        for t in [t1, t2] {
            assert_eq!(b.poll(t, now), Some(TicketStatus::Matched { address: "10.0.0.2:7777".into(), server_name: "A".into() }));
        }
        assert_eq!(b.list_servers()[0].reserved, 2);
    }

    #[test]
    fn lone_player_is_placed_after_fill_timeout() {
        let mut b = backend();
        let now = Instant::now();
        b.register_server("A".into(), "h".into(), 7777, "m".into(), 10, now);
        b.enqueue("p1".into(), now);
        assert!(b.tick(now + Duration::from_secs(5)).is_empty());
        // Keep the ticket alive the way a client would by polling.
        let later = now + Duration::from_secs(11);
        assert_eq!(b.tick(later).len(), 1);
    }

    #[test]
    fn respects_capacity_and_prefers_fuller_server() {
        let mut b = backend();
        let now = Instant::now();
        let (full_id, full_tok) = b.register_server("Busy".into(), "a".into(), 1, "m".into(), 4, now);
        b.register_server("Empty".into(), "b".into(), 2, "m".into(), 4, now);
        b.heartbeat(full_id, full_tok, 3, now).unwrap();
        for i in 0..3 {
            b.enqueue(format!("p{i}"), now);
        }
        let matched = b.tick(now);
        assert_eq!(matched.len(), 3);
        // One slot left on Busy goes first, the rest go to Empty.
        assert_eq!(matched.iter().filter(|(_, e)| e == "a:1").count(), 1);
        assert_eq!(matched.iter().filter(|(_, e)| e == "b:2").count(), 2);
    }

    #[test]
    fn no_server_means_players_keep_waiting() {
        let mut b = backend();
        let now = Instant::now();
        b.enqueue("p1".into(), now);
        b.enqueue("p2".into(), now);
        assert!(b.tick(now).is_empty());
        assert_eq!(b.queue_len(), 2);
    }

    #[test]
    fn reservations_are_consumed_by_joins_and_expire() {
        let mut b = backend();
        let now = Instant::now();
        let (id, token) = b.register_server("A".into(), "h".into(), 1, "m".into(), 10, now);
        b.enqueue("p1".into(), now);
        b.enqueue("p2".into(), now);
        b.tick(now);
        b.heartbeat(id, token, 1, now).unwrap();
        assert_eq!(b.list_servers()[0].reserved, 1);
        b.heartbeat(id, token, 1, now + Duration::from_secs(31)).unwrap();
        b.tick(now + Duration::from_secs(31));
        assert_eq!(b.list_servers()[0].reserved, 0);
    }

    #[test]
    fn unpolled_and_cancelled_tickets_are_removed() {
        let mut b = backend();
        let now = Instant::now();
        let t1 = b.enqueue("p1".into(), now);
        let t2 = b.enqueue("p2".into(), now);
        assert!(b.cancel(t1));
        assert_eq!(b.queue_len(), 1);
        b.tick(now + Duration::from_secs(31));
        assert_eq!(b.poll(t2, now), None);
    }
}
