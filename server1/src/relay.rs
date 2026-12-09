//! Socket-free relay core: feed it datagrams and clock ticks, get datagrams back.

use crate::protocol::*;
use std::collections::HashMap;
use std::net::SocketAddr;

pub type Out = Vec<(SocketAddr, Vec<u8>)>;

#[derive(Clone, Debug)]
pub struct Config {
    pub aoi_radius: f32,         // metres, full-rate range
    pub far_divisor: u32,        // far entities sent every Nth tick
    pub grace_ms: u64,           // empty-sector teardown delay
    pub timeout_ms: u64,         // drop silent clients
    pub speed_slack: f32,        // multiplier over max_speed tolerated
    pub max_players: usize,
}

impl Default for Config {
    fn default() -> Self {
        Config { aoi_radius: 40_000.0, far_divisor: 6, grace_ms: 30_000, timeout_ms: 5_000, speed_slack: 1.5, max_players: 64 }
    }
}

pub const REJECT_VERSION: u8 = 1;
pub const REJECT_FULL: u8 = 2;

struct Player {
    net_id: u32,
    sector: u32,
    max_speed: f32,
    tf: Transform,
    last_seq: u32,
    has_state: bool,
    last_state_ms: u64,
    last_seen_ms: u64,
    violations: u32,
}

#[derive(Default)]
struct Sector {
    members: Vec<SocketAddr>,
    empty_since: Option<u64>,
}

pub struct Relay {
    cfg: Config,
    players: HashMap<SocketAddr, Player>,
    sectors: HashMap<u32, Sector>,
    next_id: u32,
    tick_no: u32,
}

impl Relay {
    pub fn new(cfg: Config) -> Self {
        Relay { cfg, players: HashMap::new(), sectors: HashMap::new(), next_id: 1, tick_no: 0 }
    }

    pub fn active_sectors(&self) -> usize { self.sectors.len() }
    pub fn player_count(&self) -> usize { self.players.len() }
    pub fn violations(&self, a: &SocketAddr) -> Option<u32> { self.players.get(a).map(|p| p.violations) }

    pub fn handle(&mut self, from: SocketAddr, data: &[u8], now: u64) -> Out {
        let mut out = Out::new();
        let Some((&kind, body)) = data.split_first() else { return out };
        match kind {
            MSG_HELLO => self.on_hello(from, body, now, &mut out),
            MSG_STATE => self.on_state(from, body, now),
            MSG_LEAVE => self.remove(from, now, &mut out),
            _ => {}
        }
        out
    }

    fn on_hello(&mut self, from: SocketAddr, b: &[u8], now: u64, out: &mut Out) {
        let (Some(&ver), Some(sector), Some(max_speed)) = (b.first(), u32_at(b, 1), f32_at(b, 5)) else { return };
        if let Some(p) = self.players.get_mut(&from) {
            p.last_seen_ms = now; // retransmitted HELLO: resend WELCOME
            let mut w = vec![MSG_WELCOME];
            w.extend_from_slice(&p.net_id.to_le_bytes());
            out.push((from, w));
            return;
        }
        if ver != PROTOCOL_VERSION {
            out.push((from, vec![MSG_REJECT, REJECT_VERSION]));
            return;
        }
        if self.players.len() >= self.cfg.max_players || !max_speed.is_finite() || max_speed <= 0.0 {
            out.push((from, vec![MSG_REJECT, REJECT_FULL]));
            return;
        }
        let net_id = self.next_id;
        self.next_id += 1;
        let s = self.sectors.entry(sector).or_default(); // on-demand activation
        s.members.push(from);
        s.empty_since = None;
        self.players.insert(from, Player {
            net_id, sector, max_speed, tf: Transform::default(), last_seq: 0,
            has_state: false, last_state_ms: now, last_seen_ms: now, violations: 0,
        });
        let mut w = vec![MSG_WELCOME];
        w.extend_from_slice(&net_id.to_le_bytes());
        out.push((from, w));
    }

    fn on_state(&mut self, from: SocketAddr, b: &[u8], now: u64) {
        let Some(p) = self.players.get_mut(&from) else { return };
        let (Some(seq), Some(tf)) = (u32_at(b, 0), b.get(4..).and_then(Transform::read)) else { return };
        p.last_seen_ms = now;
        if p.has_state && seq.wrapping_sub(p.last_seq) >= 0x8000_0000 || (p.has_state && seq == p.last_seq) {
            return; // stale / duplicate
        }
        if p.has_state {
            let dt = ((now - p.last_state_ms) as f32 / 1000.0).max(0.001);
            let d = ((tf.pos[0] - p.tf.pos[0]).powi(2) + (tf.pos[1] - p.tf.pos[1]).powi(2) + (tf.pos[2] - p.tf.pos[2]).powi(2)).sqrt();
            // Allow a small absolute budget so the first packets after a gap don't trip it.
            if d > p.max_speed * self.cfg.speed_slack * dt + 50.0 {
                p.violations += 1;
                return; // keep last good position; no rubber-band packet in MVP
            }
        }
        p.tf = tf;
        p.last_seq = seq;
        p.has_state = true;
        p.last_state_ms = now;
    }

    fn remove(&mut self, addr: SocketAddr, now: u64, out: &mut Out) {
        let Some(p) = self.players.remove(&addr) else { return };
        if let Some(s) = self.sectors.get_mut(&p.sector) {
            s.members.retain(|a| *a != addr);
            if s.members.is_empty() { s.empty_since = Some(now); }
            let mut d = vec![MSG_DESPAWN];
            d.extend_from_slice(&p.net_id.to_le_bytes());
            for m in &s.members { out.push((*m, d.clone())); }
        }
    }

    /// Call at the broadcast rate (20-30 Hz).
    pub fn tick(&mut self, now: u64) -> Out {
        let mut out = Out::new();
        self.tick_no = self.tick_no.wrapping_add(1);

        let dead: Vec<_> = self.players.iter()
            .filter(|(_, p)| now.saturating_sub(p.last_seen_ms) > self.cfg.timeout_ms)
            .map(|(a, _)| *a).collect();
        for a in dead { self.remove(a, now, &mut out); }

        let grace = self.cfg.grace_ms;
        self.sectors.retain(|_, s| match s.empty_since {
            Some(t) if s.members.is_empty() => now.saturating_sub(t) < grace,
            _ => true,
        });

        let r2 = self.cfg.aoi_radius * self.cfg.aoi_radius;
        for s in self.sectors.values() {
            for (i, a) in s.members.iter().enumerate() {
                let me = &self.players[a];
                let mut entries: Vec<(u32, &Transform)> = Vec::new();
                for (j, o) in s.members.iter().enumerate() {
                    if i == j { continue; }
                    let op = &self.players[o];
                    if !op.has_state { continue; }
                    let d2: f32 = (0..3).map(|k| (op.tf.pos[k] - me.tf.pos[k]).powi(2)).sum();
                    // Not-yet-reporting receivers get everything; near = every tick; far = throttled.
                    if !me.has_state || d2 <= r2 || self.tick_no % self.cfg.far_divisor == 0 {
                        entries.push((op.net_id, &op.tf));
                    }
                }
                for chunk in entries.chunks(MAX_SNAPSHOT_ENTRIES) {
                    let mut p = vec![MSG_SNAPSHOT];
                    p.extend_from_slice(&(now as u32).to_le_bytes());
                    p.push(chunk.len() as u8);
                    for (id, tf) in chunk {
                        p.extend_from_slice(&id.to_le_bytes());
                        tf.write(&mut p);
                    }
                    out.push((*a, p));
                }
            }
        }
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn addr(p: u16) -> SocketAddr { format!("127.0.0.1:{p}").parse().unwrap() }

    fn hello(sector: u32) -> Vec<u8> {
        let mut v = vec![MSG_HELLO, PROTOCOL_VERSION];
        v.extend_from_slice(&sector.to_le_bytes());
        v.extend_from_slice(&500f32.to_le_bytes());
        v
    }

    fn state(seq: u32, x: f32) -> Vec<u8> {
        let mut v = vec![MSG_STATE];
        v.extend_from_slice(&seq.to_le_bytes());
        Transform { pos: [x, 0.0, 0.0], rot: [0.0, 0.0, 0.0, 1.0], ..Default::default() }.write(&mut v);
        v
    }

    fn welcome_id(o: &Out) -> u32 { u32_at(&o[0].1, 1).unwrap() }

    #[test]
    fn two_players_see_each_other() {
        let mut r = Relay::new(Config::default());
        let (a, b) = (addr(1), addr(2));
        let ia = welcome_id(&r.handle(a, &hello(7), 0));
        let ib = welcome_id(&r.handle(b, &hello(7), 0));
        assert_ne!(ia, ib);
        r.handle(a, &state(1, 0.0), 10);
        r.handle(b, &state(1, 100.0), 10);
        let out = r.tick(50);
        let to_a = out.iter().find(|(x, _)| *x == a).unwrap();
        assert_eq!(to_a.1[0], MSG_SNAPSHOT);
        assert_eq!(to_a.1[5], 1);
        assert_eq!(u32_at(&to_a.1, 6).unwrap(), ib);
    }

    #[test]
    fn sectors_are_isolated_and_torn_down_after_grace() {
        let mut r = Relay::new(Config::default());
        let (a, b) = (addr(1), addr(2));
        r.handle(a, &hello(1), 0);
        r.handle(b, &hello(2), 0);
        r.handle(a, &state(1, 0.0), 1);
        r.handle(b, &state(1, 0.0), 1);
        assert!(r.tick(2).is_empty());
        assert_eq!(r.active_sectors(), 2);
        r.handle(a, &[MSG_LEAVE], 100);
        r.handle(b, &state(2, 0.0), 29_000); // keep b alive
        r.tick(29_000);
        assert_eq!(r.active_sectors(), 2); // within grace
        r.handle(b, &state(3, 0.0), 31_000);
        r.tick(31_000);
        assert_eq!(r.active_sectors(), 1);
    }

    #[test]
    fn leave_broadcasts_despawn() {
        let mut r = Relay::new(Config::default());
        let (a, b) = (addr(1), addr(2));
        let ia = welcome_id(&r.handle(a, &hello(1), 0));
        r.handle(b, &hello(1), 0);
        let out = r.handle(a, &[MSG_LEAVE], 5);
        assert_eq!(out.len(), 1);
        assert_eq!(out[0].0, b);
        assert_eq!(out[0].1[0], MSG_DESPAWN);
        assert_eq!(u32_at(&out[0].1, 1).unwrap(), ia);
    }

    #[test]
    fn teleport_rejected_and_stale_ignored() {
        let mut r = Relay::new(Config::default());
        let a = addr(1);
        r.handle(a, &hello(1), 0);
        r.handle(a, &state(1, 0.0), 0);
        r.handle(a, &state(2, 1_000_000.0), 50); // 1000 km in 50 ms
        assert_eq!(r.violations(&a), Some(1));
        r.handle(a, &state(3, 10.0), 100);
        r.handle(a, &state(2, 5.0), 110); // stale
        assert_eq!(r.violations(&a), Some(1));
    }

    #[test]
    fn far_entities_throttled_near_not() {
        let mut r = Relay::new(Config::default());
        let (a, b) = (addr(1), addr(2));
        r.handle(a, &hello(1), 0);
        r.handle(b, &hello(1), 0);
        r.handle(a, &state(1, 0.0), 0);
        r.handle(b, &state(1, 90_000.0), 0);
        r.handle(b, &state(2, 90_000.0), 1);
        let n = (1..=12).filter(|i| r.tick(*i).iter().any(|(x, p)| *x == a && p[0] == MSG_SNAPSHOT)).count();
        assert_eq!(n, 2); // 12 ticks / divisor 6
    }

    #[test]
    fn timeout_drops_silent_client() {
        let mut r = Relay::new(Config::default());
        let (a, b) = (addr(1), addr(2));
        r.handle(a, &hello(1), 0);
        r.handle(b, &hello(1), 0);
        r.handle(b, &state(1, 0.0), 4_000);
        let out = r.tick(6_000);
        assert_eq!(r.player_count(), 1);
        assert!(out.iter().any(|(x, p)| *x == b && p[0] == MSG_DESPAWN));
    }
}
