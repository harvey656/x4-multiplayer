//! Wire protocol v1 (little-endian, one message per UDP datagram).
//! Mirrored by client/native/include/x4mp/protocol.hpp. FlatBuffers can replace
//! this later; the fixed layout keeps Phase 1 dependency-free.

pub const PROTOCOL_VERSION: u8 = 1;

pub const MSG_HELLO: u8 = 1; // c->s: ver u8, sector u32, max_speed f32
pub const MSG_WELCOME: u8 = 2; // s->c: net_id u32
pub const MSG_STATE: u8 = 3; // c->s: seq u32, Transform
pub const MSG_SNAPSHOT: u8 = 4; // s->c: server_ms u32, count u8, [net_id u32, Transform]*
pub const MSG_DESPAWN: u8 = 5; // s->c: net_id u32
pub const MSG_LEAVE: u8 = 6; // c->s
pub const MSG_REJECT: u8 = 7; // s->c: reason u8

pub const TRANSFORM_BYTES: usize = 13 * 4;
pub const MAX_SNAPSHOT_ENTRIES: usize = 20;

#[derive(Clone, Copy, Debug, PartialEq, Default)]
pub struct Transform {
    pub pos: [f32; 3],
    pub rot: [f32; 4], // quaternion x,y,z,w
    pub vel: [f32; 3],
    pub ang_vel: [f32; 3],
}

impl Transform {
    pub fn write(&self, out: &mut Vec<u8>) {
        for v in self.pos.iter().chain(&self.rot).chain(&self.vel).chain(&self.ang_vel) {
            out.extend_from_slice(&v.to_le_bytes());
        }
    }

    pub fn read(b: &[u8]) -> Option<Transform> {
        if b.len() < TRANSFORM_BYTES {
            return None;
        }
        let mut f = [0f32; 13];
        for (i, v) in f.iter_mut().enumerate() {
            *v = f32::from_le_bytes(b[i * 4..i * 4 + 4].try_into().ok()?);
            if !v.is_finite() {
                return None;
            }
        }
        Some(Transform {
            pos: [f[0], f[1], f[2]],
            rot: [f[3], f[4], f[5], f[6]],
            vel: [f[7], f[8], f[9]],
            ang_vel: [f[10], f[11], f[12]],
        })
    }
}

pub fn u32_at(b: &[u8], o: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(o..o + 4)?.try_into().ok()?))
}

pub fn f32_at(b: &[u8], o: usize) -> Option<f32> {
    Some(f32::from_le_bytes(b.get(o..o + 4)?.try_into().ok()?))
}
