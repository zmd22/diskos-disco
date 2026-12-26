//! The song analysis of bliss-audio 0.14.0 (https://github.com/Polochon-street/bliss-rs), GPL-3.0-only,
//! by Polochon-street and contributors. Cut down for the Disc: see README.md for what was left out and changed.

mod analyzer;
mod aubio;
mod chroma;
mod misc;
mod temporal;
mod timbral;
mod utils;

pub use analyzer::Analyzer;
use thiserror::Error;

/// The sample rate the raw samples (one channel, f32) must have.
pub const SAMPLE_RATE: u32 = 22050;
/// The number of values an analysis has.
pub const NUMBER_FEATURES: usize = 23;

#[derive(Error, Clone, Debug, PartialEq, Eq)]
/// Umbrella type for bliss error types
pub enum BlissError {
    #[error("error happened while analyzing file - {0}")]
    /// An error happened during the analysis of the song's samples by bliss.
    AnalysisError(String),
}

/// bliss error type
pub type BlissResult<T> = Result<T, BlissError>;
