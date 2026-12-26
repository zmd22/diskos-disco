extern crate rustfft;
use crate::{BlissError, BlissResult};
use ndarray::{s, Array, Array1};
use rustfft::num_complex::Complex;
use rustfft::num_traits::Zero;
use rustfft::{Fft, FftPlanner};
use std::f32::consts::PI;
use std::sync::Arc;

/// Streaming version of [stft].
///
/// Feeding a signal to [StreamingStft::push] in chunks of any size, then
/// calling [StreamingStft::finish], hands out exactly the same frames, in the
/// same order, as `stft(signal, window_length, hop_length)` would compute
/// (reflect-padding at both ends included), while only keeping about one
/// window of samples in memory.
///
/// Frames are handed out as the magnitudes of the first
/// `window_length / 2 + 1` FFT bins. They are `f32` because that is the
/// precision they are computed in: [stft] merely casts them to `f64`.
pub(crate) struct StreamingStft {
    window_length: usize,
    hop_length: usize,
    hann_window: Vec<f32>,
    fft: Arc<dyn Fft<f32>>,
    fft_buffer: Vec<Complex<f32>>,
    fft_scratch: Vec<Complex<f32>>,
    magnitudes: Vec<f32>,
    /// Pushed samples that may still be needed, starting at the absolute
    /// sample index `buffer_start`.
    buffer: Vec<f32>,
    buffer_start: usize,
    /// Total number of samples pushed so far.
    received: usize,
    /// Index of the next frame to compute.
    next_frame: usize,
}

impl StreamingStft {
    /// Pushed samples are processed by slices of this size, so that pushing
    /// a whole song at once doesn't copy all of it in the internal buffer.
    const MAX_SLICE: usize = 1 << 16;

    pub fn new(window_length: usize, hop_length: usize) -> Self {
        assert!(hop_length > 0 && window_length >= 2);
        let fft = FftPlanner::new().plan_fft_forward(window_length);
        let fft_scratch = vec![Complex::zero(); fft.get_inplace_scratch_len()];
        StreamingStft {
            window_length,
            hop_length,
            hann_window: (0..window_length)
                .map(|n| 0.5 - 0.5 * f32::cos(2. * n as f32 * PI / (window_length as f32)))
                .collect(),
            fft,
            fft_buffer: vec![Complex::zero(); window_length],
            fft_scratch,
            magnitudes: vec![0.; window_length / 2 + 1],
            buffer: Vec::new(),
            buffer_start: 0,
            received: 0,
            next_frame: 0,
        }
    }

    fn pad(&self) -> usize {
        self.window_length / 2
    }

    /// Whether the signal pushed so far is long enough for [StreamingStft::finish]
    /// to succeed.
    pub fn is_long_enough(&self) -> bool {
        self.received >= self.pad() + 2
    }

    /// Push the next samples of the signal, calling `on_frame` on every frame
    /// that can be computed with them.
    pub fn push(
        &mut self,
        samples: &[f32],
        mut on_frame: impl FnMut(&[f32]) -> BlissResult<()>,
    ) -> BlissResult<()> {
        for slice in samples.chunks(Self::MAX_SLICE) {
            self.buffer.extend_from_slice(slice);
            self.received += slice.len();
            // A frame is ready when all the samples it covers have been
            // received, and the reflect-padding of the beginning (that
            // reaches up to sample number `pad`) is available.
            while self.next_frame * self.hop_length + self.pad() <= self.received
                && self.received > self.pad()
            {
                self.compute_frame(None);
                on_frame(&self.magnitudes)?;
                self.next_frame += 1;
            }
            // Only keep what the next frames will need (with hop_length >
            // window_length, the next frame might start after `received`).
            let keep_from = (self.next_frame * self.hop_length)
                .saturating_sub(self.pad())
                .min(self.received);
            if keep_from > self.buffer_start {
                self.buffer.drain(..keep_from - self.buffer_start);
                self.buffer_start = keep_from;
            }
        }
        Ok(())
    }

    /// Signal that the whole signal has been pushed, computing the remaining
    /// frames (the ones reflect-padded at the end).
    pub fn finish(
        &mut self,
        mut on_frame: impl FnMut(&[f32]) -> BlissResult<()>,
    ) -> BlissResult<()> {
        let len = self.received;
        if !self.is_long_enough() {
            return Err(BlissError::AnalysisError(format!(
                "signal too short to compute a STFT with a window of {} samples.",
                self.window_length,
            )));
        }
        // Same frame count as `stft`, f32 rounding included.
        let n_frames =
            ((len as f32 / self.hop_length as f32).ceil() as usize).min(len / self.hop_length + 1);
        while self.next_frame < n_frames {
            self.compute_frame(Some(len));
            on_frame(&self.magnitudes)?;
            self.next_frame += 1;
        }
        Ok(())
    }

    /// Compute the magnitudes of frame `self.next_frame`. `len` is the length
    /// of the signal if it is known, i.e. if the end of the signal might need
    /// to be reflect-padded.
    fn compute_frame(&mut self, len: Option<usize>) {
        let window_length = self.window_length;
        // Signal index of the first sample of the window, which can be
        // negative because of the padding.
        let first = (self.next_frame * self.hop_length) as isize - self.pad() as isize;
        let samples = |j: isize| -> f32 {
            let index = match len {
                _ if j < 0 => (-j) as usize,
                Some(len) if j as usize >= len => 2 * (len - 1) - j as usize,
                _ => j as usize,
            };
            self.buffer[index - self.buffer_start]
        };
        if first >= 0 && first as usize + window_length <= self.received {
            let offset = first as usize - self.buffer_start;
            let window = &self.buffer[offset..offset + window_length];
            for ((c, &x), &w) in self
                .fft_buffer
                .iter_mut()
                .zip(window)
                .zip(&self.hann_window)
            {
                *c = Complex::new(x * w, 0.);
            }
        } else {
            for (i, (c, &w)) in self
                .fft_buffer
                .iter_mut()
                .zip(&self.hann_window)
                .enumerate()
            {
                *c = Complex::new(samples(first + i as isize) * w, 0.);
            }
        }
        self.fft
            .process_with_scratch(&mut self.fft_buffer, &mut self.fft_scratch);
        for (m, x) in self.magnitudes.iter_mut().zip(&self.fft_buffer) {
            *m = (x.re * x.re + x.im * x.im).sqrt();
        }
    }
}

/// Reproduces `signal.windows(window).step_by(hop)` over a signal that is
/// pushed in chunks of arbitrary sizes, without having the whole signal in
/// memory.
///
/// With `hop == window` and a call to [Framer::finish_partial] at the end,
/// it reproduces `signal.chunks(window)` instead.
pub(crate) struct Framer {
    window: usize,
    hop: usize,
    /// The pushed samples that haven't been fully consumed yet, starting at
    /// the beginning of the next window. Always shorter than `window`.
    pending: Vec<f32>,
    /// Used to make windows straddling two pushes contiguous.
    scratch: Vec<f32>,
}

impl Framer {
    pub fn new(window: usize, hop: usize) -> Self {
        assert!(hop > 0 && hop <= window);
        Framer {
            window,
            hop,
            pending: Vec::with_capacity(window),
            scratch: Vec::with_capacity(window),
        }
    }

    /// Push the next samples of the signal, calling `on_window` on every
    /// window that can be formed with them.
    pub fn push(
        &mut self,
        samples: &[f32],
        mut on_window: impl FnMut(&[f32]) -> BlissResult<()>,
    ) -> BlissResult<()> {
        let pending_len = self.pending.len();
        let total = pending_len + samples.len();
        // Start of the current window in the concatenation of `pending`
        // and `samples`.
        let mut start = 0;
        while start + self.window <= total {
            if start < pending_len {
                self.scratch.clear();
                self.scratch.extend_from_slice(&self.pending[start..]);
                self.scratch
                    .extend_from_slice(&samples[..self.window - (pending_len - start)]);
                on_window(&self.scratch)?;
            } else {
                let offset = start - pending_len;
                on_window(&samples[offset..offset + self.window])?;
            }
            start += self.hop;
        }
        // Since hop <= window, start <= total here.
        if start < pending_len {
            self.pending.drain(..start);
            self.pending.extend_from_slice(samples);
        } else {
            self.pending.clear();
            self.pending
                .extend_from_slice(&samples[start - pending_len..]);
        }
        Ok(())
    }

    /// Call `on_window` on the leftover samples, if any. They are fewer than
    /// `window`, like the last item of `signal.chunks(window)`.
    pub fn finish_partial(
        &mut self,
        mut on_window: impl FnMut(&[f32]) -> BlissResult<()>,
    ) -> BlissResult<()> {
        if !self.pending.is_empty() {
            on_window(&self.pending)?;
            self.pending.clear();
        }
        Ok(())
    }
}

pub(crate) fn mean<T: Clone + Into<f32>>(input: &[T]) -> f32 {
    input.iter().map(|x| x.clone().into()).sum::<f32>() / input.len() as f32
}

pub(crate) trait Normalize {
    const MAX_VALUE: f32;
    const MIN_VALUE: f32;

    fn normalize(&self, value: f32) -> f32 {
        2. * (value - Self::MIN_VALUE) / (Self::MAX_VALUE - Self::MIN_VALUE) - 1.
    }
}

// Essentia algorithm
// https://github.com/MTG/essentia/blob/master/src/algorithms/temporal/zerocrossingrate.cpp
pub(crate) fn number_crossings(input: &[f32]) -> u32 {
    let mut crossings = 0;

    let mut was_positive = input[0] > 0.;

    for &sample in input {
        let is_positive = sample > 0.;
        if was_positive != is_positive {
            crossings += 1;
            was_positive = is_positive;
        }
    }

    crossings
}

// Only works for input of size 256 (or at least of size a multiple
// of 8), with values belonging to [0; 2^65].
// This finely optimized geometric mean courtesy of
// Jacques-Henri Jourdan (https://jhjourdan.mketjh.fr/)
pub(crate) fn geometric_mean(input: &[f32]) -> f32 {
    let mut exponents: i32 = 0;
    let mut mantissas: f64 = 1.;
    for ch in input.as_chunks::<8>().0.iter() {
        let mut m = (ch[0] as f64 * ch[1] as f64) * (ch[2] as f64 * ch[3] as f64);
        m *= 3.273390607896142e150; // 2^500 : avoid underflows and denormals
        m *= (ch[4] as f64 * ch[5] as f64) * (ch[6] as f64 * ch[7] as f64);
        if m == 0. {
            return 0.;
        }
        exponents += (m.to_bits() >> 52) as i32;
        mantissas *= f64::from_bits((m.to_bits() & 0xFFFFFFFFFFFFF) | 0x3FF0000000000000);
    }

    let n = input.len() as u32;
    (((mantissas as f32).log2() + exponents as f32) / n as f32 - (1023. + 500.) / 8.).exp2()
}

pub(crate) fn hz_to_octs_inplace(
    frequencies: &mut Array1<f64>,
    tuning: f64,
    bins_per_octave: u32,
) -> &mut Array1<f64> {
    let a440 = 440.0 * 2_f64.powf(tuning / f64::from(bins_per_octave));

    *frequencies /= a440 / 16.;
    frequencies.mapv_inplace(f64::log2);
    frequencies
}

#[allow(dead_code)]
pub(crate) fn convolve(input: &Array1<f64>, kernel: &Array1<f64>) -> Array1<f64> {
    let mut common_length = input.len() + kernel.len();
    if !common_length.is_multiple_of(2) {
        common_length -= 1;
    }
    let mut padded_input = Array::from_elem(common_length, Complex::zero());
    padded_input
        .slice_mut(s![..input.len()])
        .assign(&input.mapv(|x| Complex::new(x, 0.)));
    let mut padded_kernel = Array::from_elem(common_length, Complex::zero());
    padded_kernel
        .slice_mut(s![..kernel.len()])
        .assign(&kernel.mapv(|x| Complex::new(x, 0.)));

    let mut planner = FftPlanner::new();
    let forward = planner.plan_fft_forward(common_length);
    forward.process(padded_input.as_slice_mut().unwrap());
    forward.process(padded_kernel.as_slice_mut().unwrap());

    let mut multiplication = padded_input * padded_kernel;

    let mut planner = FftPlanner::new();
    let back = planner.plan_fft_inverse(common_length);
    back.process(multiplication.as_slice_mut().unwrap());

    let multiplication_length = multiplication.len() as f64;
    let multiplication = multiplication
        .slice_move(s![
            (kernel.len() - 1) / 2..(kernel.len() - 1) / 2 + input.len()
        ])
        .mapv(|x| x.re);
    multiplication / multiplication_length
}
