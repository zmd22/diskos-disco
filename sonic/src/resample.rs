// SPDX-License-Identifier: GPL-3.0-only
//! Brings music of any sample rate down to the 22050 Hz bliss works with, a block at a time: a windowed sinc, one set of
//! coefficients per phase. Cheaper on the Disc than a resampler that works with FFTs, and small in memory.
use std::f64::consts::PI;

const OUT: u32 = 22050;
/// Zero crossings of the sinc on each side. More would only sharpen the edge at 10 kHz, where bliss listens least.
const WINGS: f64 = 12.;

pub struct Resampler {
    up: usize,
    down: usize,
    taps: usize,
    coeffs: Vec<f32>, // `up` phases of `taps` each
    buf: Vec<f32>,
    pos: usize, // first sample in `buf` the next output needs
    phase: usize,
}

fn gcd(a: u32, b: u32) -> u32 {
    if b == 0 { a } else { gcd(b, a % b) }
}

impl Resampler {
    pub fn new(rate: u32) -> Option<Self> {
        let g = gcd(rate, OUT);
        let (up, down) = ((OUT / g) as usize, (rate / g) as usize);
        if up > 2000 || rate < 8000 {
            return None; // no real sample rate
        }
        // cut a little below the lower of the two Nyquist frequencies, in cycles per input sample
        let cut = 0.5 * 0.95 * (OUT.min(rate) as f64) / rate as f64;
        let half = WINGS / (2. * cut);
        let taps = (2. * half).ceil() as usize + 1;
        let mut coeffs = vec![0f32; up * taps];
        for p in 0..up {
            let row = &mut coeffs[p * taps..(p + 1) * taps];
            let centre = (taps / 2) as f64 + p as f64 / up as f64;
            let mut sum = 0.;
            for (i, c) in row.iter_mut().enumerate() {
                let x = i as f64 - centre;
                let sinc = if x.abs() < 1e-9 { 2. * cut } else { (2. * PI * cut * x).sin() / (PI * x) };
                let w = x / (half + 1.);
                let hann = if w.abs() < 1. { 0.5 + 0.5 * (PI * w).cos() } else { 0. };
                *c = (sinc * hann) as f32;
                sum += sinc * hann;
            }
            for c in row.iter_mut() {
                *c = (*c as f64 / sum) as f32;
            }
        }
        Some(Resampler { up, down, taps, coeffs, buf: vec![0.; taps / 2], pos: 0, phase: 0 })
    }

    pub fn push(&mut self, mono: &[f32], out: &mut Vec<f32>) {
        if self.up == self.down {
            out.extend_from_slice(mono);
            return;
        }
        self.buf.extend_from_slice(mono);
        while self.pos + self.taps <= self.buf.len() {
            let x = &self.buf[self.pos..self.pos + self.taps];
            let c = &self.coeffs[self.phase * self.taps..(self.phase + 1) * self.taps];
            // four sums side by side: no long chain of additions that each wait for the one before
            let mut s = [0f32; 4];
            for (a, b) in x.chunks_exact(4).zip(c.chunks_exact(4)) {
                for k in 0..4 {
                    s[k] += a[k] * b[k];
                }
            }
            let done = self.taps & !3;
            let tail: f32 = x[done..].iter().zip(&c[done..]).map(|(a, b)| a * b).sum();
            out.push(s[0] + s[1] + s[2] + s[3] + tail);
            self.phase += self.down;
            self.pos += self.phase / self.up;
            self.phase %= self.up;
        }
        let used = self.pos.min(self.buf.len());
        self.buf.drain(..used);
        self.pos -= used;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone(rate: u32, hz: f64) -> f64 {
        let mut r = Resampler::new(rate).unwrap();
        let x: Vec<f32> = (0..rate).map(|n| (2. * PI * hz * n as f64 / rate as f64).sin() as f32).collect();
        let mut y = Vec::new();
        for c in x.chunks(1000) {
            r.push(c, &mut y);
        }
        assert!((y.len() as i64 - OUT as i64).abs() < 40, "{rate}: {} samples", y.len());
        let mid = &y[2000..20000];
        (mid.iter().map(|v| (*v as f64).powi(2)).sum::<f64>() / mid.len() as f64).sqrt()
    }

    #[test]
    fn keeps_music_and_drops_what_does_not_fit() {
        for rate in [22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000] {
            assert!((tone(rate, 1000.) - 0.7071).abs() < 0.01, "{rate}");
            if rate > 30000 {
                assert!(tone(rate, 14000.) < 0.005, "{rate}"); // would fold back into the music
            }
        }
        assert!((tone(16000, 1000.) - 0.7071).abs() < 0.01);
    }
}
