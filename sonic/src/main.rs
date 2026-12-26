// SPDX-License-Identifier: GPL-3.0-only
//! diskos-sonic: listens to one song at a time and answers with bliss's 23 numbers for how it sounds. Disco starts it for the
//! sound scan (ui/sonic.c), keeps the list of songs and stores the answers; this program keeps nothing.
//!
//!   diskos-sonic [--share PERCENT] [--cores N] [--piece SECONDS] [--pieces N]
//!
//! One song per line on standard input, tabs between the fields: ID START_MS LENGTH_MS PATH. START and LENGTH pick a track out
//! of a file with a CUE sheet; LENGTH 0 is the whole file. One line per song on standard output:
//!   ok ID SECONDS_HEARD CPU_MS HEX      23 little endian f32
//!   no ID REASON                        this file can't be read; asking again won't help
//! It ends when its input does.
mod resample;

use bliss_audio::Analyzer;
use resample::Resampler;
use std::io::{BufRead, Write};
use std::os::fd::AsRawFd;
use std::time::{Duration, Instant};
use symphonia::core::codecs::audio::AudioDecoderOptions;
use symphonia::core::common::Limit;
use symphonia::core::errors::Error;
use symphonia::core::formats::{probe::Hint, FormatOptions, SeekMode, SeekTo, TrackType};
use symphonia::core::io::{MediaSourceStream, MediaSourceStreamOptions};
use symphonia::core::meta::MetadataOptions;
use symphonia::core::units::Time;

/// How much processor time this may use, in percent of one core. It works for a moment and then sleeps, so the rest of the
/// Disc never waits long.
struct Throttle {
    share: f64,
    cpu: f64,
    wall: Instant,
}
fn cpu_now() -> f64 {
    let mut t: libc::timespec = unsafe { std::mem::zeroed() };
    unsafe { libc::clock_gettime(libc::CLOCK_PROCESS_CPUTIME_ID, &mut t) };
    t.tv_sec as f64 + t.tv_nsec as f64 / 1e9
}
impl Throttle {
    fn new(percent: f64) -> Self {
        Throttle { share: percent / 100., cpu: cpu_now(), wall: Instant::now() }
    }
    fn wait(&mut self) {
        if self.share <= 0. {
            return;
        }
        let (used, passed) = (cpu_now() - self.cpu, self.wall.elapsed().as_secs_f64());
        let ahead = used / self.share - passed;
        if ahead > 0.02 {
            std::thread::sleep(Duration::from_secs_f64(ahead.min(5.)));
        }
        if passed > 5. {
            *self = Throttle::new(self.share * 100.); // unused time isn't saved up
        }
    }
}

struct Job<'a> {
    path: &'a str,
    start: f64,
    len: f64,
}

/// Which parts of a track to listen to: all of it when it is short, else `n` pieces spread evenly over it.
fn pieces(len: f64, piece: f64, n: usize) -> Vec<(f64, f64)> {
    if piece <= 0. || n == 0 || len <= piece * n as f64 * 1.1 {
        return vec![(0., len)];
    }
    let gap = (len - piece * n as f64) / (n as f64 + 1.);
    (0..n).map(|i| (gap + i as f64 * (piece + gap), piece)).collect()
}

fn listen(job: &Job, piece: f64, n: usize, throttle: &mut Throttle) -> Result<(f64, Vec<f32>), String> {
    let file = std::fs::File::open(job.path).map_err(|e| e.to_string())?;
    let fd = file.try_clone().map_err(|e| e.to_string())?;
    let result = listen_file(file, job, piece, n, throttle);
    // the file was read only for this: don't let it push Disco's own files out of memory
    unsafe { libc::posix_fadvise(fd.as_raw_fd(), 0, 0, libc::POSIX_FADV_DONTNEED) };
    result
}

fn listen_file(file: std::fs::File, job: &Job, piece: f64, n: usize, throttle: &mut Throttle) -> Result<(f64, Vec<f32>), String> {
    let err = |e: Error| e.to_string().replace(['\n', '\t'], " ");
    let mss = MediaSourceStream::new(Box::new(file), MediaSourceStreamOptions::default());
    let mut hint = Hint::new();
    if let Some((_, ext)) = job.path.rsplit_once('.') {
        hint.with_extension(ext);
    }
    let meta = MetadataOptions::default().limit_visual_bytes(Limit::Maximum(0)).limit_tag_bytes(Limit::Maximum(4096));
    let mut format = symphonia::default::get_probe().probe(&hint, mss, FormatOptions::default(), meta).map_err(err)?;
    let track = format.default_track(TrackType::Audio).ok_or("no music in it")?;
    let id = track.id;
    let known = track.time_base.zip(track.num_frames).and_then(|(tb, d)| tb.calc_time(symphonia::core::units::Timestamp::from(d as i64)));
    let params = track.codec_params.as_ref().and_then(|p| p.audio()).ok_or("no music in it")?;
    let mut decoder = symphonia::default::get_codecs().make_audio_decoder(params, &AudioDecoderOptions::default()).map_err(err)?;
    let whole = known.map_or(0., |t| t.as_secs_f64());
    let len = if job.len > 0. { job.len } else { (whole - job.start).max(0.) };

    let mut analyzer = Analyzer::new().map_err(|e| e.to_string())?;
    let mut heard = 0f64;
    let (mut samples, mut mono, mut out) = (Vec::<f32>::new(), Vec::<f32>::new(), Vec::<f32>::new());
    let mut errors = 0;
    // a length nobody knows: from the start to the end
    let parts = if len > 0. { pieces(len, piece, n) } else { vec![(0., f64::MAX)] };
    for (from, want) in parts {
        let from = from + job.start;
        if from > 0. {
            let time = Time::try_from_secs_f64(from).ok_or("bad position")?;
            if let Err(e) = format.seek(SeekMode::Coarse, SeekTo::Time { time, track_id: Some(id) }) {
                if heard == 0. && job.start > 0. {
                    return Err(err(e));
                }
                break; // a track that can't be searched: what was heard has to do
            }
            decoder.reset();
        }
        let mut resampler: Option<(u32, Resampler)> = None;
        let mut got = 0f64;
        while got < want {
            let packet = match format.next_packet() {
                Ok(Some(p)) => p,
                Ok(None) => break,
                Err(Error::ResetRequired) => break,
                Err(e) if heard + got == 0. => return Err(err(e)),
                Err(_) => break,
            };
            if packet.track_id != id {
                continue;
            }
            let decoded = match decoder.decode(&packet) {
                Ok(d) => d,
                Err(Error::DecodeError(_)) | Err(Error::IoError(_)) => {
                    errors += 1;
                    if errors > 200 {
                        return Err("too many errors in it".into());
                    }
                    continue;
                }
                Err(e) => return Err(err(e)),
            };
            if decoded.frames() == 0 {
                continue;
            }
            let (rate, channels) = (decoded.spec().rate(), decoded.spec().channels().count());
            samples.resize(decoded.samples_interleaved(), 0.);
            decoded.copy_to_slice_interleaved(&mut samples);
            // stereo to mono the way ffmpeg and bliss do it
            let gain = if channels == 2 { std::f32::consts::FRAC_1_SQRT_2 } else { 1. / channels as f32 };
            mono.clear();
            match channels {
                1 => mono.extend_from_slice(&samples),
                2 => mono.extend(samples.chunks_exact(2).map(|f| (f[0] + f[1]) * gain)),
                _ => mono.extend(samples.chunks_exact(channels).map(|f| f.iter().sum::<f32>() * gain)),
            }
            if resampler.as_ref().map(|r| r.0) != Some(rate) {
                resampler = Some((rate, Resampler::new(rate).ok_or("a sample rate it can't use")?));
            }
            out.clear();
            if let Some((_, r)) = resampler.as_mut() {
                r.push(&mono, &mut out);
            }
            got += mono.len() as f64 / rate as f64;
            analyzer.push(&out).map_err(|e| e.to_string())?;
            throttle.wait();
        }
        heard += got;
    }
    let values = analyzer.finish().map_err(|e| e.to_string())?;
    if values.iter().any(|v| !v.is_finite()) {
        return Err("no useful sound in it".into());
    }
    Ok((heard, values))
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let opt = |name: &str, or: f64| args.iter().position(|a| a == name).and_then(|i| args.get(i + 1)).and_then(|v| v.parse().ok()).unwrap_or(or);
    let (share, cores) = (opt("--share", 0.), opt("--cores", 0.) as usize);
    let (piece, n) = (opt("--piece", 0.), opt("--pieces", 1.) as usize);
    unsafe {
        libc::prctl(libc::PR_SET_PDEATHSIG, libc::SIGKILL);
        libc::setpriority(libc::PRIO_PROCESS as _, 0, 19);
        libc::syscall(libc::SYS_ioprio_set, 1, 0, 3 << 13); // the card, too, only when nobody else wants it
        let idle: libc::sched_param = std::mem::zeroed();
        libc::sched_setscheduler(0, libc::SCHED_IDLE, &idle);
        if cores > 0 {
            let mut set: libc::cpu_set_t = std::mem::zeroed();
            let have = libc::sysconf(libc::_SC_NPROCESSORS_CONF).max(1) as usize;
            for i in 0..cores.min(have) {
                libc::CPU_SET(have - 1 - i, &mut set); // the last ones: the first does the interrupts
            }
            libc::sched_setaffinity(0, std::mem::size_of_val(&set), &set);
        }
    }
    // the first one to go when memory runs out, never the player or the interface
    let _ = std::fs::write("/proc/self/oom_score_adj", "1000");

    let mut throttle = Throttle::new(share);
    let stdout = std::io::stdout();
    for line in std::io::stdin().lock().split(b'\n') {
        let Ok(line) = line else { break };
        let line = String::from_utf8_lossy(&line).into_owned();
        let f: Vec<&str> = line.splitn(4, '\t').collect();
        if f.len() != 4 {
            continue;
        }
        let ms = |s: &str| s.parse::<f64>().unwrap_or(0.) / 1000.;
        let before = cpu_now();
        let answer = match listen(&Job { path: f[3], start: ms(f[1]), len: ms(f[2]) }, piece, n, &mut throttle) {
            Ok((heard, v)) => {
                let hex: String = v.iter().flat_map(|x| x.to_le_bytes()).map(|b| format!("{b:02x}")).collect();
                format!("ok\t{}\t{:.0}\t{:.0}\t{}\n", f[0], heard, (cpu_now() - before) * 1000., hex)
            }
            Err(e) => format!("no\t{}\t{}\n", f[0], e),
        };
        let mut o = stdout.lock();
        if o.write_all(answer.as_bytes()).and_then(|_| o.flush()).is_err() {
            break;
        }
    }
}
