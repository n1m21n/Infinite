#pragma once

#include "FieldRules.h"
#include "SampleProgram.h"
#include "core/bci/BciTypes.h"
#include "../../audio/DspMath.h"
#include "../../audio/MusicTime.h"
#include "../../audio/PhaseShape.h"

#include <cassert>
#include <cmath>
#include <cstring>

// Header-only, allocation-free interpreter for the Field 'sample' domain
// register machine. Callable from ProcessBlock, on the real-time audio
// thread: no allocation, no locks, no syscalls, no unbounded loops (the
// program's own instruction count is fixed at compile time and bounded by
// kSampleMaxInstr) - see SampleProgram.h and BackendRegister.cpp for how a
// SampleProgram gets built. This file only reads it.
namespace Field
{
   // One sample's worth of externally-supplied inputs. `in`/`sr`/`n`/
   // `paramVals` are fetched once per sample, ABOVE the voice loop, by the
   // caller (see FieldSampleNode.cpp) - fetching them per-voice would let
   // the effective param smoothing time constant drift with voice count.
   // `freq`/`gate` are per-voice (unlike in/sr/n/paramVals): the caller
   // fetches them fresh for each voice, from that voice's own note-on
   // frequency and held state - see FieldSampleNode.cpp's per-voice loop.
   // `noteOn`/`notePitch`/`noteVel` (Step 26, OPEN-D note history) are, like
   // in/sr/n, shared across every voice and fetched once per sample above
   // the voice loop: they are a per-*node* snapshot of the most recent note
   // event, not a per-voice one. `noteOn` is a one-sample edge (1.0 only on
   // the exact sample a note-on registered, 0.0 every other sample) - the
   // caller (FieldSynthNode.cpp) computes it inside the same per-sample
   // note-event loop that already drives freq/gate, so no cross-thread
   // channel is needed: production and consumption are both on the audio
   // thread in the same ProcessBlock call.
   // Always populated regardless of whether `in` is connected - a Field
   // sample kernel can be a self-contained generator with no upstream
   // audio source (design-prompt-sample-generator-mode.md).
   // `stateCur`/`stateNext` are per-voice: the caller passes that voice's
   // own state banks.
   // One note() call's arguments, as the kernel computed them. pitch is a
   // MIDI number (unrounded), vel 0..1, len in beats (0 = follow the input).
   struct NoteEmit
   {
      float pitch = 0.0f;
      float vel = 0.0f;
      float len = 0.0f;
   };

   static constexpr int kMaxEmitsPerSample = 16;

   // Per-sample emit buffer owned by the Field Notes audio node: fixed array,
   // no allocation. The node drains and resets it after every kernel run;
   // `dropped` counts note() calls past kMaxEmitsPerSample.
   struct NoteEmitSink
   {
      NoteEmit items[kMaxEmitsPerSample];
      int count = 0;
      int dropped = 0;
   };

   // Spectral Field host: one analysis frame, shared by every bin's run.
   // Arrays hold `bins` entries. b* are the 'input bin audio B' frame (all
   // zero when unconnected or undeclared). statePrevBank is the previous
   // frame's state for every bin, `stateStride` floats per bin, for
   // state.at(k); the running bin's own cells come through stateCur.
   struct SpectralBinInput
   {
      const float* mag = nullptr;
      const float* phase = nullptr;
      const float* freq = nullptr;
      const float* bmag = nullptr;
      const float* bphase = nullptr;
      const float* bfreq = nullptr;
      const float* statePrevBank = nullptr;
      int stateStride = 0;
      int bins = 0;
      float binhz = 0.0f;
      float hop = 0.0f;
   };

   // X.at(k) for the spectral host: linear interpolation between bins
   // (nearest for phase, which does not interpolate), 0 outside [0, bins-1].
   inline float SpectralBinAt(const SpectralBinInput& sp, int array, float k)
   {
      if (!(k >= 0.0f) || k > (float)(sp.bins - 1))
         return 0.0f;
      const float* src = nullptr;
      int stride = 1;
      int offset = 0;
      bool nearest = false;
      switch (array)
      {
         case kBinArrayMag: src = sp.mag; break;
         case kBinArrayPhase: src = sp.phase; nearest = true; break;
         case kBinArrayFreq: src = sp.freq; break;
         case kBinArrayBMag: src = sp.bmag; break;
         case kBinArrayBPhase: src = sp.bphase; nearest = true; break;
         case kBinArrayBFreq: src = sp.bfreq; break;
         default:
            src = sp.statePrevBank;
            stride = sp.stateStride;
            offset = array - kBinArrayState;
            break;
      }
      if (src == nullptr)
         return 0.0f;
      if (nearest)
         return src[(int)(k + 0.5f) * stride + offset];
      int i0 = (int)k;
      float frac = k - (float)i0;
      int i1 = (i0 + 1 < sp.bins) ? i0 + 1 : i0;
      float a = src[i0 * stride + offset];
      float b = src[i1 * stride + offset];
      return a + (b - a) * frac;
   }

   struct SampleRuntimeInput
   {
      float in = 0.0f;
      float sr = 0.0f;
      float n = 0.0f;
      float freq = 0.0f;
      float gate = 0.0f;
      float noteOn = 0.0f;
      float notePitch = 0.0f;
      float noteVel = 0.0f;
      // Field Notes: MIDI number of the same note noteVel/notePitch describe.
      float noteNum = 0.0f;
      // Beat clock for beat/tick(): doubles, because a float beat counter
      // cannot resolve one sample (1/96000 beat at 120 BPM) past ~100 beats.
      // beatPrev is the position one sample earlier; tick() fires when a
      // multiple of div lies in (beatPrev, beat]. Stopped transport = equal.
      double beat = 0.0;
      double beatPrev = 0.0;
      int root = 0;   // pitch class 0..11 for deg()
      int scale = 0;  // MusicTime::ScaleType for deg()
      uint32_t* rng = nullptr;     // xorshift32 state for rand(); null = 0.5
      NoteEmitSink* emit = nullptr; // null outside Field Notes
      // Step 25: per-sample values of this kernel's declared 'input sample
      // audio <name>' pins, indexed by declared-audio-input ordinal (the
      // order BackendRegister.cpp's DeclInput case saw 'audio'-typed
      // declarations in) - always populated (0.0f for an unconnected
      // input), same convention as `in` itself.
      const float* declaredIns = nullptr;
      const float* paramVals = nullptr; // indexed by SampleProgram::params[i] order
      const float* stateCur = nullptr;  // indexed by SampleProgram::state[i] order
      float* stateNext = nullptr;       // write-only; same indexing as stateCur
      float* delayBuf = nullptr;        // Step 19: storage for delay ring buffers
      int* delayCursors = nullptr;      // Step 19: per-delay-line write cursors
      float* tableBuf = nullptr;        // Step 24: storage for state tables
      float* dspState = nullptr;        // Per-voice/per-channel DSP intrinsic state pool (kSampleMaxDspFloats, 8-byte aligned)
      // Spectral Field host: frame arrays, and this run's bin index.
      const SpectralBinInput* spec = nullptr;
      int bin = 0;
   };

   // ---------------------------------------------- DSP intrinsic kernels
   // Audio-thread-safe, allocation-free helpers reusing DspMath.h.
   inline float RunSvfIntrinsic(float x, float cutoff, float q, float sr, float* s, int mode)
   {
      if (!(sr > 0.0f)) sr = 48000.0f;
      const float maxFc = 0.48f * sr;
      const float fc = (cutoff == cutoff) ? (cutoff < 20.0f ? 20.0f : (cutoff > maxFc ? maxFc : cutoff)) : 20.0f;
      const float qv = (q == q) ? (q < 0.1f ? 0.1f : (q > 20.0f ? 20.0f : q)) : 0.707f;
      const float xin = (x == x) ? x : 0.0f;

      const float ratio = fc / sr;
      if (ratio != s[2])
      {
         s[2] = ratio;
         s[3] = tanf((float)M_PI * ratio);
      }

      DspMath::TptSvf svf;
      svf.sampleRate = sr;
      svf.g = s[3];
      svf.k = 1.0f / qv;
      svf.s1 = s[0];
      svf.s2 = s[1];
      const DspMath::TptSvf::Outputs o = svf.Process(xin);
      s[0] = DspMath::FlushDenormal(svf.s1);
      s[1] = DspMath::FlushDenormal(svf.s2);
      if (mode == 1) return o.high;
      if (mode == 2) return o.band;
      return o.low;
   }

   inline float RunOnePoleIntrinsic(float x, float cutoff, float sr, float* s)
   {
      if (!(sr > 0.0f)) sr = 48000.0f;
      const float maxFc = 0.48f * sr;
      const float fc = (cutoff == cutoff) ? (cutoff < 1.0f ? 1.0f : (cutoff > maxFc ? maxFc : cutoff)) : 1.0f;
      const float xin = (x == x) ? x : 0.0f;
      const float ratio = fc / sr;
      if (ratio != s[1])
      {
         s[1] = ratio;
         s[2] = std::exp(-2.0f * (float)M_PI * ratio);
      }
      const float z = xin + (s[0] - xin) * s[2];
      s[0] = DspMath::FlushDenormal(z);
      return s[0];
   }

   inline float RunDcBlockIntrinsic(float x, float sr, float* s)
   {
      if (!(sr > 0.0f)) sr = 48000.0f;
      const float xin = (x == x) ? x : 0.0f;
      if (sr != s[2])
      {
         s[2] = sr;
         s[3] = (float)std::exp(-2.0 * M_PI * DspMath::DcBlocker::kCutoffHz / (double)sr);
      }
      DspMath::DcBlocker dc;
      dc.r = s[3];
      dc.prevIn = s[0];
      dc.prevOut = s[1];
      const float y = dc.Process(xin);
      s[0] = DspMath::FlushDenormal(dc.prevIn);
      s[1] = DspMath::FlushDenormal(dc.prevOut);
      return y;
   }

   // 1st-order ADAA tanh (Parker/Zavalishin DAFx-16), reusing DspMath::FastTanh
   // and FastTanhAntiderivative shifted so F(0) == 0 (making a zero-initialized
   // 16-byte DSP slot immediately valid on Reset/NoteOn without a sentinel).
   inline float RunAdaaTanhIntrinsic(float x, float* s)
   {
      static const double kF0 = DspMath::FastTanhAntiderivative(0.0);
      double prevU = 0.0;
      double prevF = 0.0;
      std::memcpy(&prevU, s, sizeof(double));
      std::memcpy(&prevF, s + 2, sizeof(double));

      const double u = (x == x) ? (double)x : 0.0;
      const double f = DspMath::FastTanhAntiderivative(u) - kF0;
      const double du = u - prevU;
      const float y = (std::fabs(du) < 1.0e-4)
         ? DspMath::FastTanh((float)(0.5 * (u + prevU)))
         : (float)((f - prevF) / du);

      std::memcpy(s, &u, sizeof(double));
      std::memcpy(s + 2, &f, sizeof(double));
      return y;
   }

   // Schroeder allpass filter with linear-interpolated fractional delay using
   // a dedicated delay-line slot. H(z) = (-g + z^-d) / (1 - g z^-d), |H| == 1
   // for |g| < 1; g clamped to [-0.95, 0.95] and delay clamped to [1, len-1].
   inline float RunAllpassIntrinsic(const SampleProgram& prog, const SampleRuntimeInput& in,
                                    int delayIdx, float x, float delaySamples, float g)
   {
      if (delayIdx < 0 || delayIdx >= (int)prog.delays.size() || in.delayBuf == nullptr || in.delayCursors == nullptr)
         return 0.0f;
      const SampleDelayLine& dl = prog.delays[delayIdx];
      const int len = dl.length;
      if (len < 2)
         return (x == x) ? x : 0.0f;

      int cur = in.delayCursors[dl.cursorIndex];
      if (cur < 0 || cur >= len)
         cur = 0;

      const float maxD = (float)(len - 1);
      const float d = (delaySamples == delaySamples)
         ? (delaySamples < 1.0f ? 1.0f : (delaySamples > maxD ? maxD : delaySamples))
         : 1.0f;
      const float gf = (g == g)
         ? (g < -0.95f ? -0.95f : (g > 0.95f ? 0.95f : g))
         : 0.0f;
      const float xin = (x == x) ? x : 0.0f;

      float* ring = in.delayBuf + dl.bufferOffset;
      float rpos = (float)cur - d;
      if (rpos < 0.0f) rpos += (float)len;
      int i0 = (int)rpos;
      if (i0 >= len) i0 -= len;
      const int i1 = (i0 + 1 == len) ? 0 : (i0 + 1);
      const float frac = rpos - (float)i0;
      const float bufOut = ring[i0] + frac * (ring[i1] - ring[i0]);

      const float v = DspMath::FlushDenormal(xin + gf * bufOut);
      const float y = -gf * v + bufOut;
      ring[cur] = v;
      cur++;
      if (cur >= len) cur = 0;
      in.delayCursors[dl.cursorIndex] = cur;
      return y;
   }

   // `regs` must have at least prog.numRegs entries (kSampleMaxRegs is
   // always enough - callers keep a fixed-size scratch array, never
   // allocate one per call). Returns the raw (unclamped, un-NaN-checked)
   // value of the program's 'out' register; FieldSampleNode.cpp applies the
   // output clamp and the once-per-block NaN sweep.
   inline float RunSampleProgram(const SampleProgram& prog, const SampleRuntimeInput& in, float* regs)
   {
      const int codeSize = (int)prog.code.size();
      if (codeSize <= 0)
         return (prog.outReg >= 0) ? regs[prog.outReg] : 0.0f;
      const SampleInstr* const code = prog.code.data();

#if defined(__GNUC__) || defined(__clang__)
      static_assert((int)SampleOp::Count == 76, "Update computed-goto dispatch table when SampleOp changes");
      static const void* const kDispatch[(int)SampleOp::Count] = {
         &&L_Nop,
         &&L_LoadImm, &&L_LoadIn, &&L_LoadSr, &&L_LoadN,
         &&L_LoadFreq, &&L_LoadGate, &&L_LoadNoteOn, &&L_LoadNotePitch, &&L_LoadNoteVel, &&L_LoadNoteNum,
         &&L_LoadBeat, &&L_LoadBrain,
         &&L_Tick, &&L_Deg, &&L_Rand, &&L_EmitNote,
         &&L_LoadDeclaredIn, &&L_LoadParam, &&L_LoadState, &&L_StoreState,
         &&L_Delay, &&L_LoadTable, &&L_StoreTable,
         &&L_Move,
         &&L_Add, &&L_Sub, &&L_Mul, &&L_Div, &&L_Mod, &&L_Pow, &&L_Neg,
         &&L_Lt, &&L_Le, &&L_Gt, &&L_Ge, &&L_Eq, &&L_Ne,
         &&L_LogAnd, &&L_LogOr, &&L_LogNot,
         &&L_Select,
         &&L_Sin, &&L_Cos, &&L_Tan, &&L_Tanh, &&L_Sqrt, &&L_Abs, &&L_Floor, &&L_Ceil, &&L_Fract, &&L_Exp, &&L_Log,
         &&L_Min, &&L_Max, &&L_Clamp,
         &&L_Round, &&L_Sign, &&L_Step, &&L_Atan2, &&L_SmoothStep,
         &&L_PhaseShape,
         &&L_BlepSaw, &&L_BlepPulse, &&L_SvfLp, &&L_SvfHp, &&L_SvfBp, &&L_OnePole, &&L_DcBlock, &&L_AdaaTanh, &&L_Allpass,
         &&L_LoadBin, &&L_LoadBins, &&L_LoadBinHz, &&L_LoadHop, &&L_BinAt,
      };
      const SampleInstr* pc = code;
      const SampleInstr* const end = code + codeSize;
      SampleInstr ins = *pc;
      goto *kDispatch[(uint8_t)ins.op];
      #define FIELD_OP(name) L_##name:
      #define FIELD_NEXT() do { if (++pc >= end) goto L_Done; ins = *pc; goto *kDispatch[(uint8_t)ins.op]; } while (0)
#else
      for (int i = 0; i < codeSize; i++)
      {
         const SampleInstr& ins = code[i];
         switch (ins.op)
         {
      #define FIELD_OP(name) case SampleOp::name:
      #define FIELD_NEXT() break
#endif
            FIELD_OP(Nop) FIELD_NEXT();
            FIELD_OP(LoadImm) regs[ins.dst] = ins.imm; FIELD_NEXT();
            FIELD_OP(LoadIn) regs[ins.dst] = in.in; FIELD_NEXT();
            FIELD_OP(LoadSr) regs[ins.dst] = in.sr; FIELD_NEXT();
            FIELD_OP(LoadN) regs[ins.dst] = in.n; FIELD_NEXT();
            FIELD_OP(LoadFreq) regs[ins.dst] = in.freq; FIELD_NEXT();
            FIELD_OP(LoadGate) regs[ins.dst] = in.gate; FIELD_NEXT();
            FIELD_OP(LoadNoteOn) regs[ins.dst] = in.noteOn; FIELD_NEXT();
            FIELD_OP(LoadNotePitch) regs[ins.dst] = in.notePitch; FIELD_NEXT();
            FIELD_OP(LoadNoteVel) regs[ins.dst] = in.noteVel; FIELD_NEXT();
            FIELD_OP(LoadNoteNum) regs[ins.dst] = in.noteNum; FIELD_NEXT();
            FIELD_OP(LoadBeat) regs[ins.dst] = (float)in.beat; FIELD_NEXT();
            FIELD_OP(LoadBrain) regs[ins.dst] = Bci::ReadBrainGlobal((int)ins.imm); FIELD_NEXT();
            FIELD_OP(Tick)
            {
               const double div = (double)regs[ins.a];
               float fire = 0.0f;
               if (div > 1e-6 && in.beat > in.beatPrev)
                  fire = (std::floor(in.beat / div) > std::floor(in.beatPrev / div)) ? 1.0f : 0.0f;
               regs[ins.dst] = fire;
               FIELD_NEXT();
            }
            FIELD_OP(Deg)
            {
               // Any float can reach here; the int cast is undefined outside int's range.
               const float x = regs[ins.a];
               const int d = (x == x) ? (int)std::floor(std::fmin(std::fmax(x, -1000.0f), 1000.0f)) : 0;
               // Octave index 5 puts root C at MIDI 60 (middle C), the same
               // note Field Synth's MidiNoteToHz calls C4.
               regs[ins.dst] = (float)MusicTime::DegreeToNote(d, 5, in.root, in.scale);
               FIELD_NEXT();
            }
            FIELD_OP(Rand)
            {
               if (in.rng == nullptr) { regs[ins.dst] = 0.5f; FIELD_NEXT(); }
               uint32_t x = *in.rng;
               if (x == 0) x = 0x9E3779B9u;
               x ^= x << 13; x ^= x >> 17; x ^= x << 5;
               *in.rng = x;
               regs[ins.dst] = (float)(x >> 8) * (1.0f / 16777216.0f);
               FIELD_NEXT();
            }
            FIELD_OP(EmitNote)
            {
               if (in.emit != nullptr && regs[ins.a] != 0.0f)
               {
                  if (in.emit->count < kMaxEmitsPerSample)
                     in.emit->items[in.emit->count++] = { regs[ins.b], regs[ins.c], regs[ins.dst] };
                  else
                     in.emit->dropped++;
               }
               FIELD_NEXT();
            }
            FIELD_OP(LoadDeclaredIn)
               regs[ins.dst] = (in.declaredIns != nullptr) ? in.declaredIns[ins.a] : 0.0f;
               FIELD_NEXT();
            FIELD_OP(LoadParam) regs[ins.dst] = in.paramVals[ins.a]; FIELD_NEXT();
            FIELD_OP(LoadState) regs[ins.dst] = in.stateCur[ins.a]; FIELD_NEXT();
            FIELD_OP(StoreState) in.stateNext[ins.a] = DspMath::FlushDenormal(regs[ins.b]); FIELD_NEXT();
            FIELD_OP(Delay)
            {
               const int delayIdx = ins.a;
               if (delayIdx >= 0 && delayIdx < (int)prog.delays.size() && in.delayBuf != nullptr && in.delayCursors != nullptr)
               {
                  const SampleDelayLine& dl = prog.delays[delayIdx];
                  int cur = in.delayCursors[dl.cursorIndex];
                  if (cur < 0 || cur >= dl.length)
                     cur = 0;
                  float* ring = in.delayBuf + dl.bufferOffset;
                  const float delayedVal = ring[cur];
                  ring[cur] = DspMath::FlushDenormal(regs[ins.b]);
                  cur++;
                  if (cur >= dl.length)
                     cur = 0;
                  in.delayCursors[dl.cursorIndex] = cur;
                  regs[ins.dst] = delayedVal;
               }
               else
               {
                  regs[ins.dst] = 0.0f;
               }
               FIELD_NEXT();
            }
            FIELD_OP(LoadTable)
            {
               const int tableIdx = ins.a;
               if (tableIdx >= 0 && tableIdx < (int)prog.tables.size() && in.tableBuf != nullptr)
               {
                  const SampleTable& tbl = prog.tables[tableIdx];
                  const float fi = regs[ins.b];
                  const int idx = (fi >= 0.0f) ? (int)std::fmin(fi, (float)(tbl.length - 1)) : 0; // NaN -> 0
                  regs[ins.dst] = in.tableBuf[tbl.bufferOffset + idx];
               }
               else
               {
                  regs[ins.dst] = 0.0f;
               }
               FIELD_NEXT();
            }
            FIELD_OP(StoreTable)
            {
               const int tableIdx = ins.a;
               if (tableIdx >= 0 && tableIdx < (int)prog.tables.size() && in.tableBuf != nullptr)
               {
                  const SampleTable& tbl = prog.tables[tableIdx];
                  const float fi = regs[ins.b];
                  const int idx = (fi >= 0.0f) ? (int)std::fmin(fi, (float)(tbl.length - 1)) : 0; // NaN -> 0
                  in.tableBuf[tbl.bufferOffset + idx] = DspMath::FlushDenormal(regs[ins.c]);
               }
               FIELD_NEXT();
            }
            FIELD_OP(Move) regs[ins.dst] = regs[ins.a]; FIELD_NEXT();
            FIELD_OP(Add) regs[ins.dst] = regs[ins.a] + regs[ins.b]; FIELD_NEXT();
            FIELD_OP(Sub) regs[ins.dst] = regs[ins.a] - regs[ins.b]; FIELD_NEXT();
            FIELD_OP(Mul) regs[ins.dst] = regs[ins.a] * regs[ins.b]; FIELD_NEXT();
            FIELD_OP(Div) regs[ins.dst] = regs[ins.b] != 0.0f ? regs[ins.a] / regs[ins.b] : 0.0f; FIELD_NEXT();
            FIELD_OP(Mod) regs[ins.dst] = regs[ins.b] != 0.0f ? fmodf(regs[ins.a], regs[ins.b]) : 0.0f; FIELD_NEXT();
            FIELD_OP(Pow) regs[ins.dst] = Rule::Pow(regs[ins.a], regs[ins.b]); FIELD_NEXT();
            FIELD_OP(Neg) regs[ins.dst] = -regs[ins.a]; FIELD_NEXT();
            FIELD_OP(Lt) regs[ins.dst] = regs[ins.a] < regs[ins.b] ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(Le) regs[ins.dst] = regs[ins.a] <= regs[ins.b] ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(Gt) regs[ins.dst] = regs[ins.a] > regs[ins.b] ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(Ge) regs[ins.dst] = regs[ins.a] >= regs[ins.b] ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(Eq) regs[ins.dst] = regs[ins.a] == regs[ins.b] ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(Ne) regs[ins.dst] = regs[ins.a] != regs[ins.b] ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(LogAnd) regs[ins.dst] = (regs[ins.a] != 0.0f && regs[ins.b] != 0.0f) ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(LogOr) regs[ins.dst] = (regs[ins.a] != 0.0f || regs[ins.b] != 0.0f) ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(LogNot) regs[ins.dst] = regs[ins.a] == 0.0f ? 1.0f : 0.0f; FIELD_NEXT();
            FIELD_OP(Select) regs[ins.dst] = regs[ins.a] != 0.0f ? regs[ins.b] : regs[ins.c]; FIELD_NEXT();
            FIELD_OP(Sin) regs[ins.dst] = sinf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Cos) regs[ins.dst] = cosf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Tan) regs[ins.dst] = tanf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Tanh) regs[ins.dst] = tanhf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Sqrt) regs[ins.dst] = sqrtf(regs[ins.a] > 0.0f ? regs[ins.a] : 0.0f); FIELD_NEXT();
            FIELD_OP(Abs) regs[ins.dst] = fabsf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Floor) regs[ins.dst] = floorf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Ceil) regs[ins.dst] = ceilf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Fract) regs[ins.dst] = regs[ins.a] - floorf(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Exp) regs[ins.dst] = Rule::Exp(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Log) regs[ins.dst] = Rule::Log(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Min) regs[ins.dst] = fminf(regs[ins.a], regs[ins.b]); FIELD_NEXT();
            FIELD_OP(Max) regs[ins.dst] = fmaxf(regs[ins.a], regs[ins.b]); FIELD_NEXT();
            FIELD_OP(Clamp) regs[ins.dst] = fminf(fmaxf(regs[ins.a], regs[ins.b]), regs[ins.c]); FIELD_NEXT();
            FIELD_OP(Round) regs[ins.dst] = Rule::Round(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Sign) regs[ins.dst] = Rule::Sign(regs[ins.a]); FIELD_NEXT();
            FIELD_OP(Step) regs[ins.dst] = Rule::Step(regs[ins.a], regs[ins.b]); FIELD_NEXT();
            FIELD_OP(Atan2) regs[ins.dst] = Rule::Atan2(regs[ins.a], regs[ins.b]); FIELD_NEXT();
            FIELD_OP(SmoothStep) regs[ins.dst] = Rule::SmoothStep(regs[ins.a], regs[ins.b], regs[ins.c]); FIELD_NEXT();
            FIELD_OP(PhaseShape)
               regs[ins.dst] = PhaseShape::Apply((PhaseShape::Kind)(int)ins.imm, regs[ins.a], regs[ins.b]);
               FIELD_NEXT();
            FIELD_OP(BlepSaw)
               regs[ins.dst] = DspMath::PolyBlepSaw((double)regs[ins.a], (double)regs[ins.b]);
               FIELD_NEXT();
            FIELD_OP(BlepPulse)
               regs[ins.dst] = DspMath::PolyBlepPulse((double)regs[ins.a], (double)regs[ins.b], (double)regs[ins.c]);
               FIELD_NEXT();
            FIELD_OP(SvfLp)
               regs[ins.dst] = (in.dspState != nullptr && ins.slot < kSampleMaxDspSlots)
                  ? RunSvfIntrinsic(regs[ins.a], regs[ins.b], regs[ins.c], in.sr, in.dspState + (ins.slot * kSampleDspSlotFloats), 0)
                  : 0.0f;
               FIELD_NEXT();
            FIELD_OP(SvfHp)
               regs[ins.dst] = (in.dspState != nullptr && ins.slot < kSampleMaxDspSlots)
                  ? RunSvfIntrinsic(regs[ins.a], regs[ins.b], regs[ins.c], in.sr, in.dspState + (ins.slot * kSampleDspSlotFloats), 1)
                  : 0.0f;
               FIELD_NEXT();
            FIELD_OP(SvfBp)
               regs[ins.dst] = (in.dspState != nullptr && ins.slot < kSampleMaxDspSlots)
                  ? RunSvfIntrinsic(regs[ins.a], regs[ins.b], regs[ins.c], in.sr, in.dspState + (ins.slot * kSampleDspSlotFloats), 2)
                  : 0.0f;
               FIELD_NEXT();
            FIELD_OP(OnePole)
               regs[ins.dst] = (in.dspState != nullptr && ins.slot < kSampleMaxDspSlots)
                  ? RunOnePoleIntrinsic(regs[ins.a], regs[ins.b], in.sr, in.dspState + (ins.slot * kSampleDspSlotFloats))
                  : 0.0f;
               FIELD_NEXT();
            FIELD_OP(DcBlock)
               regs[ins.dst] = (in.dspState != nullptr && ins.slot < kSampleMaxDspSlots)
                  ? RunDcBlockIntrinsic(regs[ins.a], in.sr, in.dspState + (ins.slot * kSampleDspSlotFloats))
                  : 0.0f;
               FIELD_NEXT();
            FIELD_OP(AdaaTanh)
               regs[ins.dst] = (in.dspState != nullptr && ins.slot < kSampleMaxDspSlots)
                  ? RunAdaaTanhIntrinsic(regs[ins.a], in.dspState + (ins.slot * kSampleDspSlotFloats))
                  : DspMath::FastTanh(regs[ins.a]);
               FIELD_NEXT();
            FIELD_OP(Allpass)
               regs[ins.dst] = RunAllpassIntrinsic(prog, in, (int)ins.slot, regs[ins.a], regs[ins.b], regs[ins.c]);
               FIELD_NEXT();
            FIELD_OP(LoadBin) regs[ins.dst] = (float)in.bin; FIELD_NEXT();
            FIELD_OP(LoadBins) regs[ins.dst] = in.spec ? (float)in.spec->bins : 0.0f; FIELD_NEXT();
            FIELD_OP(LoadBinHz) regs[ins.dst] = in.spec ? in.spec->binhz : 0.0f; FIELD_NEXT();
            FIELD_OP(LoadHop) regs[ins.dst] = in.spec ? in.spec->hop : 0.0f; FIELD_NEXT();
            FIELD_OP(BinAt)
               regs[ins.dst] = in.spec ? SpectralBinAt(*in.spec, ins.a, regs[ins.b]) : 0.0f;
               FIELD_NEXT();
#if defined(__GNUC__) || defined(__clang__)
      L_Done: ;
#else
            default:
               assert(false && "SampleRuntime: unhandled opcode");
               regs[ins.dst] = 0.0f;
               break;
         }
      }
#endif
      #undef FIELD_OP
      #undef FIELD_NEXT
      return (prog.outReg >= 0) ? regs[prog.outReg] : 0.0f;
   }
}
