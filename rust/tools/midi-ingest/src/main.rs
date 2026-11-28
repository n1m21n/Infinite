use clap::Parser;
use rayon::prelude::*;
use serde::Serialize;
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::fs::{self, File};
use std::io::{BufWriter, Write};
use std::path::{Path, PathBuf};
use walkdir::WalkDir;

const FAMILIES: [&str; 16] = [
    "piano",
    "chromatic perc",
    "organ",
    "guitar",
    "bass",
    "strings",
    "ensemble",
    "brass",
    "reed",
    "pipe",
    "synth lead",
    "synth pad",
    "synth fx",
    "ethnic",
    "percussive",
    "sfx",
];

#[derive(Parser)]
#[command(name = "infinite-midi-ingest", about = "Fast parallel MIDI feature extractor matching midi_full.py")]
struct Args {
    /// Root directory containing .mid / .midi files
    #[arg(long)]
    root: PathBuf,
    /// Output JSONL path
    #[arg(long)]
    out: PathBuf,
    /// Optional limit on number of files
    #[arg(long)]
    limit: Option<usize>,
}

#[derive(Clone, Copy)]
struct Ev {
    t: u64,
    kind: u8,
    ch: u8,
    a: u8,
    b: u8,
}

#[derive(Clone)]
enum MetaEv {
    Tempo(u64, u32),
    Meter(u64, u8, u16),
    Key(u64, i8, u8),
}

impl MetaEv {
    fn tick(&self) -> u64 {
        match *self {
            MetaEv::Tempo(t, _) | MetaEv::Meter(t, _, _) | MetaEv::Key(t, _, _) => t,
        }
    }
}

#[derive(Serialize)]
struct ChannelInfo {
    programs: Vec<u8>,
    notes: usize,
    lo: i32,
    hi: i32,
    vel_mean: f64,
    family: &'static str,
}

#[derive(Serialize)]
struct CcInfo {
    events: usize,
    distinct: usize,
    first_s: f64,
    last_s: f64,
    rate_per_s: f64,
    movement: i64,
}

#[derive(Serialize)]
struct BendInfo {
    events: usize,
    #[serde(skip_serializing_if = "Option::is_none")]
    range: Option<[u16; 2]>,
}

#[derive(Serialize)]
struct TempoInfo {
    changes: usize,
    bpm_min: f64,
    bpm_max: f64,
    bpm_first: f64,
}

#[derive(Serialize)]
struct MidiRow {
    src: String,
    corpus: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    format: Option<u16>,
    #[serde(skip_serializing_if = "Option::is_none")]
    ticks_per_beat: Option<u16>,
    #[serde(skip_serializing_if = "Option::is_none")]
    seconds: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    events: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    notes: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    max_poly: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    channels: Option<BTreeMap<String, ChannelInfo>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    families: Option<Vec<&'static str>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    n_families: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    ccs: Option<BTreeMap<String, CcInfo>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    bend: Option<BendInfo>,
    #[serde(skip_serializing_if = "Option::is_none")]
    program_changes: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    tempo: Option<TempoInfo>,
    #[serde(skip_serializing_if = "Option::is_none")]
    meters: Option<Vec<(u64, u8, u16)>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    meter_changes: Option<usize>,
    #[serde(skip_serializing_if = "Option::is_none")]
    keysigs: Option<Vec<(u64, i8, u8)>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    emotion: Option<&'static str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    error: Option<String>,
}

#[inline]
fn read_vlq(d: &[u8], i: &mut usize) -> u64 {
    let mut v: u64 = 0;
    while *i < d.len() {
        let c = d[*i];
        *i += 1;
        v = (v << 7) | u64::from(c & 0x7f);
        if (c & 0x80) == 0 {
            break;
        }
    }
    v
}

fn parse_midi(b: &[u8]) -> Result<(u16, u16, Vec<Ev>, Vec<MetaEv>), &'static str> {
    if b.len() < 14 || &b[0..4] != b"MThd" {
        return Err("not midi");
    }
    let hdr_len = u32::from_be_bytes([b[4], b[5], b[6], b[7]]) as usize;
    let fmt = u16::from_be_bytes([b[8], b[9]]);
    let div = u16::from_be_bytes([b[12], b[13]]);
    let mut pos = 8 + hdr_len;
    let mut ev = Vec::with_capacity(512);
    let mut meta = Vec::with_capacity(16);

    while pos + 8 <= b.len() {
        let tag = &b[pos..pos + 4];
        let ln = u32::from_be_bytes([b[pos + 4], b[pos + 5], b[pos + 6], b[pos + 7]]) as usize;
        pos += 8;
        let end = (pos + ln).min(b.len());
        let d = &b[pos..end];
        pos = end;
        if tag != b"MTrk" {
            continue;
        }
        let mut i = 0usize;
        let mut t = 0u64;
        let mut run = 0u8;
        while i < d.len() {
            t += read_vlq(d, &mut i);
            if i >= d.len() {
                break;
            }
            let s = d[i];
            if s == 0xff {
                if i + 1 >= d.len() {
                    break;
                }
                let ty = d[i + 1];
                i += 2;
                let n = read_vlq(d, &mut i) as usize;
                let data_end = (i + n).min(d.len());
                let data = &d[i..data_end];
                i = data_end;
                if ty == 0x51 && data.len() == 3 {
                    let us = ((data[0] as u32) << 16) | ((data[1] as u32) << 8) | (data[2] as u32);
                    meta.push(MetaEv::Tempo(t, us));
                } else if ty == 0x58 && data.len() >= 2 {
                    let den = 1u16.checked_shl(data[1] as u32).unwrap_or(4);
                    meta.push(MetaEv::Meter(t, data[0], den));
                } else if ty == 0x59 && data.len() == 2 {
                    meta.push(MetaEv::Key(t, data[0] as i8, data[1]));
                }
                continue;
            }
            if s == 0xf0 || s == 0xf7 {
                i += 1;
                let n = read_vlq(d, &mut i) as usize;
                i = (i + n).min(d.len());
                continue;
            }
            if (s & 0x80) != 0 {
                run = s;
                i += 1;
            }
            let k = run & 0xf0;
            let n = if k == 0xc0 || k == 0xd0 { 1 } else { 2 };
            if i + n > d.len() {
                break;
            }
            let a = d[i];
            let b_val = if n == 2 { d[i + 1] } else { 0 };
            i += n;
            ev.push(Ev {
                t,
                kind: k,
                ch: run & 0x0f,
                a,
                b: b_val,
            });
        }
    }
    meta.sort_by_key(|m| m.tick());
    Ok((fmt, div, ev, meta))
}

#[inline]
fn round_n(v: f64, digits: i32) -> f64 {
    let f = 10f64.powi(digits);
    (v * f).round() / f
}

fn process_file(path: &Path, root: &Path) -> MidiRow {
    let rel = path
        .strip_prefix(root)
        .unwrap_or(path)
        .to_string_lossy()
        .into_owned();
    let corpus = rel
        .split(std::path::MAIN_SEPARATOR)
        .next()
        .unwrap_or("")
        .to_string();

    let mut row = MidiRow {
        src: rel,
        corpus,
        format: None,
        ticks_per_beat: None,
        seconds: None,
        events: None,
        notes: None,
        max_poly: None,
        channels: None,
        families: None,
        n_families: None,
        ccs: None,
        bend: None,
        program_changes: None,
        tempo: None,
        meters: None,
        meter_changes: None,
        keysigs: None,
        emotion: None,
        error: None,
    };

    let bytes = match fs::read(path) {
        Ok(b) => b,
        Err(e) => {
            row.error = Some(format!("IOError: {}", e));
            return row;
        }
    };

    let (fmt, div, ev, meta) = match parse_midi(&bytes) {
        Ok(v) => v,
        Err(e) => {
            row.error = Some(format!("ValueError: {}", e));
            return row;
        }
    };

    let mut tm: Vec<(u64, u32)> = vec![(0, 500_000)];
    for m in &meta {
        if let MetaEv::Tempo(t, v) = *m {
            tm.push((t, v));
        }
    }
    tm.sort_by_key(|x| x.0);

    let mut marks: Vec<(u64, f64, u32)> = Vec::with_capacity(tm.len());
    let mut sec = 0.0f64;
    let (mut pt, mut pv) = (0u64, 500_000u32);
    let div_f = (div.max(1)) as f64;
    for &(t, v) in &tm {
        sec += ((t - pt) as f64) * (pv as f64) / div_f / 1e6;
        marks.push((t, sec, v));
        pt = t;
        pv = v;
    }
    let to_sec = |t: u64| -> f64 {
        let idx = marks.partition_point(|m| m.0 <= t).saturating_sub(1);
        let (t0, s0, v) = marks[idx];
        s0 + ((t - t0) as f64) * (v as f64) / div_f / 1e6
    };

    let end_tick = ev.iter().map(|e| e.t).max().unwrap_or(0);
    row.format = Some(fmt);
    row.ticks_per_beat = Some(div);
    row.seconds = Some(round_n(to_sec(end_tick), 3));
    row.events = Some(ev.len());

    #[derive(Default)]
    struct ChAcc {
        programs: Vec<u8>,
        notes: usize,
        lo: i32,
        hi: i32,
        vel: i64,
    }

    let mut chs: [Option<ChAcc>; 16] = Default::default();
    let mut ccs: BTreeMap<u8, Vec<(u64, u8)>> = BTreeMap::new();
    let mut bend: Vec<u16> = Vec::new();
    let mut prog_changes = 0usize;
    let mut active_ticks: Vec<u64> = Vec::new();

    for e in &ev {
        match e.kind {
            0xc0 => {
                prog_changes += 1;
                let acc = chs[e.ch as usize].get_or_insert_with(|| ChAcc {
                    lo: 128,
                    hi: -1,
                    ..Default::default()
                });
                if !acc.programs.contains(&e.a) {
                    acc.programs.push(e.a);
                }
            }
            0x90 if e.b > 0 => {
                let acc = chs[e.ch as usize].get_or_insert_with(|| ChAcc {
                    lo: 128,
                    hi: -1,
                    ..Default::default()
                });
                acc.notes += 1;
                acc.lo = acc.lo.min(e.a as i32);
                acc.hi = acc.hi.max(e.a as i32);
                acc.vel += e.b as i64;
                active_ticks.push(e.t);
            }
            0xb0 => {
                ccs.entry(e.a).or_default().push((e.t, e.b));
            }
            0xe0 => {
                bend.push((e.a as u16) | ((e.b as u16) << 7));
            }
            _ => {}
        }
    }

    let total_notes: usize = chs.iter().filter_map(|c| c.as_ref()).map(|c| c.notes).sum();
    row.notes = Some(total_notes);

    let max_poly = if active_ticks.is_empty() {
        0
    } else {
        let w = (div as u64 / 4).max(1);
        let mut counts: HashMap<u64, usize> = HashMap::new();
        for t in active_ticks {
            *counts.entry(t / w).or_insert(0) += 1;
        }
        *counts.values().max().unwrap_or(&0)
    };
    row.max_poly = Some(max_poly);

    let mut ch_map = BTreeMap::new();
    let mut fams = BTreeSet::new();
    for (ch_idx, slot) in chs.into_iter().enumerate() {
        if let Some(c) = slot {
            if c.notes == 0 {
                continue;
            }
            let prog = c.programs.first().copied().unwrap_or(0);
            let fam = if ch_idx == 9 {
                "drums"
            } else {
                FAMILIES[(prog as usize / 8).min(15)]
            };
            fams.insert(fam);
            ch_map.insert(
                ch_idx.to_string(),
                ChannelInfo {
                    programs: c.programs.into_iter().take(6).collect(),
                    notes: c.notes,
                    lo: c.lo,
                    hi: c.hi,
                    vel_mean: round_n(c.vel as f64 / c.notes as f64, 1),
                    family: fam,
                },
            );
        }
    }
    let fam_vec: Vec<&'static str> = fams.into_iter().collect();
    row.n_families = Some(fam_vec.len());
    row.families = Some(fam_vec);
    row.channels = Some(ch_map);

    let mut cc_map = BTreeMap::new();
    for (cc, mut xs) in ccs {
        xs.sort_by_key(|x| x.0);
        let t0 = to_sec(xs[0].0);
        let t1 = to_sec(xs[xs.len() - 1].0);
        let distinct: HashSet<u8> = xs.iter().map(|x| x.1).collect();
        let movement: i64 = xs
            .windows(2)
            .map(|w| (w[1].1 as i64 - w[0].1 as i64).abs())
            .sum();
        cc_map.insert(
            cc.to_string(),
            CcInfo {
                events: xs.len(),
                distinct: distinct.len(),
                first_s: round_n(t0, 2),
                last_s: round_n(t1, 2),
                rate_per_s: round_n(xs.len() as f64 / (t1 - t0).max(1.0), 3),
                movement,
            },
        );
    }
    row.ccs = Some(cc_map);

    row.bend = Some(if bend.is_empty() {
        BendInfo {
            events: 0,
            range: None,
        }
    } else {
        let mn = *bend.iter().min().unwrap();
        let mx = *bend.iter().max().unwrap();
        BendInfo {
            events: bend.len(),
            range: Some([mn, mx]),
        }
    });
    row.program_changes = Some(prog_changes);

    let bpms: Vec<f64> = tm.iter().map(|&(_, v)| 60e6 / (v.max(1) as f64)).collect();
    let bpm_min = bpms.iter().copied().fold(f64::INFINITY, f64::min);
    let bpm_max = bpms.iter().copied().fold(f64::NEG_INFINITY, f64::max);
    row.tempo = Some(TempoInfo {
        changes: tm.len().saturating_sub(1),
        bpm_min: round_n(bpm_min, 2),
        bpm_max: round_n(bpm_max, 2),
        bpm_first: round_n(bpms[0], 2),
    });

    let mut meters = Vec::new();
    let mut keysigs = Vec::new();
    for m in &meta {
        match *m {
            MetaEv::Meter(t, num, den) => meters.push((t, num, den)),
            MetaEv::Key(t, sf, mi) => keysigs.push((t, sf, mi)),
            _ => {}
        }
    }
    row.meter_changes = Some(meters.len().saturating_sub(1));
    meters.truncate(8);
    row.meters = Some(meters);
    keysigs.truncate(4);
    row.keysigs = Some(keysigs);

    let fname = path.file_name().and_then(|s| s.to_str()).unwrap_or("");
    let path_str = path.to_string_lossy();
    for (q, desc) in [
        ("Q1", "high valence, high arousal"),
        ("Q2", "low valence, high arousal"),
        ("Q3", "low valence, low arousal"),
        ("Q4", "high valence, low arousal"),
    ] {
        let pat = format!("/{}_", q);
        if fname.starts_with(q) || path_str.contains(&pat) {
            row.emotion = Some(desc);
        }
    }

    row
}

fn main() {
    let args = Args::parse();
    let mut files: Vec<PathBuf> = WalkDir::new(&args.root)
        .follow_links(true)
        .into_iter()
        .filter_map(|e| e.ok())
        .filter(|e| e.file_type().is_file())
        .map(|e| e.into_path())
        .filter(|p| {
            let s = p.to_string_lossy();
            !s.contains("__MACOSX")
                && p.extension()
                    .and_then(|e| e.to_str())
                    .map(|e| e.eq_ignore_ascii_case("mid") || e.eq_ignore_ascii_case("midi"))
                    .unwrap_or(false)
        })
        .collect();
    files.sort();
    if let Some(lim) = args.limit {
        files.truncate(lim);
    }

    let rows: Vec<MidiRow> = files
        .par_iter()
        .map(|p| process_file(p, &args.root))
        .collect();

    if let Some(parent) = args.out.parent() {
        let _ = fs::create_dir_all(parent);
    }
    let f = File::create(&args.out).expect("create output jsonl");
    let mut w = BufWriter::new(f);
    for r in &rows {
        serde_json::to_writer(&mut w, r).expect("serialize row");
        w.write_all(b"\n").expect("write newline");
    }
    w.flush().expect("flush");
    println!("midi-ingest: processed {} files -> {}", rows.len(), args.out.display());
}
