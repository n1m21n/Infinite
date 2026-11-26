#ifndef INFINITE_KERNELS_H
#define INFINITE_KERNELS_H

#pragma once

#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <ostream>
#include <new>

namespace InfiniteRust {

constexpr static const uintptr_t MOLDER_MAX_PARTIALS = 48;

constexpr static const uintptr_t MOLDER_NUM_BANDS = 8;

struct RustU32Buf {
  uint32_t *ptr;
  uintptr_t len;
  uintptr_t cap;
};

struct RustMolderAnalysisView {
  double source_sr;
  int32_t source_len;
  int32_t hop;
  int32_t num_frames;
  int32_t num_partials;
  int32_t peak_frame;
  float global_f0;
  bool valid;
  const float *frame_f0;
  const float *partial_amp;
  const float *partial_freq;
  const float *seed_phase;
  const float *envelope_freq;
  const float *envelope_amp;
  const float *residual_steady;
  const float *residual_transient;
  const float *residual_bands[MOLDER_NUM_BANDS];
};

struct RustMolderGenome {
  float partial_amp[MOLDER_MAX_PARTIALS];
  float band_amp[MOLDER_NUM_BANDS];
  float noise_amount;
  float transient_amount;
  float tonal_amount;
  float attack_scale;
  float decay_scale;
  float decay_tilt;
  float brightness_tilt;
  float inharmonicity;
  float harmonic_stretch;
  float pitch_shift_semitones;
  bool reverse_residual;
};

struct RustDecimateResult {
  uint32_t *out_indices_ptr;
  uintptr_t out_indices_len;
  uintptr_t out_indices_cap;
  float *out_pos_ptr;
  uintptr_t out_verts_len;
  uintptr_t out_verts_cap;
  uint32_t *out_src_vert_ptr;
  uintptr_t out_src_vert_cap;
};

extern "C" {

void infinite_free_u32_buf(RustU32Buf buf);

RustU32Buf infinite_delaunay_triangulate(const double *xy_ptr, uintptr_t num_points);

bool infinite_molder_render(const RustMolderAnalysisView *analysis,
                            const RustMolderGenome *genome,
                            float *out_l,
                            float *out_r,
                            bool (*abort_cb)(const void*),
                            const void *abort_ctx);

void infinite_free_decimate_result(RustDecimateResult res);

RustDecimateResult infinite_mesh_decimate(const float *pos_ptr,
                                          uintptr_t num_verts,
                                          const uint32_t *idx_ptr,
                                          uintptr_t num_indices,
                                          float ratio,
                                          bool lock_border);

}  // extern "C"

}  // namespace InfiniteRust

#endif  // INFINITE_KERNELS_H
