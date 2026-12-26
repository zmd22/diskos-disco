//! Streaming analysis of songs.
//!
//! See [Analyzer].

use crate::chroma::ChromaDesc;
use crate::misc::LoudnessDesc;
use crate::temporal::BPMDesc;
use crate::timbral::{SpectralDesc, ZeroCrossingRateDesc};
use crate::utils::Framer;
use crate::{BlissError, BlissResult, NUMBER_FEATURES, SAMPLE_RATE};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::{self, Receiver, SyncSender};
use std::sync::Arc;
use std::thread::{self, JoinHandle};

/// The minimum number of samples a song needs to be analyzed, i.e. the
/// largest window used by a descriptor.
pub(crate) const MINIMUM_SAMPLES: usize = {
    let windows = [
        BPMDesc::WINDOW_SIZE,
        ChromaDesc::WINDOW_SIZE,
        SpectralDesc::WINDOW_SIZE,
        LoudnessDesc::WINDOW_SIZE,
    ];
    let mut max = 0;
    let mut i = 0;
    while i < windows.len() {
        if windows[i] > max {
            max = windows[i];
        }
        i += 1;
    }
    max
};

/// Samples are handed to the analysis threads in chunks of this size
/// (~0.75 seconds of audio).
const CHUNK_SIZE: usize = 1 << 14;
/// Number of chunks that can wait for an analysis thread before
/// [Analyzer::push] blocks.
const CHANNEL_CAPACITY: usize = 2;

/**
 * Compute the features of a song incrementally, without needing the
 * whole song in memory.
 *
 * Push the song's samples with [Analyzer::push] as they are decoded, then
 * call [Analyzer::finish] to get the song's features. The samples must be
 * f32, one channel, with a sampling rate of 22050 Hz.
 *
 * Samples can be pushed in chunks of any size: the analysis doesn't depend
 * on how the song is split. Memory usage is bounded, whatever the length of
 * the song.
 *
 * The descriptors run in their own threads: [Analyzer::push] mostly hands
 * samples over and returns, blocking only if the analysis falls behind.
 *
 */
pub struct Analyzer {
    /// Samples waiting to be sent to the analysis threads.
    pending: Vec<f32>,
    /// Number of samples pushed so far.
    pushed: usize,
    tempo: Worker,
    timbral: Worker,
    chroma: Worker,
    /// Set to stop the analysis threads early, when the analyzer is dropped
    /// before the end of the song.
    abort: Arc<AtomicBool>,
    zcr_desc: ZeroCrossingRateDesc,
    loudness_desc: LoudnessDesc,
    loudness_framer: Framer,
}

impl Analyzer {
    /// Create an analyzer computing the latest version of the features.
    pub fn new() -> BlissResult<Self> {
        let abort = Arc::new(AtomicBool::new(false));

        let mut tempo_desc = BPMDesc::new(SAMPLE_RATE)?;
        let mut tempo_framer = Framer::new(BPMDesc::WINDOW_SIZE, BPMDesc::HOP_SIZE);
        let tempo = Worker::spawn("tempo", &abort, move |chunk| match chunk {
            Some(chunk) => {
                tempo_framer.push(chunk, |window| tempo_desc.do_(window))?;
                Ok(None)
            }
            None => Ok(Some(vec![tempo_desc.get_value()])),
        })?;

        let mut spectral_desc = SpectralDesc::new(SAMPLE_RATE)?;
        let mut spectral_framer = Framer::new(SpectralDesc::WINDOW_SIZE, SpectralDesc::HOP_SIZE);
        let timbral = Worker::spawn("timbral", &abort, move |chunk| match chunk {
            Some(chunk) => {
                spectral_framer.push(chunk, |window| spectral_desc.do_(window))?;
                Ok(None)
            }
            None => {
                let mut values = spectral_desc.get_centroid();
                values.extend(spectral_desc.get_rolloff());
                values.extend(spectral_desc.get_flatness());
                Ok(Some(values))
            }
        })?;

        let mut chroma_desc = ChromaDesc::new(SAMPLE_RATE, 12);
        let chroma = Worker::spawn("chroma", &abort, move |chunk| match chunk {
            Some(chunk) => {
                chroma_desc.do_(chunk)?;
                Ok(None)
            }
            None => Ok(Some(chroma_desc.get_values()?)),
        })?;

        Ok(Analyzer {
            pending: Vec::with_capacity(CHUNK_SIZE),
            pushed: 0,
            tempo,
            timbral,
            chroma,
            abort,
            zcr_desc: ZeroCrossingRateDesc::default(),
            loudness_desc: LoudnessDesc::default(),
            loudness_framer: Framer::new(LoudnessDesc::WINDOW_SIZE, LoudnessDesc::WINDOW_SIZE),
        })
    }

    /// Push the next samples of the song.
    ///
    /// Returns an error if the analysis failed, in which case the analyzer
    /// should be dropped.
    pub fn push(&mut self, mut samples: &[f32]) -> BlissResult<()> {
        while !samples.is_empty() {
            if self.pending.is_empty() && samples.len() >= CHUNK_SIZE {
                // Avoid a copy in `pending` if there's enough to send.
                let (chunk, rest) = samples.split_at(CHUNK_SIZE);
                self.send(Arc::from(chunk))?;
                samples = rest;
                continue;
            }
            let taken = (CHUNK_SIZE - self.pending.len()).min(samples.len());
            self.pending.extend_from_slice(&samples[..taken]);
            samples = &samples[taken..];
            if self.pending.len() == CHUNK_SIZE {
                self.flush()?;
            }
        }
        Ok(())
    }

    /// Number of samples pushed so far.
    pub fn samples_pushed(&self) -> usize {
        self.pushed + self.pending.len()
    }

    fn flush(&mut self) -> BlissResult<()> {
        if self.pending.is_empty() {
            return Ok(());
        }
        let chunk = Arc::from(&self.pending[..]);
        self.pending.clear();
        self.send(chunk)
    }

    fn send(&mut self, chunk: Arc<[f32]>) -> BlissResult<()> {
        // These are cheap enough to not need their own thread.
        self.zcr_desc.do_(&chunk);
        let loudness_desc = &mut self.loudness_desc;
        self.loudness_framer.push(&chunk, |window| {
            loudness_desc.do_(window);
            Ok(())
        })?;
        self.tempo.send(chunk.clone())?;
        self.timbral.send(chunk.clone())?;
        self.pushed += chunk.len();
        self.chroma.send(chunk)
    }

    /// Signal the end of the song, and return its analysis.
    pub fn finish(mut self) -> BlissResult<Vec<f32>> {
        self.flush()?;
        let loudness_desc = &mut self.loudness_desc;
        self.loudness_framer.finish_partial(|window| {
            loudness_desc.do_(window);
            Ok(())
        })?;
        // Wait for all threads, even if one of them failed.
        let tempo = self.tempo.join();
        let timbral = self.timbral.join();
        let chroma = self.chroma.join();
        if self.pushed < MINIMUM_SAMPLES {
            return Err(BlissError::AnalysisError(String::from(
                "empty or too short song.",
            )));
        }
        let (tempo, timbral, chroma) = (tempo?, timbral?, chroma?);

        let mut result = tempo;
        result.push(self.zcr_desc.get_value());
        result.extend_from_slice(&timbral);
        result.extend_from_slice(&self.loudness_desc.get_value());
        result.extend_from_slice(&chroma);
        if result.len() != NUMBER_FEATURES {
            return Err(BlissError::AnalysisError(
                "Too many or too little features were provided at the end of
                        the analysis."
                    .to_string(),
            ));
        };
        Ok(result)
    }
}

impl Drop for Analyzer {
    fn drop(&mut self) {
        // Makes the threads stop as soon as possible if the analysis wasn't
        // finished. Dropping the workers closes their channels.
        self.abort.store(true, Ordering::Relaxed);
    }
}

/// A thread running a descriptor on the chunks it receives.
struct Worker {
    name: &'static str,
    sender: Option<SyncSender<Arc<[f32]>>>,
    handle: Option<JoinHandle<BlissResult<Vec<f32>>>>,
}

impl Worker {
    /// Spawn a thread calling `process(Some(chunk))` on every chunk sent
    /// to it, and then `process(None)` to get the descriptor's values once
    /// the channel is closed.
    fn spawn<F>(name: &'static str, abort: &Arc<AtomicBool>, mut process: F) -> BlissResult<Self>
    where
        F: FnMut(Option<&[f32]>) -> BlissResult<Option<Vec<f32>>> + Send + 'static,
    {
        let (sender, receiver): (_, Receiver<Arc<[f32]>>) = mpsc::sync_channel(CHANNEL_CAPACITY);
        let abort = abort.clone();
        let aborted = move || BlissError::AnalysisError(format!("{name} analysis aborted"));
        let handle = thread::Builder::new()
            .name(format!("bliss-{name}"))
            .spawn(move || {
                for chunk in receiver {
                    if abort.load(Ordering::Relaxed) {
                        return Err(aborted());
                    }
                    process(Some(&chunk))?;
                }
                if abort.load(Ordering::Relaxed) {
                    return Err(aborted());
                }
                process(None)?.ok_or_else(aborted)
            })
            .map_err(|e| {
                BlissError::AnalysisError(format!("could not spawn the {name} thread: {e}"))
            })?;
        Ok(Worker {
            name,
            sender: Some(sender),
            handle: Some(handle),
        })
    }

    fn send(&mut self, chunk: Arc<[f32]>) -> BlissResult<()> {
        let sent = match &self.sender {
            Some(sender) => sender.send(chunk).is_ok(),
            None => false,
        };
        if sent {
            return Ok(());
        }
        // The thread stopped because of an error: report it.
        match self.join() {
            Err(e) => Err(e),
            Ok(_) => Err(BlissError::AnalysisError(format!(
                "the {} analysis stopped unexpectedly",
                self.name
            ))),
        }
    }

    /// Close the channel and wait for the descriptor's values.
    fn join(&mut self) -> BlissResult<Vec<f32>> {
        self.sender.take();
        let name = self.name;
        match self.handle.take() {
            Some(handle) => handle.join().map_err(|_| {
                BlissError::AnalysisError(format!("the {name} analysis thread panicked"))
            })?,
            None => Err(BlissError::AnalysisError(format!(
                "the {name} analysis already stopped"
            ))),
        }
    }
}
