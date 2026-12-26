//! Chroma feature extraction module.
//!
//! Contains functions to compute the chromagram of a song, and
//! then from this chromagram extract the song's tone and mode
//! (minor / major).
extern crate noisy_float;

use crate::utils::{hz_to_octs_inplace, Normalize, StreamingStft};
use crate::{BlissError, BlissResult};
use ndarray::{arr1, arr2, s, Array, Array1, Array2, ArrayViewMut2, Axis, Zip};
use ndarray_stats::interpolate::Midpoint;
use ndarray_stats::QuantileExt;
use noisy_float::prelude::*;
use std::collections::VecDeque;

/**
 * General object holding the chroma descriptor.
 *
 * Current chroma descriptors are interval features (see
 * https://speech.di.uoa.gr/ICMC-SMC-2014/images/VOL_2/1461.pdf).
 *
 * The song can be streamed through [ChromaDesc::do_], with only a bounded
 * amount of memory used, whatever the length of the song.
 *
 * # Streaming and tuning
 *
 * Computing the chroma of a frame requires to know the tuning of the song,
 * which is estimated from all of its frames. To avoid keeping the spectrum
 * of the whole song in memory, the spectra of the last
 * [FIFO_FRAMES](ChromaDesc::FIFO_FRAMES) frames are kept in a queue. When it
 * is full, the chroma of its oldest [BLOCK_FRAMES](ChromaDesc::BLOCK_FRAMES)
 * frames is computed, using a tuning estimated from every frame seen so
 * far - including the ones still in the queue, so every frame benefits
 * from at least `FIFO_FRAMES - BLOCK_FRAMES` frames of "lookahead".
 *
 * As a result, songs shorter than `FIFO_FRAMES` frames (~100 seconds) get the
 * exact same tuning as if the whole song had been processed at once, and
 * longer songs get a tuning that is very close to it.
 */
#[doc(hidden)]
pub struct ChromaDesc {
    stft: StreamingStft,
    state: ChromaState,
}

/// Everything in the chroma descriptor except the STFT, so that the STFT's
/// callback can borrow it.
struct ChromaState {
    sample_rate: u32,
    n_chroma: u32,
    pitch_tracker: PitchTracker,
    /// Magnitude spectra of the frames waiting for their chroma to be
    /// computed, oldest first.
    pending_spectra: VecDeque<Vec<f32>>,
    /// Number of frames in `pending_spectra`.
    pending_frames: usize,
    /// Buffers of processed frames, reused for the next frames.
    free_spectra: Vec<Vec<f32>>,
    /// Buffer holding the spectrum of the block being processed.
    block: Vec<f64>,
    /// Tuning histogram bin and magnitude of the peaks of the pending
    /// frames, frame after frame.
    pending_peaks: VecDeque<(u8, f64)>,
    /// Number of peaks for each pending frame.
    pending_peak_counts: VecDeque<usize>,
    /// Tuning histogram of the frames whose chroma has already been computed.
    processed_histogram: TuningHistogram,
    /// The sum over all the frames of their interval features.
    interval_features_sum: Array1<f64>,
    /// Number of frames whose interval features have been summed.
    processed_frames: usize,
    /// The last chroma filter used, along with its tuning.
    filter: Option<(f64, Array2<f64>)>,
    /// The mean interval features, once all frames have been processed.
    result: Option<Array1<f64>>,
}

impl Normalize for ChromaDesc {
    const MAX_VALUE: f32 = 1.0;
    const MIN_VALUE: f32 = 0.;
}

impl ChromaDesc {
    pub const WINDOW_SIZE: usize = 8192;
    pub const HOP_SIZE: usize = 2205;
    /// The maximum number of frames whose spectrum is held in memory
    /// (~2MB, ~13 seconds of audio).
    pub const FIFO_FRAMES: usize = 128;
    /// The number of frames whose chroma is computed at once when the
    /// queue is full.
    pub const BLOCK_FRAMES: usize = 32;
    /// The theoretical maximum value for IC1-6 is each value at (1/2)².
    /// The reason is that extract_interval_features computes the product of the
    /// L1-normalized chroma vector (so all of its values are <= 1) by itself.
    /// The maximum value of this is all coordinates to 1/2 (since dyads will
    /// select three values). The maximum of this is then (1/2)², so the maximum of its
    /// L2 norm is this sqrt(2 * (1/2)²) ~= 0.62. However, real-life simulations shown
    /// that 0.25 is a good ceiling value (see tests).
    pub const MAX_L2_INTERVAL: f32 = 0.25;
    /// The theoretical maximum value for IC7-10 is each value at (1/3)³.
    /// The reason is that extract_interval_features computes the product of the
    /// L1-normalized chroma vector (so all of its values are <= 1) by itself.
    /// The maximum value of this is all coordinates to 1/3 (since triads will
    /// select three values). The maximum of this is then (1/3)³, so the maximum of its
    /// L2 norm is this sqrt(4 * (1/3)³) ~= 0.074. However, real-life simulations shown
    /// that 0.025 is a good ceiling value (see tests).
    pub const MAX_L2_TRIAD: f32 = 0.025;
    /// We are using atan2 to keep the ratio bounded.
    pub const MAX_TRIAD_INTERVAL_RATIO: f32 = std::f32::consts::FRAC_PI_2;

    pub fn new(sample_rate: u32, n_chroma: u32) -> ChromaDesc {
        ChromaDesc {
            stft: StreamingStft::new(ChromaDesc::WINDOW_SIZE, ChromaDesc::HOP_SIZE),
            state: ChromaState {
                sample_rate,
                n_chroma,
                pitch_tracker: PitchTracker::new(sample_rate, ChromaDesc::WINDOW_SIZE),
                pending_spectra: VecDeque::new(),
                pending_frames: 0,
                free_spectra: Vec::new(),
                block: Vec::new(),
                pending_peaks: VecDeque::new(),
                pending_peak_counts: VecDeque::new(),
                processed_histogram: TuningHistogram::new(TUNING_RESOLUTION, BINS_PER_OCTAVE),
                interval_features_sum: Array1::zeros(INTERVAL_TEMPLATES[0].len()),
                processed_frames: 0,
                filter: None,
                result: None,
            },
        }
    }

    /**
     * Process the next chunk of the signal.
     *
     * Successive calls are treated as consecutive parts of the same signal,
     * so the chunks can have any size.
     */
    pub fn do_(&mut self, signal: &[f32]) -> BlissResult<()> {
        let state = &mut self.state;
        self.stft.push(signal, |frame| state.push_frame(frame))
    }

    /// Process the end of the signal, returning the mean interval features
    /// of the song.
    fn finish(&mut self) -> BlissResult<Array1<f64>> {
        if let Some(result) = &self.state.result {
            return Ok(result.to_owned());
        }
        // A signal too short to have a STFT can't have chroma features either.
        if !self.stft.is_long_enough() {
            return Err(BlissError::AnalysisError(String::from("Tried to run the chroma descriptor on an empty array. Run `.do_()` on at least a sample before trying to get values.")));
        }
        let state = &mut self.state;
        self.stft.finish(|frame| state.push_frame(frame))?;
        // All the remaining frames use the final estimate of the tuning.
        let tuning = state.tuning();
        while state.pending_frames > 0 {
            state.process_pending(ChromaDesc::BLOCK_FRAMES, tuning)?;
        }
        let result = &state.interval_features_sum / state.processed_frames as f64;
        state.result = Some(result.to_owned());
        Ok(result)
    }

    /**
     * Get the song's interval features.
     *
     * Return the 6 pitch class set categories, as well as the major, minor,
     * diminished and augmented triads.
     *
     * See this paper https://speech.di.uoa.gr/ICMC-SMC-2014/images/VOL_2/1461.pdf
     * for more information ("Timbre-invariant Audio Features for Style Analysis of Classical
     * Music").
     */
    pub fn get_values(&mut self) -> BlissResult<Vec<f32>> {
        let mut raw_features = self.finish()?;
        let (mut interval_class, mut interval_class_mode) =
            raw_features.view_mut().split_at(Axis(0), 6);
        // Compute those two norms separately because the values for the IC1-6 and IC7-10 don't
        // have the same range.
        let l2_norm_interval_class = interval_class.dot(&interval_class).sqrt();
        let l2_norm_interval_class_mode = interval_class_mode.dot(&interval_class_mode).sqrt();
        if l2_norm_interval_class > 0. {
            interval_class /= l2_norm_interval_class;
        }
        if l2_norm_interval_class_mode > 0. {
            interval_class_mode /= l2_norm_interval_class_mode;
        }
        let mut features = raw_features
            .mapv_into_any(|x| self.normalize(x as f32))
            .to_vec();
        let normalized_l2_norm_interval_class =
            (2. * (l2_norm_interval_class as f32 - 0.) / (Self::MAX_L2_INTERVAL - 0.) - 1.).min(1.);
        features.push(normalized_l2_norm_interval_class);
        let normalized_l2_norm_interval_class_mode =
            (2. * (l2_norm_interval_class_mode as f32 - 0.) / (Self::MAX_L2_TRIAD - 0.) - 1.)
                .min(1.);
        features.push(normalized_l2_norm_interval_class_mode);
        let angle = (20. * l2_norm_interval_class_mode).atan2(l2_norm_interval_class + 1e-12_f64);
        let normalized_ratio =
            2. * (angle as f32 - 0.) / (Self::MAX_TRIAD_INTERVAL_RATIO - 0.) - 1.;
        features.push(normalized_ratio);
        Ok(features)
    }

}

impl ChromaState {
    fn n_bins(&self) -> usize {
        ChromaDesc::WINDOW_SIZE / 2 + 1
    }

    /// Queue a new frame of the STFT, computing the chroma of the oldest
    /// queued frames if the queue is full.
    fn push_frame(&mut self, frame: &[f32]) -> BlissResult<()> {
        let mut spectrum = self.free_spectra.pop().unwrap_or_default();
        spectrum.clear();
        spectrum.extend_from_slice(frame);
        self.pending_spectra.push_back(spectrum);
        self.pending_frames += 1;
        let peaks_before = self.pending_peaks.len();
        let histogram = &self.processed_histogram;
        let peaks = &mut self.pending_peaks;
        self.pitch_tracker.track(frame, |pitch, mag| {
            peaks.push_back((histogram.bin(pitch) as u8, mag));
        });
        self.pending_peak_counts
            .push_back(self.pending_peaks.len() - peaks_before);

        if self.pending_frames == ChromaDesc::FIFO_FRAMES {
            // The tuning histogram of the oldest frames is computed with the
            // magnitude threshold computed on the whole queue, which
            // is more representative of the whole song than the threshold of
            // the oldest frames only.
            let threshold = self.pending_threshold();
            let tuning = self.tuning_with_threshold(threshold);
            let n_peaks: usize = self
                .pending_peak_counts
                .iter()
                .take(ChromaDesc::BLOCK_FRAMES)
                .sum();
            for &(bin, mag) in self.pending_peaks.range(..n_peaks) {
                if threshold.is_some_and(|t| mag >= t) {
                    self.processed_histogram.add_bin(bin as usize);
                }
            }
            self.process_pending(ChromaDesc::BLOCK_FRAMES, tuning)?;
        }
        Ok(())
    }

    /// The median magnitude of the pending peaks, i.e. the threshold above
    /// which they are taken into account to estimate the tuning.
    fn pending_threshold(&self) -> Option<f64> {
        if self.pending_peaks.is_empty() {
            return None;
        }
        let mut mags: Array1<N64> = self.pending_peaks.iter().map(|&(_, m)| n64(m)).collect();
        mags.quantile_axis_mut(Axis(0), n64(0.5), &Midpoint)
            .ok()
            .map(|t| t.into_scalar().into())
    }

    fn tuning_with_threshold(&self, threshold: Option<f64>) -> f64 {
        let mut histogram = self.processed_histogram.clone();
        if let Some(threshold) = threshold {
            for &(bin, mag) in &self.pending_peaks {
                if mag >= threshold {
                    histogram.add_bin(bin as usize);
                }
            }
        }
        histogram.tuning()
    }

    /// The current estimate of the song's tuning, using every frame seen.
    fn tuning(&self) -> f64 {
        self.tuning_with_threshold(self.pending_threshold())
    }

    /// Compute the interval features of the (up to) `n_frames` oldest pending
    /// frames with the given tuning, and remove them from the queue.
    fn process_pending(&mut self, n_frames: usize, tuning: f64) -> BlissResult<()> {
        let n_frames = n_frames.min(self.pending_frames);
        let n_bins = self.n_bins();
        self.block.clear();
        for _ in 0..n_frames {
            let spectrum = self
                .pending_spectra
                .pop_front()
                .expect("there are n_frames pending spectra");
            self.block.extend(spectrum.iter().map(|&x| f64::from(x)));
            self.free_spectra.push(spectrum);
        }
        // Same layout as `stft`'s output.
        let mut spectrum = ArrayViewMut2::from_shape((n_frames, n_bins), &mut self.block)
            .map_err(|e| BlissError::AnalysisError(format!("in chroma: {e}")))?
            .reversed_axes();

        if self.filter.as_ref().is_none_or(|(t, _)| *t != tuning) {
            let filter = chroma_filter(
                self.sample_rate,
                ChromaDesc::WINDOW_SIZE,
                self.n_chroma,
                tuning,
            )?;
            self.filter = Some((tuning, filter));
        }
        let (_, filter) = self.filter.as_ref().expect("filter was just set");
        let chroma = apply_chroma_filter(filter, &mut spectrum);
        self.interval_features_sum += &chroma_interval_features_sum(&chroma);
        self.processed_frames += n_frames;

        self.pending_frames -= n_frames;
        let n_peaks: usize = self.pending_peak_counts.drain(..n_frames).sum();
        self.pending_peaks.drain(..n_peaks);
        Ok(())
    }
}

// Functions below are Rust versions of python notebooks by AudioLabs Erlang
// (https://www.audiolabs-erlangen.de/resources/MIR/FMP/C0/C0.html)
const INTERVAL_TEMPLATES: [[i32; 10]; 12] = [
    [1, 1, 1, 1, 1, 1, 1, 1, 1, 1],
    [1, 0, 0, 0, 0, 0, 0, 0, 0, 0],
    [0, 1, 0, 0, 0, 0, 0, 0, 0, 0],
    [0, 0, 1, 0, 0, 0, 0, 1, 1, 0],
    [0, 0, 0, 1, 0, 0, 1, 0, 0, 1],
    [0, 0, 0, 0, 1, 0, 0, 0, 0, 0],
    [0, 0, 0, 0, 0, 1, 0, 0, 1, 0],
    [0, 0, 0, 0, 0, 0, 1, 1, 0, 0],
    [0, 0, 0, 0, 0, 0, 0, 0, 0, 1],
    [0, 0, 0, 0, 0, 0, 0, 0, 0, 0],
    [0, 0, 0, 0, 0, 0, 0, 0, 0, 0],
    [0, 0, 0, 0, 0, 0, 0, 0, 0, 0],
];

/// The interval feature matrix of a chromagram, summed over its frames.
fn chroma_interval_features_sum(chroma: &Array2<f64>) -> Array1<f64> {
    let chroma = normalize_feature_sequence(&chroma.mapv(|x| (x * 15.).exp()));
    let interval_feature_matrix = extract_interval_features(&chroma, &arr2(&INTERVAL_TEMPLATES));
    interval_feature_matrix.sum_axis(Axis(1))
}

/// The interval feature matrix of a chromagram, averaged over its frames.
fn extract_interval_features(chroma: &Array2<f64>, templates: &Array2<i32>) -> Array2<f64> {
    let mut f_intervals: Array2<f64> = Array::zeros((chroma.shape()[1], templates.shape()[1]));
    for (template, mut f_interval) in templates
        .axis_iter(Axis(1))
        .zip(f_intervals.axis_iter_mut(Axis(1)))
    {
        for shift in 0..12 {
            let mut vec: Vec<i32> = template.to_vec();
            vec.rotate_right(shift);
            let rolled = arr1(&vec);
            let power = Zip::from(chroma.t())
                .and_broadcast(&rolled)
                .map_collect(|&f, &s| f.powi(s))
                .map_axis_mut(Axis(1), |x| x.product());
            f_interval += &power;
        }
    }
    f_intervals.t().to_owned()
}

fn normalize_feature_sequence(feature: &Array2<f64>) -> Array2<f64> {
    let mut normalized_sequence = feature.to_owned();
    for mut column in normalized_sequence.columns_mut() {
        let mut sum = column.mapv(|x| x.abs()).sum();
        if sum < 0.0001 {
            sum = 1.;
        }
        column /= sum;
    }

    normalized_sequence
}

// All the functions below are more than heavily inspired from
// librosa"s code: https://github.com/librosa/librosa/blob/main/librosa/feature/spectral.py#L1165
// chroma(22050, n_fft=5, n_chroma=12)
//
// Could be precomputed, but it takes very little time to compute it
// on the fly compared to the rest of the functions, and we'd lose the
// possibility to tweak parameters.
fn chroma_filter(
    sample_rate: u32,
    n_fft: usize,
    n_chroma: u32,
    tuning: f64,
) -> BlissResult<Array2<f64>> {
    let ctroct = 5.0;
    let octwidth = 2.;
    let n_chroma_float = f64::from(n_chroma);
    let n_chroma2 = (n_chroma_float / 2.0).round() as u32;
    let n_chroma2_float = f64::from(n_chroma2);

    let frequencies = Array::linspace(0., f64::from(sample_rate), n_fft + 1);

    let mut freq_bins = frequencies;
    hz_to_octs_inplace(&mut freq_bins, tuning, n_chroma);
    freq_bins.mapv_inplace(|x| x * n_chroma_float);
    freq_bins[0] = freq_bins[1] - 1.5 * n_chroma_float;

    let mut binwidth_bins = Array::ones(freq_bins.raw_dim());
    binwidth_bins.slice_mut(s![0..freq_bins.len() - 1]).assign(
        &(&freq_bins.slice(s![1..]) - &freq_bins.slice(s![..-1])).mapv(|x| {
            if x <= 1. {
                1.
            } else {
                x
            }
        }),
    );

    let mut d: Array2<f64> = Array::zeros((n_chroma as usize, (freq_bins).len()));
    for (idx, mut row) in d.rows_mut().into_iter().enumerate() {
        row.fill(idx as f64);
    }
    d = -d + &freq_bins;

    d.mapv_inplace(|x| {
        (x + n_chroma2_float + 10. * n_chroma_float) % n_chroma_float - n_chroma2_float
    });
    d = d / binwidth_bins;
    d.mapv_inplace(|x| (-0.5 * (2. * x) * (2. * x)).exp());

    let mut wts = d;
    // Normalize by computing the l2-norm over the columns
    for mut col in wts.columns_mut() {
        let mut sum = col.mapv(|x| x * x).sum().sqrt();
        if sum < f64::MIN_POSITIVE {
            sum = 1.;
        }
        col /= sum;
    }

    freq_bins.mapv_inplace(|x| (-0.5 * ((x / n_chroma_float - ctroct) / octwidth).powi(2)).exp());

    wts *= &freq_bins;

    // np.roll(), np bro
    let mut uninit: Vec<f64> = vec![0.; (wts).len()];
    unsafe {
        uninit.set_len(wts.len());
    }
    let mut b = Array::from(uninit)
        .into_shape_with_order(wts.dim())
        .map_err(|e| BlissError::AnalysisError(format!("in chroma: {e}")))?;
    b.slice_mut(s![-3.., ..]).assign(&wts.slice(s![..3, ..]));
    b.slice_mut(s![..-3, ..]).assign(&wts.slice(s![3.., ..]));

    wts = b;
    let non_aliased = 1 + n_fft / 2;
    Ok(wts.slice_move(s![.., ..non_aliased]))
}

/// Resolution (in semitones) of the tuning estimation.
const TUNING_RESOLUTION: f64 = 0.01;
const BINS_PER_OCTAVE: u32 = 12;

/// Frame-by-frame version of librosa's `piptrack`, keeping only the
/// strictly positive pitches.
struct PitchTracker {
    sample_rate: f64,
    n_fft: usize,
    /// First and last frequency bins within the tracked frequency range.
    beginning: usize,
    end: usize,
}

impl PitchTracker {
    const THRESHOLD: f64 = 0.1;

    fn new(sample_rate: u32, n_fft: usize) -> Self {
        let sample_rate_float = f64::from(sample_rate);
        let fmin = 150.0_f64;
        let fmax = 4000.0_f64.min(sample_rate_float / 2.0);
        let fft_freqs = Array::linspace(0., sample_rate_float / 2., 1 + n_fft / 2);
        // There is always a bin between 150 and 4000Hz for reasonable sample
        // rates and window sizes; default to tracking nothing otherwise.
        let beginning = fft_freqs.iter().position(|&f| (fmin <= f) && (f < fmax));
        let end = fft_freqs.iter().rposition(|&f| (fmin <= f) && (f < fmax));
        let (beginning, end) = match (beginning, end) {
            (Some(b), Some(e)) if e >= b + 3 => (b, e),
            _ => (0, 3),
        };
        PitchTracker {
            sample_rate: sample_rate_float,
            n_fft,
            beginning,
            end,
        }
    }

    /// Call `on_peak(pitch, magnitude)` for every peak of `frame`, a column
    /// of a magnitude spectrogram.
    fn track<T: Copy + Into<f64>>(&self, frame: &[T], mut on_peak: impl FnMut(f64, f64)) {
        let Some(&first) = frame.first() else {
            return;
        };
        let max = frame.iter().fold(first.into(), |acc: f64, &elem| {
            let elem = elem.into();
            if acc > elem {
                acc
            } else {
                elem
            }
        });
        let ref_value = Self::THRESHOLD * max;
        // No need to handle the last bin, since it's always outside of the
        // tracked frequency range for 22.5kHz.
        let beginning = self.beginning;
        for i in 0..self.end.saturating_sub(beginning + 3) {
            let before_elem: f64 = frame[beginning + i].into();
            let elem: f64 = frame[beginning + i + 1].into();
            let after_elem: f64 = frame[beginning + i + 2].into();
            if elem > ref_value && after_elem <= elem && before_elem < elem {
                let avg = 0.5 * (after_elem - before_elem);
                let mut shift = 2. * elem - after_elem - before_elem;
                if shift.abs() < f64::MIN_POSITIVE {
                    shift += 1.;
                }
                shift = avg / shift;
                let pitch =
                    ((i + beginning + 1) as f64 + shift) * self.sample_rate / self.n_fft as f64;
                if pitch > 0. {
                    on_peak(pitch, elem + 0.5 * avg * shift);
                }
            }
        }
    }
}

/// Histogram of the deviation of pitches from the equal temperament (with
/// A440 tuning), in bins of `resolution` semitones between -0.5 and 0.5.
#[derive(Clone)]
struct TuningHistogram {
    resolution: f64,
    bins_per_octave: u32,
    counts: Vec<u64>,
}

impl TuningHistogram {
    fn new(resolution: f64, bins_per_octave: u32) -> Self {
        TuningHistogram {
            resolution,
            bins_per_octave,
            counts: vec![0; ((0.5 - -0.5) / resolution) as usize],
        }
    }

    /// The histogram bin of a strictly positive `frequency`.
    fn bin(&self, frequency: f64) -> usize {
        // Same computation as `hz_to_octs_inplace` with a 0 tuning, without
        // allocating an array.
        let a440 = 440.0 * 2_f64.powf(0.0 / f64::from(12));
        let octs = (frequency / (a440 / 16.)).log2();
        let deviation = f64::from(self.bins_per_octave) * octs % 1.0;
        // Put everything between -0.5 and 0.5.
        let deviation = if deviation >= 0.5 {
            deviation - 1.
        } else {
            deviation
        };
        (((deviation - -0.5) / self.resolution) as usize).min(self.counts.len() - 1)
    }

    fn add_bin(&mut self, bin: usize) {
        self.counts[bin] += 1;
    }

    /// The tuning (in fractions of a bin) the most pitches agree on, or 0 if
    /// the histogram is empty.
    fn tuning(&self) -> f64 {
        let mut max_index = 0;
        for (i, &count) in self.counts.iter().enumerate() {
            if count > self.counts[max_index] {
                max_index = i;
            }
        }
        if self.counts[max_index] == 0 {
            return 0.0;
        }
        // Return the bin with the most reoccuring frequency.
        (-50. + (100. * self.resolution * max_index as f64)) / 100.
    }
}

// Only use this with strictly positive `frequencies`.
/// Compute the chromagram of a magnitude `spectrum` (squared in place),
/// given a filter computed by [chroma_filter].
fn apply_chroma_filter(filter: &Array2<f64>, spectrum: &mut ArrayViewMut2<f64>) -> Array2<f64> {
    spectrum.mapv_inplace(|x| x * x);
    let mut raw_chroma = filter.dot(spectrum);
    for mut row in raw_chroma.columns_mut() {
        let mut sum = row.mapv(|x| x.abs()).sum();
        if sum < f64::MIN_POSITIVE {
            sum = 1.;
        }
        row /= sum;
    }
    raw_chroma
}
