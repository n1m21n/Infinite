use clap::Parser;
use rayon::prelude::*;
use realfft::RealFftPlanner;
use serde::Serialize;
use std::f64::consts::PI;
use std::fs::File;
use std::io::{BufWriter, Write};
use std::path::{Path, PathBuf};
use symphonia::core::audio::SampleBuffer;
use symphonia::core::codecs::DecoderOptions;
use symphonia::core::errors::Error as SymphError;
use symphonia::core::formats::FormatOptions;
use symphonia::core::io::MediaSourceStream;
use symphonia::core::meta::MetadataOptions;
use symphonia::core::probe::Hint;
use walkdir::WalkDir;

const FS: usize = 48000;
const FFT: usize = 4096;
const HOP: usize = 1024;
const BANDS: usize = 32;
const BINS: usize = FFT / 2 + 1;

#[derive(Parser)]
#[command(name = "infinite-audio-features", about = "Fast parallel audio feature extractor matching audio_features.py")]
struct Args {
    #[arg(long)]
    root: PathBuf,
    #[arg(long)]
    out: PathBuf,
    #[arg(long, default_value_t = 30.0)]
    seconds: f64,
}

struct Tables {
    win: Vec<f64>,
    scale: f64,
    freqs: Vec<f64>,
    band_mat: Vec<(usize, usize, f64)>, // sparse (band, bin, weight)
}

impl Tables {
    fn new() -> Self {
        let win: Vec<f64> = (0..FFT)
            .map(|i| 0.5 * (1.0 - (2.0 * PI * (i as f64) / (FFT as f64)).cos()))
            .collect();
        let win_sq_sum: f64 = win.iter().map(|w| w * w).sum();
        let scale = 2.0 / ((FFT as f64) * win_sq_sum);
        let df = (FS as f64) / (FFT as f64);
        let freqs: Vec<f64> = (0..BINS).map(|k| (k as f64) * df).collect();

        let lo = 20.0f64;
        let hi = 20000.0f64.min((FS as f64) * 0.5);
        let mut band_mat = Vec::new();
        for b in 0..BANDS {
            let e0 = lo * (hi / lo).powf((b as f64) / (BANDS as f64));
            let e1 = lo * (hi / lo).powf(((b + 1) as f64) / (BANDS as f64));
            let k_lo = ((e0 / df - 0.5).floor() as isize).max(0) as usize;
            let k_hi = ((e1 / df + 0.5).ceil() as usize).min(BINS - 1);
            for k in k_lo..=k_hi {
                let ov = ((k as f64) + 0.5) * df;
                let ov = ov.min(e1) - (((k as f64) - 0.5) * df).max(e0);
                if ov > 0.0 {
                    band_mat.push((b, k, ov / df));
                }
            }
        }
        Self {
            win,
            scale,
            freqs,
            band_mat,
        }
    }
}

#[derive(Serialize)]
struct AudioRow {
    src: String,
    seconds: f64,
    bands: Vec<f64>,
    peak: f64,
    rms: f64,
    silence: f64,
    corr: Option<f64>,
    onsets: usize,
    crest: f64,
    low: f64,
    mid: f64,
    high: f64,
    centroid: i64,
    rolloff: i64,
    flatness: f64,
    #[serde(skip_serializing_if = "Option::is_none")]
    attack_ms: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    decay_ms: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    env: Option<Vec<f64>>,
}

fn decode_audio(path: &Path, max_seconds: f64) -> Option<(Vec<f64>, Vec<f64>, usize)> {
    let file = File::open(path).ok()?;
    let mss = MediaSourceStream::new(Box::new(file), Default::default());
    let mut hint = Hint::new();
    if let Some(ext) = path.extension().and_then(|e| e.to_str()) {
        hint.with_extension(ext);
    }
    let probed = symphonia::default::get_probe()
        .format(&hint, mss, &FormatOptions::default(), &MetadataOptions::default())
        .ok()?;
    let mut format = probed.format;
    let track = format.default_track()?;
    let track_id = track.id;
    let sr = track.codec_params.sample_rate.unwrap_or(FS as u32) as usize;
    let mut decoder = symphonia::default::get_codecs()
        .make(&track.codec_params, &DecoderOptions::default())
        .ok()?;

    let max_frames = (max_seconds * (sr as f64)) as usize;
    let mut left = Vec::with_capacity(max_frames.min(sr * 10));
    let mut right = Vec::with_capacity(max_frames.min(sr * 10));
    let mut sbuf: Option<SampleBuffer<f32>> = None;

    while left.len() < max_frames {
        let packet = match format.next_packet() {
            Ok(p) => p,
            Err(SymphError::IoError(ref e)) if e.kind() == std::io::ErrorKind::UnexpectedEof => break,
            Err(SymphError::ResetRequired) => {
                decoder.reset();
                continue;
            }
            Err(_) => break,
        };
        if packet.track_id() != track_id {
            continue;
        }
        let decoded = match decoder.decode(&packet) {
            Ok(d) => d,
            Err(SymphError::DecodeError(_)) => continue,
            Err(_) => break,
        };
        let spec = *decoded.spec();
        let ch_count = spec.channels.count().max(1);
        let frames = decoded.frames();
        if sbuf.as_ref().map(|b| b.capacity() < decoded.capacity() * ch_count).unwrap_or(true) {
            sbuf = Some(SampleBuffer::<f32>::new(decoded.capacity() as u64, spec));
        }
        let sb = sbuf.as_mut().unwrap();
        sb.copy_interleaved_ref(decoded);
        let samples = sb.samples();
        let take = frames.min(max_frames - left.len());
        if ch_count == 1 {
            for i in 0..take {
                let v = samples[i] as f64;
                left.push(v);
                right.push(v);
            }
        } else {
            for i in 0..take {
                left.push(samples[i * ch_count] as f64);
                right.push(samples[i * ch_count + 1] as f64);
            }
        }
    }

    if left.len() < 2048 {
        return None;
    }
    Some((left, right, sr))
}

#[inline]
fn round_n(v: f64, digits: i32) -> f64 {
    let f = 10f64.powi(digits);
    (v * f).round() / f
}

fn onset_frames(f: &[f64]) -> usize {
    if f.is_empty() {
        return 0;
    }
    let peak = f.iter().copied().fold(0.0f64, f64::max);
    let floor = (0.1 * peak).max(1e-4);
    let rate = (FS as f64) / (HOP as f64);
    let reach = (0.06 * rate).round().max(1.0) as isize;
    let span = (0.2 * rate).round().max(2.0) as isize;
    let mut count = 0usize;
    let mut last: isize = -1_000_000;
    let len = f.len() as isize;

    for t in 0..len {
        let ft = f[t as usize];
        if ft < floor {
            continue;
        }
        let a = (t - reach).max(0) as usize;
        let b = (t + reach).min(len - 1) as usize;
        let mut w_max = f64::NEG_INFINITY;
        let mut first_max_idx = a;
        for (idx, &val) in f[a..=b].iter().enumerate() {
            if val > w_max {
                w_max = val;
                first_max_idx = a + idx;
            }
        }
        if w_max > ft || (first_max_idx as isize) < t {
            continue;
        }
        let sa = (t - span).max(0) as usize;
        let sb = (t + span).min(len - 1) as usize;
        let mean: f64 = f[sa..=sb].iter().sum::<f64>() / ((sb - sa + 1) as f64);
        if ft < 1.5 * mean || (t - last) <= reach {
            continue;
        }
        count += 1;
        last = t;
    }
    count
}

fn analyse_file(path: &Path, tables: &Tables, max_seconds: f64) -> Option<AudioRow> {
    let (mut l, mut r, _sr) = decode_audio(path, max_seconds)?;
    let n = l.len();

    let mut peak = 0.0f64;
    let mut sq_sum = 0.0f64;
    let mut ll = 0.0f64;
    let mut rr = 0.0f64;
    let mut lr = 0.0f64;
    for i in 0..n {
        let lv = l[i];
        let rv = r[i];
        peak = peak.max(lv.abs()).max(rv.abs());
        sq_sum += lv * lv + rv * rv;
        ll += lv * lv;
        rr += rv * rv;
        lr += lv * rv;
    }
    let rms = (sq_sum / (2.0 * (n as f64))).sqrt();
    let blk = FS / 10;
    let nb = (n / blk).max(1);
    let mut silent_blocks = 0usize;
    if n >= blk {
        for b in 0..nb {
            let s = b * blk;
            let mut ml = 0.0f64;
            let mut mr = 0.0f64;
            for i in s..s + blk {
                ml += l[i] * l[i];
                mr += r[i] * r[i];
            }
            if (ml / (blk as f64)).max(mr / (blk as f64)) < 1e-6 {
                silent_blocks += 1;
            }
        }
    } else if (ll / (n as f64)).max(rr / (n as f64)) < 1e-6 {
        silent_blocks = 1;
    }
    let silence = (silent_blocks as f64) / (nb as f64);
    let den = (ll * rr).sqrt();
    let corr = if den > 0.0 {
        Some(round_n(lr / den, 3))
    } else {
        None
    };

    if n < FFT {
        l.resize(FFT, 0.0);
        r.resize(FFT, 0.0);
    }
    let pad_len = l.len();
    let num_frames = (pad_len - FFT) / HOP + 1;

    let mut planner = RealFftPlanner::<f64>::new();
    let r2c = planner.plan_fft_forward(FFT);
    let mut in_buf = vec![0.0f64; FFT];
    let mut spec_l = r2c.make_output_vec();
    let mut spec_r = r2c.make_output_vec();
    let mut scratch = r2c.make_scratch_vec();

    let mut mean_pw = vec![0.0f64; BINS];
    let mut prev_lm = vec![0.0f64; BINS];
    let mut flux = Vec::with_capacity(num_frames);

    for f_idx in 0..num_frames {
        let s = f_idx * HOP;
        for i in 0..FFT {
            in_buf[i] = l[s + i] * tables.win[i];
        }
        r2c.process_with_scratch(&mut in_buf, &mut spec_l, &mut scratch).ok()?;

        for i in 0..FFT {
            in_buf[i] = r[s + i] * tables.win[i];
        }
        r2c.process_with_scratch(&mut in_buf, &mut spec_r, &mut scratch).ok()?;

        let mut fl = 0.0f64;
        for k in 0..BINS {
            let pl = 0.5 * (spec_l[k].re * spec_l[k].re + spec_l[k].im * spec_l[k].im);
            let pr = 0.5 * (spec_r[k].re * spec_r[k].re + spec_r[k].im * spec_r[k].im);
            let p = (pl + pr) * tables.scale;
            mean_pw[k] += p;
            let lm = (1000.0 * p.sqrt()).ln_1p();
            if f_idx == 0 {
                fl += lm;
            } else {
                let d = lm - prev_lm[k];
                if d > 0.0 {
                    fl += d;
                }
            }
            prev_lm[k] = lm;
        }
        flux.push(fl / (BINS as f64));
    }

    let inv_f = 1.0 / (num_frames.max(1) as f64);
    for v in &mut mean_pw {
        *v *= inv_f;
    }

    let mut bands = vec![0.0f64; BANDS];
    for &(b, k, w) in &tables.band_mat {
        bands[b] += w * mean_pw[k];
    }
    let tot: f64 = bands.iter().sum::<f64>().max(1e-30);
    let low: f64 = bands[..11].iter().sum::<f64>() / tot;
    let mid: f64 = bands[11..22].iter().sum::<f64>() / tot;
    let high: f64 = bands[22..].iter().sum::<f64>() / tot;

    let s_tot: f64 = mean_pw.iter().sum::<f64>().max(1e-30);
    let centroid_val: f64 = mean_pw
        .iter()
        .enumerate()
        .map(|(k, &p)| tables.freqs[k] * p)
        .sum::<f64>()
        / s_tot;

    let thresh = 0.85 * s_tot;
    let mut cum = 0.0f64;
    let mut rolloff_idx = BINS - 1;
    for (k, &p) in mean_pw.iter().enumerate() {
        cum += p;
        if cum >= thresh {
            rolloff_idx = k;
            break;
        }
    }

    let mut log_sum = 0.0f64;
    let mut lin_sum = 0.0f64;
    for &p in &mean_pw[1..] {
        let lin = (p + 1e-20).sqrt();
        log_sum += lin.ln();
        lin_sum += lin;
    }
    let cnt = (BINS - 1) as f64;
    let flatness = ((log_sum / cnt).exp()) / (lin_sum / cnt);

    let onsets = onset_frames(&flux);

    // 10 ms RMS envelope
    let env_n = n / 480;
    let (attack_ms, decay_ms, env) = if env_n > 0 {
        let mut e = Vec::with_capacity(env_n);
        for b in 0..env_n {
            let s = b * 480;
            let mut sl = 0.0f64;
            let mut sr_v = 0.0f64;
            for i in s..s + 480 {
                sl += l[i] * l[i];
                sr_v += r[i] * r[i];
            }
            e.push(((sl / 480.0).max(sr_v / 480.0) + 1e-20).sqrt());
        }
        let mut pk_idx = 0usize;
        let mut pk_val = e[0];
        for (i, &v) in e.iter().enumerate() {
            if v > pk_val {
                pk_val = v;
                pk_idx = i;
            }
        }
        let dec = e[pk_idx..]
            .iter()
            .position(|&v| v < pk_val * 0.1)
            .map(|d| 10 * d);
        let env_40: Vec<f64> = e.iter().take(40).map(|&v| round_n(v / pk_val, 3)).collect();
        (Some(10 * pk_idx), dec, Some(env_40))
    } else {
        (None, None, None)
    };

    Some(AudioRow {
        src: path.to_string_lossy().into_owned(),
        seconds: round_n((n as f64) / (FS as f64), 2),
        bands,
        peak: round_n(peak, 4),
        rms,
        silence: round_n(silence, 3),
        corr,
        onsets,
        crest: round_n(peak / rms.max(1e-12), 2),
        low: round_n(low, 4),
        mid: round_n(mid, 4),
        high: round_n(high, 4),
        centroid: centroid_val.round() as i64,
        rolloff: tables.freqs[rolloff_idx].round() as i64,
        flatness: round_n(flatness, 4),
        attack_ms,
        decay_ms,
        env,
    })
}

fn main() {
    let args = Args::parse();
    let exts = ["wav", "aif", "aiff", "flac", "ogg", "mp3", "m4a", "caf"];
    let mut files: Vec<PathBuf> = WalkDir::new(&args.root)
        .into_iter()
        .filter_map(|e| e.ok())
        .filter(|e| e.file_type().is_file())
        .map(|e| e.into_path())
        .filter(|p| {
            let name = p.file_name().and_then(|s| s.to_str()).unwrap_or("");
            !name.starts_with("._")
                && p.extension()
                    .and_then(|e| e.to_str())
                    .map(|e| exts.iter().any(|x| e.eq_ignore_ascii_case(x)))
                    .unwrap_or(false)
        })
        .collect();
    files.sort();

    let tables = Tables::new();
    let rows: Vec<AudioRow> = files
        .par_iter()
        .filter_map(|p| analyse_file(p, &tables, args.seconds))
        .collect();

    if let Some(parent) = args.out.parent() {
        let _ = std::fs::create_dir_all(parent);
    }
    let f = File::create(&args.out).expect("create output jsonl");
    let mut w = BufWriter::new(f);
    for r in &rows {
        serde_json::to_writer(&mut w, r).expect("serialize row");
        w.write_all(b"\n").expect("write newline");
    }
    w.flush().expect("flush");
    println!("audio-features: processed {} files -> {}", rows.len(), args.out.display());
}
