use delaunator::{triangulate, Point};
use rayon::prelude::*;
use rustc_hash::FxHashMap;
use std::cmp::Ordering;
use std::collections::BinaryHeap;
use std::ffi::c_void;

// ============================================================================
// Shared FFI buffer types
// ============================================================================

#[repr(C)]
pub struct RustU32Buf {
    pub ptr: *mut u32,
    pub len: usize,
    pub cap: usize,
}

#[no_mangle]
pub unsafe extern "C" fn infinite_free_u32_buf(buf: RustU32Buf) {
    if !buf.ptr.is_null() && buf.cap > 0 {
        drop(Vec::from_raw_parts(buf.ptr, buf.len, buf.cap));
    }
}

// ============================================================================
// 1. Delaunay Triangulation (O(n log n) via delaunator)
// ============================================================================

#[no_mangle]
pub unsafe extern "C" fn infinite_delaunay_triangulate(
    xy_ptr: *const f64,
    num_points: usize,
) -> RustU32Buf {
    if xy_ptr.is_null() || num_points < 3 {
        return RustU32Buf {
            ptr: std::ptr::null_mut(),
            len: 0,
            cap: 0,
        };
    }
    let xy = std::slice::from_raw_parts(xy_ptr, num_points * 2);
    let pts: Vec<Point> = xy
        .chunks_exact(2)
        .map(|c| Point { x: c[0], y: c[1] })
        .collect();

    let result = triangulate(&pts);
    let mut out: Vec<u32> = result
        .triangles
        .into_iter()
        .map(|idx| idx as u32)
        .collect();
    let len = out.len();
    let cap = out.capacity();
    let ptr = out.as_mut_ptr();
    std::mem::forget(out);
    RustU32Buf { ptr, len, cap }
}

// ============================================================================
// 2. MolderDsp::Render (hoisted invariants + chunk/partial optimization)
// ============================================================================

pub const MOLDER_MAX_PARTIALS: usize = 48;
pub const MOLDER_NUM_BANDS: usize = 8;

#[repr(C)]
pub struct RustMolderAnalysisView {
    pub source_sr: f64,
    pub source_len: i32,
    pub hop: i32,
    pub num_frames: i32,
    pub num_partials: i32,
    pub peak_frame: i32,
    pub global_f0: f32,
    pub valid: bool,

    pub frame_f0: *const f32,
    pub partial_amp: *const f32,
    pub partial_freq: *const f32,
    pub seed_phase: *const f32,
    pub envelope_freq: *const f32,
    pub envelope_amp: *const f32,
    pub residual_steady: *const f32,
    pub residual_transient: *const f32,
    pub residual_bands: [*const f32; MOLDER_NUM_BANDS],
}

#[repr(C)]
pub struct RustMolderGenome {
    pub partial_amp: [f32; MOLDER_MAX_PARTIALS],
    pub band_amp: [f32; MOLDER_NUM_BANDS],
    pub noise_amount: f32,
    pub transient_amount: f32,
    pub tonal_amount: f32,
    pub attack_scale: f32,
    pub decay_scale: f32,
    pub decay_tilt: f32,
    pub brightness_tilt: f32,
    pub inharmonicity: f32,
    pub harmonic_stretch: f32,
    pub pitch_shift_semitones: f32,
    pub reverse_residual: bool,
}

#[no_mangle]
pub unsafe extern "C" fn infinite_molder_render(
    analysis: *const RustMolderAnalysisView,
    genome: *const RustMolderGenome,
    out_l: *mut f32,
    out_r: *mut f32, // nullable for mono
    abort_cb: Option<extern "C" fn(*const c_void) -> bool>,
    abort_ctx: *const c_void,
) -> bool {
    if analysis.is_null() || genome.is_null() || out_l.is_null() {
        return false;
    }
    let an = &*analysis;
    let gn = &*genome;
    if !an.valid || an.source_len <= 0 || an.num_frames <= 0 {
        return false;
    }

    let len = an.source_len as usize;
    let hop = an.hop.max(1) as usize;
    let num_frames = an.num_frames as usize;
    let num_partials = (an.num_partials as usize).min(MOLDER_MAX_PARTIALS);
    let sr = an.source_sr as f32;
    let two_pi = std::f32::consts::TAU;
    let pi = std::f32::consts::PI;

    let frame_f0 = std::slice::from_raw_parts(an.frame_f0, num_frames);
    let partial_amp = std::slice::from_raw_parts(an.partial_amp, num_frames * MOLDER_MAX_PARTIALS);
    let partial_freq = std::slice::from_raw_parts(an.partial_freq, num_frames * MOLDER_MAX_PARTIALS);
    let seed_phase = std::slice::from_raw_parts(an.seed_phase, MOLDER_MAX_PARTIALS);
    let env_freq = std::slice::from_raw_parts(an.envelope_freq, MOLDER_MAX_PARTIALS);
    let env_amp = std::slice::from_raw_parts(an.envelope_amp, MOLDER_MAX_PARTIALS);
    let res_steady = std::slice::from_raw_parts(an.residual_steady, len);
    let res_transient = std::slice::from_raw_parts(an.residual_transient, len);

    // 1. Time-warp curve
    const K_CURVE: usize = 2049;
    let mut warp_curve = [0.0f32; K_CURVE];
    let source_pivot = ((an.peak_frame * an.hop) as f32).clamp(0.0, (len - 1) as f32);
    let attack_scale = gn.attack_scale.clamp(0.25, 4.0);
    let decay_scale = gn.decay_scale.clamp(0.1, 4.0);
    let pivot_source_frac = source_pivot / ((len - 1).max(1) as f32);
    let output_pivot_frac = (pivot_source_frac / attack_scale).clamp(0.001, 0.999);
    for i in 0..K_CURVE {
        let u = (i as f32) / ((K_CURVE - 1) as f32);
        let st = if u <= output_pivot_frac {
            (u / output_pivot_frac.max(1e-6)) * source_pivot
        } else {
            let v = (u - output_pivot_frac) / (1.0 - output_pivot_frac).max(1e-6);
            source_pivot + v.powf(decay_scale) * (((len - 1) as f32) - source_pivot)
        };
        warp_curve[i] = st.clamp(0.0, (len - 1) as f32);
    }

    // 2. Spectral envelope table
    let mut envelope: Vec<(f32, f32)> = (0..num_partials)
        .filter(|&h| env_amp[h] > 1e-6)
        .map(|h| (env_freq[h], env_amp[h]))
        .collect();
    envelope.sort_by(|a, b| a.0.total_cmp(&b.0));

    let envelope_at = |freq_hz: f32| -> f32 {
        if envelope.is_empty() {
            return 1.0;
        }
        if freq_hz <= envelope[0].0 {
            return envelope[0].1;
        }
        let last = envelope[envelope.len() - 1];
        if freq_hz >= last.0 {
            return last.1;
        }
        let idx = envelope.partition_point(|&(f, _)| f < freq_hz).max(1);
        let lo = envelope[idx - 1];
        let hi = envelope[idx];
        let t = if (hi.0 - lo.0) > 1e-6 {
            (freq_hz - lo.0) / (hi.0 - lo.0)
        } else {
            0.0
        };
        lo.1 + (hi.1 - lo.1) * t
    };

    // 3. Hoist ALL loop-invariant partial constants out of the sample loop!
    #[derive(Clone, Copy)]
    struct HoistedPartial {
        h: usize,
        harmonic_base: f32,
        stretch_pow: f32, // (h+1)^stretchExp
        inharm_plus_one: f32,
        gain_const: f32, // partialAmp[h] * tonalAmount * formant * tiltGain
        detune_ratio: f32,
        pan_l: f32,
        pan_r: f32,
    }

    let pitch_ratio = 2.0f32.powf(gn.pitch_shift_semitones / 12.0);
    let stretch_exp = gn.harmonic_stretch.clamp(0.8, 1.2);
    let inharm_plus_one = 1.0 + gn.inharmonicity.clamp(0.0, 3.0);
    let mut active_partials = Vec::with_capacity(num_partials);

    for h in 0..num_partials {
        if gn.partial_amp[h] < 1e-4 || env_amp[h] < 1e-5 {
            continue;
        }
        let harmonic_base = (h + 1) as f32;
        let stretch_pow = harmonic_base.powf(stretch_exp);
        let env_f_base = if env_freq[h] > 0.0 {
            env_freq[h]
        } else {
            an.global_f0 * harmonic_base
        };
        let formant = envelope_at(env_f_base * pitch_ratio) / env_amp[h].max(1e-6);
        let octaves_from_base = harmonic_base.max(1.0).log2();
        let tilt_gain = 2.0f32.powf(gn.brightness_tilt * octaves_from_base * 0.15);
        let gain_const = gn.partial_amp[h] * gn.tonal_amount * formant * tilt_gain;
        let detune_ratio = if h % 2 == 0 { 1.00173461 } else { 0.99826716 };
        let (pan_l, pan_r) = if h % 2 == 0 { (1.0, 0.75) } else { (0.75, 1.0) };

        active_partials.push(HoistedPartial {
            h,
            harmonic_base,
            stretch_pow,
            inharm_plus_one,
            gain_const,
            detune_ratio,
            pan_l,
            pan_r,
        });
    }

    let stereo = !out_r.is_null();
    let out_l_slice = std::slice::from_raw_parts_mut(out_l, len);
    let mut out_r_slice = if stereo {
        Some(std::slice::from_raw_parts_mut(out_r, len))
    } else {
        None
    };

    // Precompute residual + warped frame indices in parallel, then run partial phases
    // sequentially (or per-partial in parallel when stereo/mono phases are independent?
    // Wait: phase[h] is independent across partials! So each partial can accumulate in parallel!).
    let active_bands: Vec<(usize, &[f32], f32)> = (0..MOLDER_NUM_BANDS)
        .filter(|&b| (gn.band_amp[b] - 1.0).abs() >= 1e-4 && !an.residual_bands[b].is_null())
        .map(|b| {
            (
                b,
                std::slice::from_raw_parts(an.residual_bands[b], len),
                gn.band_amp[b] - 1.0,
            )
        })
        .collect();

    // Fill residual first in parallel chunks
    let len_m1 = (len - 1).max(1) as f32;
    let inv_hop = 1.0 / (hop as f32);
    let reverse_res = gn.reverse_residual;

    out_l_slice.par_chunks_mut(4096).enumerate().for_each(|(chunk_idx, chunk)| {
        let start = chunk_idx * 4096;
        for (off, dst) in chunk.iter_mut().enumerate() {
            let i = start + off;
            let u = (i as f32) / len_m1;
            let pos = u * ((K_CURVE - 1) as f32);
            let ci0 = (pos as usize).min(K_CURVE - 2);
            let cfrac = pos - (ci0 as f32);
            let src_time = warp_curve[ci0] + (warp_curve[ci0 + 1] - warp_curve[ci0]) * cfrac;

            let src_frac = src_time - src_time.floor();
            let mut src_idx = src_time as isize;
            if reverse_res {
                src_idx = ((len - 1) as isize) - src_idx;
            }
            let i0 = src_idx.clamp(0, (len - 1) as isize) as usize;
            let i1 = (src_idx + 1).clamp(0, (len - 1) as isize) as usize;

            let steady = (res_steady[i0] + (res_steady[i1] - res_steady[i0]) * src_frac) * gn.noise_amount;
            let trans = (res_transient[i0] + (res_transient[i1] - res_transient[i0]) * src_frac) * gn.transient_amount;
            let mut res = steady + trans;
            for &(_, band, delta) in &active_bands {
                let bv = band[i0] + (band[i1] - band[i0]) * src_frac;
                res += bv * delta;
            }
            *dst = res;
        }
    });

    if let Some(ref mut r_slice) = out_r_slice {
        r_slice.copy_from_slice(out_l_slice);
    }

    // Check abort
    if let Some(cb) = abort_cb {
        if cb(abort_ctx) {
            return true;
        }
    }

    // Compute per-sample warped frame lookup once
    let mut f0_arr = vec![0u32; len];
    let mut f1_arr = vec![0u32; len];
    let mut frac_arr = vec![0.0f32; len];
    let mut f0_now_arr = vec![0.0f32; len];
    for i in 0..len {
        let u = (i as f32) / len_m1;
        let pos = u * ((K_CURVE - 1) as f32);
        let ci0 = (pos as usize).min(K_CURVE - 2);
        let cfrac = pos - (ci0 as f32);
        let src_time = warp_curve[ci0] + (warp_curve[ci0 + 1] - warp_curve[ci0]) * cfrac;
        let frame_pos = src_time * inv_hop;
        let f0i = (frame_pos as usize).clamp(0, num_frames - 1);
        let f1i = (f0i + 1).min(num_frames - 1);
        let frac = frame_pos - (f0i as f32);
        f0_arr[i] = f0i as u32;
        f1_arr[i] = f1i as u32;
        frac_arr[i] = frac;
        f0_now_arr[i] = frame_f0[f0i] + (frame_f0[f1i] - frame_f0[f0i]) * frac;
    }

    let nyquist = 0.45 * sr;
    let two_pi_over_sr = two_pi / sr;

    // Each partial's phase integration is independent: run across partials in parallel with rayon!
    let partial_buffers: Vec<(Vec<f32>, Option<Vec<f32>>)> = active_partials
        .par_iter()
        .map(|p| {
            let mut buf_l = vec![0.0f32; len];
            let mut buf_r = if stereo { Some(vec![0.0f32; len]) } else { None };
            let mut ph_l = seed_phase[p.h];
            let mut ph_r = ph_l;

            for i in 0..len {
                let f0i = f0_arr[i] as usize;
                let f1i = f1_arr[i] as usize;
                let frac = frac_arr[i];

                let amp_a = partial_amp[f0i * MOLDER_MAX_PARTIALS + p.h];
                let amp_b = partial_amp[f1i * MOLDER_MAX_PARTIALS + p.h];
                let amp = amp_a + (amp_b - amp_a) * frac;
                if amp < 1e-6 {
                    continue;
                }

                let mf_a = partial_freq[f0i * MOLDER_MAX_PARTIALS + p.h];
                let mf_b = partial_freq[f1i * MOLDER_MAX_PARTIALS + p.h];
                let mf = mf_a + (mf_b - mf_a) * frac;

                let f0_now = f0_now_arr[i];
                let nominal = f0_now * p.harmonic_base;
                let nominal_shaped = f0_now * p.stretch_pow;
                let freq = (nominal_shaped + p.inharm_plus_one * (mf - nominal)) * pitch_ratio;
                if freq >= nyquist || freq <= 0.0 {
                    continue;
                }

                let g = amp * p.gain_const;
                if let Some(ref mut br) = buf_r {
                    let freq_l = freq * p.detune_ratio;
                    let freq_r = freq / p.detune_ratio;
                    ph_l += two_pi_over_sr * freq_l;
                    if ph_l > pi {
                        ph_l -= two_pi;
                    }
                    ph_r += two_pi_over_sr * freq_r;
                    if ph_r > pi {
                        ph_r -= two_pi;
                    }
                    buf_l[i] = g * p.pan_l * ph_l.cos();
                    br[i] = g * p.pan_r * ph_r.cos();
                } else {
                    ph_l += two_pi_over_sr * freq;
                    if ph_l > pi {
                        ph_l -= two_pi;
                    }
                    buf_l[i] = g * ph_l.cos();
                }
            }
            (buf_l, buf_r)
        })
        .collect();

    for (bl, br_opt) in &partial_buffers {
        for i in 0..len {
            out_l_slice[i] += bl[i];
        }
        if let (Some(ref mut r_slice), Some(ref br)) = (&mut out_r_slice, br_opt) {
            for i in 0..len {
                r_slice[i] += br[i];
            }
        }
    }

    true
}

// ============================================================================
// 3. MeshDecimate (FxHashMap + flat arrays replacing std::map)
// ============================================================================

#[repr(C)]
pub struct RustDecimateResult {
    pub out_indices_ptr: *mut u32,
    pub out_indices_len: usize,
    pub out_indices_cap: usize,
    pub out_pos_ptr: *mut f32, // 3 * out_verts
    pub out_verts_len: usize,
    pub out_verts_cap: usize,
    pub out_src_vert_ptr: *mut u32, // maps each out vert to original vert index for attr interpolation
    pub out_src_vert_cap: usize,
}

#[no_mangle]
pub unsafe extern "C" fn infinite_free_decimate_result(res: RustDecimateResult) {
    if !res.out_indices_ptr.is_null() && res.out_indices_cap > 0 {
        drop(Vec::from_raw_parts(
            res.out_indices_ptr,
            res.out_indices_len,
            res.out_indices_cap,
        ));
    }
    if !res.out_pos_ptr.is_null() && res.out_verts_cap > 0 {
        drop(Vec::from_raw_parts(
            res.out_pos_ptr,
            res.out_verts_len * 3,
            res.out_verts_cap,
        ));
    }
    if !res.out_src_vert_ptr.is_null() && res.out_src_vert_cap > 0 {
        drop(Vec::from_raw_parts(
            res.out_src_vert_ptr,
            res.out_verts_len,
            res.out_src_vert_cap,
        ));
    }
}

#[derive(Clone, Copy, Default)]
struct Quadric {
    a: [f64; 10], // symmetric 4x4 upper triangle
}

impl Quadric {
    fn add(&mut self, o: &Quadric) {
        for i in 0..10 {
            self.a[i] += o.a[i];
        }
    }

    fn from_plane(nx: f64, ny: f64, nz: f64, d: f64) -> Self {
        Self {
            a: [
                nx * nx,
                nx * ny,
                nx * nz,
                nx * d,
                ny * ny,
                ny * nz,
                ny * d,
                nz * nz,
                nz * d,
                d * d,
            ],
        }
    }

    fn eval(&self, x: f64, y: f64, z: f64) -> f64 {
        let a = &self.a;
        a[0] * x * x
            + 2.0 * a[1] * x * y
            + 2.0 * a[2] * x * z
            + 2.0 * a[3] * x
            + a[4] * y * y
            + 2.0 * a[5] * y * z
            + 2.0 * a[6] * y
            + a[7] * z * z
            + 2.0 * a[8] * z
            + a[9]
    }
}

#[derive(Clone, Copy)]
struct Cand {
    cost: f64,
    a: u32,
    b: u32,
    px: f64,
    py: f64,
    pz: f64,
    gen_a: u32,
    gen_b: u32,
}

impl PartialEq for Cand {
    fn eq(&self, other: &Self) -> bool {
        self.cost == other.cost
    }
}
impl Eq for Cand {}
impl PartialOrd for Cand {
    fn partial_cmp(&self, other: &Self) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}
impl Ord for Cand {
    fn cmp(&self, other: &Self) -> Ordering {
        other.cost.total_cmp(&self.cost) // min-heap
    }
}

#[no_mangle]
pub unsafe extern "C" fn infinite_mesh_decimate(
    pos_ptr: *const f32, // 3 * num_verts
    num_verts: usize,
    idx_ptr: *const u32,
    num_indices: usize,
    ratio: f32,
    lock_border: bool,
) -> RustDecimateResult {
    let empty = RustDecimateResult {
        out_indices_ptr: std::ptr::null_mut(),
        out_indices_len: 0,
        out_indices_cap: 0,
        out_pos_ptr: std::ptr::null_mut(),
        out_verts_len: 0,
        out_verts_cap: 0,
        out_src_vert_ptr: std::ptr::null_mut(),
        out_src_vert_cap: 0,
    };
    if pos_ptr.is_null() || idx_ptr.is_null() || num_verts == 0 || num_indices < 3 {
        return empty;
    }

    let pos_in = std::slice::from_raw_parts(pos_ptr, num_verts * 3);
    let idx_in = std::slice::from_raw_parts(idx_ptr, num_indices);
    let n_faces = num_indices / 3;
    let target_faces = ((n_faces as f64) * (ratio.clamp(0.01, 1.0) as f64)).round().max(1.0) as usize;

    // 1. Weld coincident positions using FxHashMap instead of std::map
    let mut weld_map: FxHashMap<(i64, i64, i64), usize> = FxHashMap::with_capacity_and_hasher(num_verts, Default::default());
    let mut v_remap = vec![0usize; num_verts];
    let mut w_pos: Vec<[f64; 3]> = Vec::with_capacity(num_verts);
    let mut w_src: Vec<u32> = Vec::with_capacity(num_verts);

    for i in 0..num_verts {
        let x = pos_in[i * 3] as f64;
        let y = pos_in[i * 3 + 1] as f64;
        let z = pos_in[i * 3 + 2] as f64;
        let key = (
            (x * 1e5).round() as i64,
            (y * 1e5).round() as i64,
            (z * 1e5).round() as i64,
        );
        let id = *weld_map.entry(key).or_insert_with(|| {
            let idx = w_pos.len();
            w_pos.push([x, y, z]);
            w_src.push(i as u32);
            idx
        });
        v_remap[i] = id;
    }

    let ng = w_pos.len();
    let mut faces: Vec<[usize; 3]> = Vec::with_capacity(n_faces);
    let mut face_alive = Vec::with_capacity(n_faces);
    let mut vf: Vec<Vec<usize>> = vec![Vec::new(); ng];
    let mut edge_count: FxHashMap<u64, u32> = FxHashMap::with_capacity_and_hasher(n_faces * 2, Default::default());

    let edge_key = |a: usize, b: usize| -> u64 {
        let (lo, hi) = if a < b { (a as u64, b as u64) } else { (b as u64, a as u64) };
        (lo << 32) | hi
    };

    for f in 0..n_faces {
        let a = v_remap[idx_in[f * 3] as usize];
        let b = v_remap[idx_in[f * 3 + 1] as usize];
        let c = v_remap[idx_in[f * 3 + 2] as usize];
        if a == b || b == c || a == c {
            continue;
        }
        let fi = faces.len();
        faces.push([a, b, c]);
        face_alive.push(true);
        vf[a].push(fi);
        vf[b].push(fi);
        vf[c].push(fi);
        *edge_count.entry(edge_key(a, b)).or_insert(0) += 1;
        *edge_count.entry(edge_key(b, c)).or_insert(0) += 1;
        *edge_count.entry(edge_key(c, a)).or_insert(0) += 1;
    }

    let mut is_border = vec![false; ng];
    if lock_border {
        for (&ek, &cnt) in &edge_count {
            if cnt == 1 {
                let a = (ek >> 32) as usize;
                let b = (ek & 0xFFFF_FFFF) as usize;
                is_border[a] = true;
                is_border[b] = true;
            }
        }
    }

    let mut quadrics = vec![Quadric::default(); ng];
    for &[a, b, c] in &faces {
        let p0 = w_pos[a];
        let p1 = w_pos[b];
        let p2 = w_pos[c];
        let ux = p1[0] - p0[0];
        let uy = p1[1] - p0[1];
        let uz = p1[2] - p0[2];
        let vx = p2[0] - p0[0];
        let vy = p2[1] - p0[1];
        let vz = p2[2] - p0[2];
        let mut nx = uy * vz - uz * vy;
        let mut ny = uz * vx - ux * vz;
        let mut nz = ux * vy - uy * vx;
        let len = (nx * nx + ny * ny + nz * nz).sqrt();
        if len > 1e-12 {
            nx /= len;
            ny /= len;
            nz /= len;
            let d = -(nx * p0[0] + ny * p0[1] + nz * p0[2]);
            let q = Quadric::from_plane(nx, ny, nz, d);
            quadrics[a].add(&q);
            quadrics[b].add(&q);
            quadrics[c].add(&q);
        }
    }

    let mut v_alive = vec![true; ng];
    let mut v_gen = vec![0u32; ng];

    let make_cand = |a: usize, b: usize, q: &[Quadric], pos: &[[f64; 3]], gen: &[u32]| -> Cand {
        let mut qsum = q[a];
        qsum.add(&q[b]);
        let mx = 0.5 * (pos[a][0] + pos[b][0]);
        let my = 0.5 * (pos[a][1] + pos[b][1]);
        let mz = 0.5 * (pos[a][2] + pos[b][2]);
        let cost = qsum.eval(mx, my, mz).max(0.0);
        Cand {
            cost,
            a: a as u32,
            b: b as u32,
            px: mx,
            py: my,
            pz: mz,
            gen_a: gen[a],
            gen_b: gen[b],
        }
    };

    let mut heap = BinaryHeap::with_capacity(edge_count.len());
    for (&ek, _) in &edge_count {
        let a = (ek >> 32) as usize;
        let b = (ek & 0xFFFF_FFFF) as usize;
        if lock_border && (is_border[a] || is_border[b]) {
            continue;
        }
        heap.push(make_cand(a, b, &quadrics, &w_pos, &v_gen));
    }

    let mut alive_faces = faces.len();
    let mut nbrs: Vec<usize> = Vec::with_capacity(32);

    while alive_faces > target_faces {
        let Some(c) = heap.pop() else {
            break;
        };
        let a = c.a as usize;
        let b = c.b as usize;
        if !v_alive[a] || !v_alive[b] || c.gen_a != v_gen[a] || c.gen_b != v_gen[b] {
            continue;
        }
        if lock_border && (is_border[a] || is_border[b]) {
            continue;
        }

        // Collapse b into a
        w_pos[a] = [c.px, c.py, c.pz];
        let qb = quadrics[b];
        quadrics[a].add(&qb);
        v_alive[b] = false;
        v_gen[a] += 1;

        let mut moved_faces = Vec::new();
        for &fi in &vf[b] {
            if !face_alive[fi] {
                continue;
            }
            let tri = &mut faces[fi];
            for k in 0..3 {
                if tri[k] == b {
                    tri[k] = a;
                }
            }
            if tri[0] == tri[1] || tri[1] == tri[2] || tri[0] == tri[2] {
                face_alive[fi] = false;
                alive_faces -= 1;
            } else {
                moved_faces.push(fi);
            }
        }
        vf[a].extend(moved_faces);
        vf[b].clear();

        // Collect unique live neighbors of a
        nbrs.clear();
        for &fi in &vf[a] {
            if !face_alive[fi] {
                continue;
            }
            for &v in &faces[fi] {
                if v != a && v_alive[v] && !nbrs.contains(&v) {
                    nbrs.push(v);
                }
            }
        }
        for &n in &nbrs {
            if lock_border && is_border[n] {
                continue;
            }
            heap.push(make_cand(a, n, &quadrics, &w_pos, &v_gen));
        }
    }

    // Compact output
    let mut compact = vec![u32::MAX; ng];
    let mut out_pos: Vec<f32> = Vec::with_capacity(ng * 3);
    let mut out_src: Vec<u32> = Vec::with_capacity(ng);
    let mut out_idx: Vec<u32> = Vec::with_capacity(alive_faces * 3);

    for (fi, &alive) in face_alive.iter().enumerate() {
        if !alive {
            continue;
        }
        for &v in &faces[fi] {
            if compact[v] == u32::MAX {
                compact[v] = out_src.len() as u32;
                out_pos.push(w_pos[v][0] as f32);
                out_pos.push(w_pos[v][1] as f32);
                out_pos.push(w_pos[v][2] as f32);
                out_src.push(w_src[v]);
            }
            out_idx.push(compact[v]);
        }
    }

    let out_indices_len = out_idx.len();
    let out_indices_cap = out_idx.capacity();
    let out_indices_ptr = out_idx.as_mut_ptr();
    std::mem::forget(out_idx);

    let out_verts_len = out_src.len();
    let out_verts_cap = out_pos.capacity();
    let out_pos_ptr = out_pos.as_mut_ptr();
    std::mem::forget(out_pos);

    let out_src_vert_cap = out_src.capacity();
    let out_src_vert_ptr = out_src.as_mut_ptr();
    std::mem::forget(out_src);

    RustDecimateResult {
        out_indices_ptr,
        out_indices_len,
        out_indices_cap,
        out_pos_ptr,
        out_verts_len,
        out_verts_cap,
        out_src_vert_ptr,
        out_src_vert_cap,
    }
}
