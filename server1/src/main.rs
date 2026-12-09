use std::net::UdpSocket;
use std::time::{Duration, Instant};
use x4mp_relay::relay::{Config, Relay};

fn main() -> std::io::Result<()> {
    let bind = std::env::args().nth(1).unwrap_or_else(|| "0.0.0.0:27015".into());
    let hz: u64 = std::env::var("X4MP_TICK_HZ").ok().and_then(|v| v.parse().ok()).unwrap_or(20);
    let sock = UdpSocket::bind(&bind)?;
    sock.set_nonblocking(true)?;
    eprintln!("x4mp-relay listening on {bind} at {hz} Hz");

    let mut relay = Relay::new(Config::default());
    let start = Instant::now();
    let period = Duration::from_micros(1_000_000 / hz);
    let mut next = Instant::now() + period;
    let mut buf = [0u8; 2048];
    loop {
        loop {
            match sock.recv_from(&mut buf) {
                Ok((n, from)) => {
                    let now = start.elapsed().as_millis() as u64;
                    for (to, d) in relay.handle(from, &buf[..n], now) { let _ = sock.send_to(&d, to); }
                }
                Err(e) if e.kind() == std::io::ErrorKind::WouldBlock => break,
                Err(e) if e.kind() == std::io::ErrorKind::ConnectionReset => continue,
                Err(e) => return Err(e),
            }
        }
        let t = Instant::now();
        if t >= next {
            let now = start.elapsed().as_millis() as u64;
            for (to, d) in relay.tick(now) { let _ = sock.send_to(&d, to); }
            next += period;
            if next < t { next = t + period; }
        } else {
            std::thread::sleep((next - t).min(Duration::from_millis(1)));
        }
    }
}
