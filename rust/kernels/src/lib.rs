use delaunator::{triangulate, Point};
use rayon::prelude::*;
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
    // Match the C++ reference: every triangle is emitted counter-clockwise
    // (cross > 0) and zero-area triangles are dropped.
    let mut out: Vec<u32> = Vec::with_capacity(result.triangles.len());
    for t in result.triangles.chunks_exact(3) {
        let (a, b, c) = (t[0], t[1], t[2]);
        let o = (pts[b].x - pts[a].x) * (pts[c].y - pts[a].y)
            - (pts[b].y - pts[a].y) * (pts[c].x - pts[a].x);
        if o == 0.0 {
            continue;
        }
        out.push(a as u32);
        if o > 0.0 {
            out.push(b as u32);
            out.push(c as u32);
        } else {
            out.push(c as u32);
            out.push(b as u32);
        }
    }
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
    // Partials are processed in fixed groups of GROUP and each group sums into ONE
    // shared pair of buffers, so peak scratch memory is (#groups x len) floats
    // instead of (#partials x len). Groups are then added in order, so the result
    // is deterministic regardless of thread count.
    const GROUP: usize = 8;
    let abort_addr = abort_ctx as usize;
    let is_aborted = move || abort_cb.map_or(false, |cb| cb(abort_addr as *const c_void));
    let partial_buffers: Vec<(Vec<f32>, Option<Vec<f32>>)> = active_partials
        .par_chunks(GROUP)
        .map(|group| {
            let mut buf_l = vec![0.0f32; len];
            let mut buf_r = if stereo { Some(vec![0.0f32; len]) } else { None };
            for p in group {
            let mut ph_l = seed_phase[p.h];
            let mut ph_r = ph_l;

            for i in 0..len {
                if (i & 0x3FFF) == 0 && is_aborted() {
                    break;
                }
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
                    buf_l[i] += g * p.pan_l * ph_l.cos();
                    br[i] += g * p.pan_r * ph_r.cos();
                } else {
                    ph_l += two_pi_over_sr * freq;
                    if ph_l > pi {
                        ph_l -= two_pi;
                    }
                    buf_l[i] += g * ph_l.cos();
                }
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

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn delaunay_is_ccw_and_nonempty() {
        let mut xy = Vec::new();
        for i in 0..200u32 {
            let t = i as f64;
            xy.push((t * 12.9898).sin() * 43758.5453 % 100.0);
            xy.push((t * 78.233).sin() * 12345.678 % 100.0);
        }
        let buf = unsafe { infinite_delaunay_triangulate(xy.as_ptr(), 200) };
        assert!(buf.len >= 3 && buf.len % 3 == 0);
        let tri = unsafe { std::slice::from_raw_parts(buf.ptr, buf.len) };
        for t in tri.chunks(3) {
            let (a, b, c) = (t[0] as usize, t[1] as usize, t[2] as usize);
            let o = (xy[b * 2] - xy[a * 2]) * (xy[c * 2 + 1] - xy[a * 2 + 1])
                - (xy[b * 2 + 1] - xy[a * 2 + 1]) * (xy[c * 2] - xy[a * 2]);
            assert!(o > 0.0);
        }
        unsafe { infinite_free_u32_buf(buf) };
    }

    #[test]
    fn delaunay_collinear_is_empty() {
        let xy: Vec<f64> = (0..10).flat_map(|i| [i as f64, 0.0]).collect();
        let buf = unsafe { infinite_delaunay_triangulate(xy.as_ptr(), 10) };
        assert_eq!(buf.len, 0);
    }
}
