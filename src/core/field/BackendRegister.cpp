#include "BackendRegister.h"
#include "FieldRules.h"

#include "FieldAst.h"
#include "FieldLex.h"
#include "FieldParse.h"
#include "core/bci/BciTypes.h"
#include "../../audio/PhaseShape.h"

#include <unordered_map>
#include <unordered_set>
#include <cmath>

// A dedicated compiler for the sample domain rather than a shared pass with
// FieldIR.cpp's typed-IR Element/Pixel lowering: the sample domain's target
// is straight-line register bytecode with no runtime branches (an audio-
// thread interpreter must never backward-jump or recurse - see
// SampleRuntime.h), which is a different enough code-generation problem
// (branchless if/else via Select, compile-time-unrolled for, no vectors)
// that sharing IRNode/IRStmt would mean bolting a second, mismatched
// codegen target onto a data structure designed for the GLSL-shaped
// Element/Pixel backends. This mirrors the existing convention of one
// dedicated lowering entry point per domain (LowerElementProgramToIR vs
// LowerPixelProgramToIR) rather than one generic pass for every domain.
namespace Field
{
   namespace
   {
      bool IsReservedName(const std::string& name)
      {
         return name == "in" || name == "out" || name == "sr" || name == "n" ||
                name == "freq" || name == "gate" ||
                name == "noteOn" || name == "notePitch" || name == "noteVel" ||
                name == "noteNum" || name == "beat";
      }

      struct Ctx
      {
         SampleProgram& prog;
         FieldError& err;
         bool notesHost = false; // true only when compiling for a Field Notes node
         // Spectral Field host: the kernel runs once per STFT bin and sees
         // mag/phase/freq instead of in/out (docs/plans/spectral-field).
         bool spectralHost = false;
         uint8_t binReg = 0;            // LoadBin, emitted once at entry
         std::string specInputName;     // 'input bin audio B' name, or empty

         bool Failed() const { return !err.Empty(); }

         void Fail(const std::string& msg, const SourceSpan& span, const std::string& hint = "")
         {
            if (Failed()) return; // keep the first error
            err.message = msg;
            err.hint = hint;
            err.span = span;
         }

         uint8_t AllocReg(const SourceSpan& span)
         {
            if (Failed()) return 0;
            if (prog.numRegs >= kSampleMaxRegs)
            {
               Fail("sample-domain kernel exceeds the register cap (" + std::to_string(kSampleMaxRegs) + ")",
                    span, "kernel is too complex for v1; split into fewer intermediate expressions");
               return 0;
            }
            return (uint8_t)(prog.numRegs++);
         }

         void Emit(SampleOp op, uint8_t dst, uint8_t a, uint8_t b, uint8_t c, float imm, const SourceSpan& span, uint8_t slot = 0)
         {
            if (Failed()) return;
            if ((int)prog.code.size() >= kSampleMaxInstr)
            {
               Fail("sample-domain kernel exceeds the instruction cap (" + std::to_string(kSampleMaxInstr) + ")",
                    span, "kernel is too complex for v1; split into fewer statements");
               return;
            }
            SampleInstr in;
            in.op = op; in.dst = dst; in.a = a; in.b = b; in.c = c; in.slot = slot; in.imm = imm;
            prog.code.push_back(in);
         }

         uint8_t AllocDspSlot(const SourceSpan& span)
         {
            if (Failed()) return 0;
            if (prog.numDspSlots >= kSampleMaxDspSlots)
            {
               Fail("sample-domain kernel exceeds the DSP intrinsic slot cap (" + std::to_string(kSampleMaxDspSlots) + ")",
                    span, "reduce the number of stateful filter/waveshaper intrinsic calls");
               return 0;
            }
            return (uint8_t)(prog.numDspSlots++);
         }

         std::vector<uint8_t> condStack;

         uint8_t ActiveCond() const
         {
            return condStack.empty() ? 0 : condStack.back();
         }
         bool HasActiveCond() const
         {
            return !condStack.empty();
         }
      };

      // Names only the spectral host reserves (bin facts and the per-bin
      // spectrum); 'freq' is already reserved in every sample host.
      bool IsSpectralName(const std::string& name)
      {
         return name == "bin" || name == "bins" || name == "binhz" || name == "hop" ||
                name == "mag" || name == "phase";
      }

      bool IsReservedFor(const Ctx& ctx, const std::string& name)
      {
         return IsReservedName(name) || (ctx.spectralHost && IsSpectralName(name));
      }

      // Sample-host names a spectral kernel cannot see.
      bool IsSpectralRefused(const std::string& name)
      {
         return name == "in" || name == "out" || name == "n" || name == "gate" ||
                name == "noteOn" || name == "notePitch" || name == "noteVel" ||
                name == "noteNum" || name == "beat";
      }

      void FailSpectralRefused(Ctx& ctx, const std::string& name, const SourceSpan& span)
      {
         ctx.Fail("a spectral kernel has no '" + name + "'", span,
                  "it runs once per bin and sees mag, phase and freq; write those to change the sound");
      }

      using Scope = std::unordered_map<std::string, uint8_t>;
      using TableScope = std::unordered_map<std::string, int>;

      uint8_t CompileExpr(Ctx& ctx, const AstNodePtr& node, Scope& scope, const TableScope& tableScope);

      uint8_t EmitImm(Ctx& ctx, float value, const SourceSpan& span)
      {
         uint8_t dst = ctx.AllocReg(span);
         ctx.Emit(SampleOp::LoadImm, dst, 0, 0, 0, value, span);
         return dst;
      }

      // Fixed-arity intrinsic dispatch shared by both the operator forms
      // (unary '-', '!') and the function-call forms (sin(x), clamp(x,l,h), ...).
      uint8_t CompileCall(Ctx& ctx, const AstCall& call, Scope& scope, const TableScope& tableScope)
      {
         const std::string& c = call.callee;
         auto arg = [&](size_t i) -> uint8_t { return CompileExpr(ctx, call.args[i], scope, tableScope); };

         if (c.size() > 3 && c.compare(c.size() - 3, 3, ".at") == 0)
         {
            const std::string base = c.substr(0, c.size() - 3);
            if (!ctx.spectralHost)
            {
               ctx.Fail("'" + c + "' needs a Spectral Field node", call.span,
                        "X.at(k) reads another bin; the sample domain has no bins");
               return 0;
            }
            if (call.args.size() != 1)
            {
               ctx.Fail("'.at' takes exactly 1 argument (bin index)", call.span);
               return 0;
            }
            int array = -1;
            if (base == "mag") array = kBinArrayMag;
            else if (base == "phase") array = kBinArrayPhase;
            else if (base == "freq") array = kBinArrayFreq;
            else if (!ctx.specInputName.empty() && base == ctx.specInputName + ".mag") array = kBinArrayBMag;
            else if (!ctx.specInputName.empty() && base == ctx.specInputName + ".phase") array = kBinArrayBPhase;
            else if (!ctx.specInputName.empty() && base == ctx.specInputName + ".freq") array = kBinArrayBFreq;
            else
            {
               for (int i = 0; i < (int)ctx.prog.state.size(); i++)
                  if (ctx.prog.state[i].name == base) { array = kBinArrayState + i; break; }
            }
            if (array < 0)
            {
               ctx.Fail("'" + base + ".at' reads nothing", call.span,
                        ".at(k) reads mag, phase, freq, a state cell or the bin input's .mag/.phase/.freq");
               return 0;
            }
            uint8_t k = arg(0);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::BinAt, dst, (uint8_t)array, k, 0, 0.0f, call.span);
            return dst;
         }
         if (ctx.spectralHost && (c == "delay" || c == "tick" || c == "deg" || c == "note" ||
                                  c == "blep_saw" || c == "blep_pulse" ||
                                  c == "svf_lp" || c == "svf_hp" || c == "svf_bp" ||
                                  c == "onepole" || c == "dcblock" || c == "adaa_tanh" || c == "allpass" ||
                                  c.compare(0, 7, "reduce.") == 0))
         {
            ctx.Fail("'" + c + "' is not available in a spectral kernel", call.span,
                     "a spectral kernel runs once per bin per frame; keep memory in 'state'");
            return 0;
         }

         auto unary = [&](SampleOp op) -> uint8_t
         {
            if (call.args.size() != 1)
            {
               ctx.Fail("'" + c + "' takes exactly 1 argument", call.span);
               return 0;
            }
            uint8_t a = arg(0);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(op, dst, a, 0, 0, 0.0f, call.span);
            return dst;
         };
         auto binary = [&](SampleOp op) -> uint8_t
         {
            if (call.args.size() != 2)
            {
               ctx.Fail("'" + c + "' takes exactly 2 arguments", call.span);
               return 0;
            }
            uint8_t a = arg(0);
            uint8_t b = arg(1);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(op, dst, a, b, 0, 0.0f, call.span);
            return dst;
         };

         if (c == "sin") return unary(SampleOp::Sin);
         if (c == "cos") return unary(SampleOp::Cos);
         if (c == "tan") return unary(SampleOp::Tan);
         if (c == "tanh") return unary(SampleOp::Tanh);
         if (c == "sqrt") return unary(SampleOp::Sqrt);
         if (c == "abs") return unary(SampleOp::Abs);
         if (c == "floor") return unary(SampleOp::Floor);
         if (c == "ceil") return unary(SampleOp::Ceil);
         if (c == "fract") return unary(SampleOp::Fract);
         if (c == "exp") return unary(SampleOp::Exp);
         if (c == "log") return unary(SampleOp::Log);
         if (c == "min") return binary(SampleOp::Min);
         if (c == "max") return binary(SampleOp::Max);
         if (c == "pow") return binary(SampleOp::Pow);
         if (c == "mod" || c == "fmod") return binary(SampleOp::Mod);
         if (c == "step") return binary(SampleOp::Step);
         if (c == "atan2") return binary(SampleOp::Atan2);
         if (c == "round") return unary(SampleOp::Round);
         if (c == "sign") return unary(SampleOp::Sign);
         if (c == "blep_saw")
         {
            if (call.args.size() != 2)
            {
               ctx.Fail("'blep_saw' takes exactly 2 arguments (phase, dt)", call.span);
               return 0;
            }
            uint8_t phase = arg(0);
            uint8_t dt = arg(1);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::BlepSaw, dst, phase, dt, 0, 0.0f, call.span);
            return dst;
         }
         if (c == "blep_pulse")
         {
            if (call.args.size() != 3)
            {
               ctx.Fail("'blep_pulse' takes exactly 3 arguments (phase, dt, pw)", call.span);
               return 0;
            }
            uint8_t phase = arg(0);
            uint8_t dt = arg(1);
            uint8_t pw = arg(2);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::BlepPulse, dst, phase, dt, pw, 0.0f, call.span);
            return dst;
         }
         if (c == "svf_lp" || c == "svf_hp" || c == "svf_bp")
         {
            if (call.args.size() != 3)
            {
               ctx.Fail("'" + c + "' takes exactly 3 arguments (x, cutoff, q)", call.span);
               return 0;
            }
            uint8_t x = arg(0);
            uint8_t cutoff = arg(1);
            uint8_t q = arg(2);
            uint8_t slot = ctx.AllocDspSlot(call.span);
            uint8_t dst = ctx.AllocReg(call.span);
            const SampleOp op = (c == "svf_hp") ? SampleOp::SvfHp : ((c == "svf_bp") ? SampleOp::SvfBp : SampleOp::SvfLp);
            ctx.Emit(op, dst, x, cutoff, q, 0.0f, call.span, slot);
            return dst;
         }
         if (c == "onepole")
         {
            if (call.args.size() != 2)
            {
               ctx.Fail("'onepole' takes exactly 2 arguments (x, cutoff)", call.span);
               return 0;
            }
            uint8_t x = arg(0);
            uint8_t cutoff = arg(1);
            uint8_t slot = ctx.AllocDspSlot(call.span);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::OnePole, dst, x, cutoff, 0, 0.0f, call.span, slot);
            return dst;
         }
         if (c == "dcblock")
         {
            if (call.args.size() != 1)
            {
               ctx.Fail("'dcblock' takes exactly 1 argument (x)", call.span);
               return 0;
            }
            uint8_t x = arg(0);
            uint8_t slot = ctx.AllocDspSlot(call.span);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::DcBlock, dst, x, 0, 0, 0.0f, call.span, slot);
            return dst;
         }
         if (c == "adaa_tanh")
         {
            if (call.args.size() != 1)
            {
               ctx.Fail("'adaa_tanh' takes exactly 1 argument (x)", call.span);
               return 0;
            }
            uint8_t x = arg(0);
            uint8_t slot = ctx.AllocDspSlot(call.span);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::AdaaTanh, dst, x, 0, 0, 0.0f, call.span, slot);
            return dst;
         }
         if (c == "allpass")
         {
            if (call.args.size() != 3)
            {
               ctx.Fail("'allpass' takes exactly 3 arguments (x, delaySamples, g)", call.span);
               return 0;
            }
            uint8_t x = arg(0);
            uint8_t delayReg = arg(1);
            uint8_t g = arg(2);
            if (ctx.Failed()) return 0;

            int cap = 4096; // dynamic fractional delay capacity (~85 ms at 48 kHz)
            const auto& dArg = call.args[1];
            if (dArg && dArg->kind == AstKind::Literal)
            {
               const double numVal = static_cast<AstLiteral*>(dArg.get())->numberValue;
               if (numVal < 1.0)
               {
                  ctx.Fail("allpass delay length must be >= 1 sample", dArg->span);
                  return 0;
               }
               cap = (int)std::ceil(numVal) + 2;
               if (cap < 2) cap = 2;
            }

            const int delayIdx = (int)ctx.prog.delays.size();
            if (delayIdx >= kSampleMaxDelayLines)
            {
               ctx.Fail("sample-domain kernel exceeds the delay-line count cap (" + std::to_string(kSampleMaxDelayLines) + ")",
                        call.span);
               return 0;
            }
            int currentTotalCells = 0;
            for (const auto& dl : ctx.prog.delays)
               currentTotalCells += dl.length;
            if (currentTotalCells + cap > kSampleMaxDelayCells)
            {
               ctx.Fail("sample-domain kernel exceeds the cumulative delay-buffer cap (" +
                        std::to_string(currentTotalCells + cap) + " > " +
                        std::to_string(kSampleMaxDelayCells) + " cells)", call.span);
               return 0;
            }

            SampleDelayLine dl;
            dl.bufferOffset = currentTotalCells;
            dl.length = cap;
            dl.cursorIndex = delayIdx;
            ctx.prog.delays.push_back(dl);

            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Allpass, dst, x, delayReg, g, 0.0f, call.span, (uint8_t)delayIdx);
            return dst;
         }
         PhaseShape::Kind shape;
         if (PhaseShape::FieldBuiltin(c.c_str(), shape))
         {
            if (call.args.size() != 2)
            {
               ctx.Fail("'" + c + "' takes exactly 2 arguments (phase, amount)", call.span);
               return 0;
            }
            uint8_t a = arg(0);
            uint8_t b = arg(1);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::PhaseShape, dst, a, b, 0, (float)(int)shape, call.span);
            return dst;
         }
         if (c == "clamp" || c == "smoothstep")
         {
            if (call.args.size() != 3)
            {
               ctx.Fail(c == "clamp" ? "'clamp' takes exactly 3 arguments (x, lo, hi)" : "'smoothstep' takes exactly 3 arguments (from, to, x)", call.span);
               return 0;
            }
            uint8_t x = arg(0);
            uint8_t lo = arg(1);
            uint8_t hi = arg(2);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(c == "clamp" ? SampleOp::Clamp : SampleOp::SmoothStep, dst, x, lo, hi, 0.0f, call.span);
            return dst;
         }
         if (c == "if")
         {
            if (call.args.size() != 3)
            {
               ctx.Fail("'if' takes exactly 3 arguments (cond, then_val, else_val)", call.span);
               return 0;
            }
            uint8_t cond = arg(0);
            uint8_t thenVal = arg(1);
            uint8_t elseVal = arg(2);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Select, dst, cond, thenVal, elseVal, 0.0f, call.span);
            return dst;
         }
         if (c == "mix" || c == "lerp")
         {
            if (call.args.size() != 3)
            {
               ctx.Fail("'" + c + "' takes exactly 3 arguments (a, b, t)", call.span);
               return 0;
            }
            uint8_t a = arg(0);
            uint8_t b = arg(1);
            uint8_t t = arg(2);
            uint8_t subReg = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Sub, subReg, b, a, 0, 0.0f, call.span);
            uint8_t mulReg = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Mul, mulReg, subReg, t, 0, 0.0f, call.span);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Add, dst, a, mulReg, 0, 0.0f, call.span);
            return dst;
         }
         if (c == "delay")
         {
            if (call.args.size() != 2)
            {
               ctx.Fail("'delay' takes exactly 2 arguments (x, samples)", call.span);
               return 0;
            }
            uint8_t srcReg = arg(0);
            if (ctx.Failed()) return 0;

            const auto& lenArg = call.args[1];
            if (!lenArg || lenArg->kind != AstKind::Literal)
            {
               ctx.Fail("delay length must be a compile-time constant integer literal", lenArg ? lenArg->span : call.span);
               return 0;
            }
            auto* lit = static_cast<AstLiteral*>(lenArg.get());
            double numVal = lit->numberValue;
            if (numVal < 1.0 || std::floor(numVal) != numVal)
            {
               ctx.Fail("delay length must be a positive integer literal (>= 1)", lenArg->span);
               return 0;
            }
            int delaySamples = (int)numVal;

            int delayIdx = (int)ctx.prog.delays.size();
            if (delayIdx >= kSampleMaxDelayLines)
            {
               ctx.Fail("sample-domain kernel exceeds the delay-line count cap (" + std::to_string(kSampleMaxDelayLines) + ")",
                        call.span);
               return 0;
            }

            int currentTotalCells = 0;
            for (const auto& dl : ctx.prog.delays)
               currentTotalCells += dl.length;

            if (currentTotalCells + delaySamples > kSampleMaxDelayCells)
            {
               ctx.Fail("sample-domain kernel exceeds the cumulative delay-buffer cap (" +
                        std::to_string(currentTotalCells + delaySamples) + " > " +
                        std::to_string(kSampleMaxDelayCells) + " cells)", call.span);
               return 0;
            }

            SampleDelayLine dl;
            dl.bufferOffset = currentTotalCells;
            dl.length = delaySamples;
            dl.cursorIndex = delayIdx;
            ctx.prog.delays.push_back(dl);

            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Delay, dst, (uint8_t)delayIdx, srcReg, 0, 0.0f, call.span);
            return dst;
         }
         if (c == "tick")
         {
            if (call.args.size() != 1)
            {
               ctx.Fail("'tick' takes exactly 1 argument (division in beats, e.g. 1/16)", call.span);
               return 0;
            }
            uint8_t a = arg(0);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Tick, dst, a, 0, 0, 0.0f, call.span);
            return dst;
         }
         if (c == "deg")
         {
            if (call.args.size() != 1)
            {
               ctx.Fail("'deg' takes exactly 1 argument (scale degree)", call.span);
               return 0;
            }
            uint8_t a = arg(0);
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Deg, dst, a, 0, 0, 0.0f, call.span);
            return dst;
         }
         if (c == "rand")
         {
            if (!ctx.notesHost && !ctx.spectralHost)
            {
               ctx.Fail("rand() needs a Field Notes node", call.span,
                        "the sample domain has no random source outside Field Notes");
               return 0;
            }
            if (!call.args.empty())
            {
               ctx.Fail("'rand' takes no arguments", call.span);
               return 0;
            }
            uint8_t dst = ctx.AllocReg(call.span);
            ctx.Emit(SampleOp::Rand, dst, 0, 0, 0, 0.0f, call.span);
            return dst;
         }
         if (c == "note")
         {
            ctx.Fail("note() is a statement, not a value", call.span,
                     "write it on its own line inside an if: if (tick(1/16) > 0.5) { note(60, 0.8, 1/16) }");
            return 0;
         }
         if (c == "reduce.rms")
         {
            ctx.Fail("reduce.rms publishes to the frame domain and has no per-sample value",
                     call.span, "write it as its own statement: reduce.rms(in, lo, hi)");
            return 0;
         }
         if (c == "map" || c == "reduce.sum" || c == "reduce.mean" || c == "reduce.min" || c == "reduce.max" ||
             c == "broadcast" || c == "resample" || c == "downsample")
         {
            ctx.Fail("'" + c + "' is not supported inside a sample-domain kernel in v1", call.span,
                     "map/broadcast/resample/downsample/reduce (other than reduce.rms(in,lo,hi)) are out of scope for step 9");
            return 0;
         }

         ctx.Fail("unknown function '" + c + "'", call.span);
         return 0;
      }

      uint8_t CompileExpr(Ctx& ctx, const AstNodePtr& node, Scope& scope, const TableScope& tableScope)
      {
         if (ctx.Failed() || !node) return 0;

         switch (node->kind)
         {
            case AstKind::Literal:
            {
               auto* lit = static_cast<AstLiteral*>(node.get());
               return EmitImm(ctx, (float)lit->numberValue, node->span);
            }
            case AstKind::Ident:
            {
               auto* id = static_cast<AstIdent*>(node.get());
               if (ctx.spectralHost)
               {
                  const std::string& nm = id->name;
                  SampleOp binOp = SampleOp::Count;
                  if (nm == "bin") binOp = SampleOp::LoadBin;
                  else if (nm == "bins") binOp = SampleOp::LoadBins;
                  else if (nm == "binhz") binOp = SampleOp::LoadBinHz;
                  else if (nm == "hop") binOp = SampleOp::LoadHop;
                  if (binOp != SampleOp::Count)
                  {
                     uint8_t dst = ctx.AllocReg(node->span);
                     ctx.Emit(binOp, dst, 0, 0, 0, 0.0f, node->span);
                     return dst;
                  }
                  if (IsSpectralRefused(nm))
                  {
                     FailSpectralRefused(ctx, nm, node->span);
                     return 0;
                  }
                  if (!ctx.specInputName.empty() && nm == ctx.specInputName)
                  {
                     ctx.Fail("'" + nm + "' is a whole spectrum, not a value", node->span,
                              "read " + nm + ".mag, " + nm + ".phase or " + nm + ".freq");
                     return 0;
                  }
                  if (nm == "mag" || nm == "phase" || nm == "freq")
                     return scope[nm]; // seeded at entry, rebound by assignment
               }
               if (id->name == "in")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadIn, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "sr")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadSr, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "n")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadN, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "freq")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadFreq, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "gate")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadGate, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               // Step 26 (OPEN-D note history): folded into the sample
               // domain's reserved set alongside freq/gate, rather than a
               // main-thread frame-domain VM - FieldSynthNode has no
               // element/pixel kernel to host one, and freq/gate already
               // establish the precedent that a per-voice/per-node note
               // fact is a sample-domain reserved read, not a param.
               if (id->name == "noteOn")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadNoteOn, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "notePitch")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadNotePitch, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "noteVel")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadNoteVel, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "noteNum")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadNoteNum, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (id->name == "beat")
               {
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadBeat, dst, 0, 0, 0, 0.0f, node->span);
                  return dst;
               }
               if (tableScope.count(id->name))
               {
                  ctx.Fail("table '" + id->name + "' cannot be read as a bare identifier", node->span,
                           "index it with square brackets: '" + id->name + "[idx]'");
                  return 0;
               }
               auto it = scope.find(id->name);
               if (it == scope.end())
               {
                  ctx.Fail("used before assignment: '" + id->name + "'", node->span,
                           "declare it with state/param, or assign it before reading");
                  return 0;
               }
               return it->second;
            }
            case AstKind::Unary:
            {
               auto* u = static_cast<AstUnary*>(node.get());
               uint8_t a = CompileExpr(ctx, u->operand, scope, tableScope);
               uint8_t dst = ctx.AllocReg(node->span);
               if (u->op == "-") ctx.Emit(SampleOp::Neg, dst, a, 0, 0, 0.0f, node->span);
               else if (u->op == "!") ctx.Emit(SampleOp::LogNot, dst, a, 0, 0, 0.0f, node->span);
               else ctx.Fail("unary operator '" + u->op + "' is not supported in the sample domain", node->span);
               return dst;
            }
            case AstKind::Binary:
            {
               auto* b = static_cast<AstBinary*>(node.get());
               uint8_t lhs = CompileExpr(ctx, b->lhs, scope, tableScope);
               uint8_t rhs = CompileExpr(ctx, b->rhs, scope, tableScope);
               SampleOp op;
               if (b->op == "+") op = SampleOp::Add;
               else if (b->op == "-") op = SampleOp::Sub;
               else if (b->op == "*") op = SampleOp::Mul;
               else if (b->op == "/") op = SampleOp::Div;
               else if (b->op == "%") op = SampleOp::Mod;
               else if (b->op == "^") op = SampleOp::Pow;
               else if (b->op == "<") op = SampleOp::Lt;
               else if (b->op == "<=") op = SampleOp::Le;
               else if (b->op == ">") op = SampleOp::Gt;
               else if (b->op == ">=") op = SampleOp::Ge;
               else if (b->op == "==") op = SampleOp::Eq;
               else if (b->op == "!=") op = SampleOp::Ne;
               else if (b->op == "&&") op = SampleOp::LogAnd;
               else if (b->op == "||") op = SampleOp::LogOr;
               else
               {
                  ctx.Fail("operator '" + b->op + "' is not supported in the sample domain", node->span);
                  return 0;
               }
               uint8_t dst = ctx.AllocReg(node->span);
               ctx.Emit(op, dst, lhs, rhs, 0, 0.0f, node->span);
               return dst;
            }
            case AstKind::Call:
               return CompileCall(ctx, *static_cast<AstCall*>(node.get()), scope, tableScope);
            case AstKind::Index:
            {
               auto* idx = static_cast<AstIndex*>(node.get());
               if (!idx->base || idx->base->kind != AstKind::Ident)
               {
                  ctx.Fail("indexed expression must be a table identifier in the sample domain", node->span);
                  return 0;
               }
               const std::string& tblName = static_cast<AstIdent*>(idx->base.get())->name;
               auto tit = tableScope.find(tblName);
               if (tit == tableScope.end())
               {
                  ctx.Fail("'" + tblName + "' is not a declared state table", idx->base->span,
                           "declare it with 'state float " + tblName + "[N] = init'");
                  return 0;
               }
               uint8_t idxReg = CompileExpr(ctx, idx->index, scope, tableScope);
               if (ctx.Failed()) return 0;
               uint8_t dst = ctx.AllocReg(node->span);
               ctx.Emit(SampleOp::LoadTable, dst, (uint8_t)tit->second, idxReg, 0, 0.0f, node->span);
               return dst;
            }
            case AstKind::Access:
            {
               auto* acc = static_cast<AstAccess*>(node.get());
               if (acc->base && acc->base->kind == AstKind::Ident &&
                   static_cast<AstIdent*>(acc->base.get())->name == "brain" &&
                   scope.find("brain") == scope.end())
               {
                  const int brainId = Bci::FindBrainGlobalId(acc->field);
                  if (brainId < 0)
                  {
                     ctx.Fail("unknown brain symbol 'brain." + acc->field + "'", node->span);
                     return 0;
                  }
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::LoadBrain, dst, 0, 0, 0, (float)brainId, node->span);
                  return dst;
               }
               if (ctx.spectralHost && acc->base && acc->base->kind == AstKind::Ident &&
                   !ctx.specInputName.empty() &&
                   static_cast<AstIdent*>(acc->base.get())->name == ctx.specInputName)
               {
                  int array = -1;
                  if (acc->field == "mag") array = kBinArrayBMag;
                  else if (acc->field == "phase") array = kBinArrayBPhase;
                  else if (acc->field == "freq") array = kBinArrayBFreq;
                  if (array < 0)
                  {
                     ctx.Fail("bin input '" + ctx.specInputName + "' has no '" + acc->field + "'", node->span,
                              "use ." "mag, .phase or .freq");
                     return 0;
                  }
                  uint8_t dst = ctx.AllocReg(node->span);
                  ctx.Emit(SampleOp::BinAt, dst, (uint8_t)array, ctx.binReg, 0, 0.0f, node->span);
                  return dst;
               }
            }
               ctx.Fail("vector/swizzle access is not supported in the sample domain in v1", node->span,
                        "v1 is scalar-only; split vectors into separate float state/params");
               return 0;
            default:
               ctx.Fail("expression kind is not supported in the sample domain", node->span);
               return 0;
         }
      }

      void CompileBlock(Ctx& ctx, const std::vector<AstNodePtr>& stmts, Scope& scope, TableScope& tableScope);
      void CompileStmt(Ctx& ctx, const AstNodePtr& stmt, Scope& scope, TableScope& tableScope);

      // ParseIf/ParseFor accept a single statement as a body without
      // requiring braces (if (cond) x = 1, no Block wrapper) - normalize
      // both shapes here so CompileBlock always sees a real statement list.
      void CompileBodyNode(Ctx& ctx, const AstNodePtr& node, Scope& scope, TableScope& tableScope)
      {
         if (!node) return;
         if (node->kind == AstKind::Block)
            CompileBlock(ctx, static_cast<AstBlock*>(node.get())->statements, scope, tableScope);
         else
            CompileStmt(ctx, node, scope, tableScope);
      }

      void CompileStmt(Ctx& ctx, const AstNodePtr& stmt, Scope& scope, TableScope& tableScope)
      {
         if (ctx.Failed() || !stmt) return;

         switch (stmt->kind)
         {
            case AstKind::DeclState:
            {
               auto* d = static_cast<AstDeclState*>(stmt.get());
               if (IsReservedFor(ctx, d->name))
               {
                  ctx.Fail("'" + d->name + "' is a reserved name (in/out/sr/n) and cannot be declared", stmt->span);
                  return;
               }
               if (scope.count(d->name) || tableScope.count(d->name))
               {
                  ctx.Fail("duplicate declaration of '" + d->name + "'", stmt->span);
                  return;
               }
               if (!d->typeName.empty() && d->typeName != "float")
               {
                  ctx.Fail("state type '" + d->typeName + "' is not supported in the sample domain in v1",
                           stmt->span, "v1 state cells are scalar float only");
                  return;
               }
               float initVal = 0.0f;
               if (d->initExpr)
               {
                  if (d->initExpr->kind != AstKind::Literal)
                  {
                     ctx.Fail("state initial value must be a compile-time constant", d->initExpr->span);
                     return;
                  }
                  initVal = (float)static_cast<AstLiteral*>(d->initExpr.get())->numberValue;
               }

               if (d->tableSize > 0 && ctx.spectralHost)
               {
                  ctx.Fail("state tables are not available in a spectral kernel", stmt->span,
                           "state is already one cell per bin; read other bins with " + d->name + ".at(k)");
                  return;
               }
               if (d->tableSize > 0)
               {
                  int tableIdx = (int)ctx.prog.tables.size();
                  if (tableIdx >= kSampleMaxTables)
                  {
                     ctx.Fail("sample-domain kernel exceeds the table count cap (" + std::to_string(kSampleMaxTables) + ")",
                              stmt->span);
                     return;
                  }

                  int currentTotalCells = 0;
                  for (const auto& tbl : ctx.prog.tables)
                     currentTotalCells += tbl.length;

                  if (currentTotalCells + d->tableSize > kSampleMaxTableCells)
                  {
                     ctx.Fail("sample-domain kernel exceeds the cumulative table-buffer cap (" +
                              std::to_string(currentTotalCells + d->tableSize) + " > " +
                              std::to_string(kSampleMaxTableCells) + " cells)", stmt->span);
                     return;
                  }

                  SampleTable tbl;
                  tbl.name = d->name;
                  tbl.bufferOffset = currentTotalCells;
                  tbl.length = d->tableSize;
                  tbl.initialValue = initVal;
                  ctx.prog.tables.push_back(tbl);

                  tableScope[d->name] = tableIdx;
                  return;
               }

               SampleStateInit si;
               si.name = d->name;
               si.typeName = "float";
               si.initialValue = initVal;
               int stateIndex = (int)ctx.prog.state.size();
               if (ctx.spectralHost && stateIndex >= kSpectralMaxStateCells)
               {
                  ctx.Fail("spectral kernel exceeds the state-cell cap (" + std::to_string(kSpectralMaxStateCells) + " per bin)",
                           stmt->span);
                  return;
               }
               if (stateIndex >= kSampleMaxStateCells)
               {
                  ctx.Fail("sample-domain kernel exceeds the state-cell cap (" + std::to_string(kSampleMaxStateCells) + ")",
                           stmt->span);
                  return;
               }
               ctx.prog.state.push_back(si);
               uint8_t dst = ctx.AllocReg(stmt->span);
               ctx.Emit(SampleOp::LoadState, dst, (uint8_t)stateIndex, 0, 0, 0.0f, stmt->span);
               scope[d->name] = dst;
               return;
            }
            case AstKind::DeclParam:
            {
               auto* d = static_cast<AstDeclParam*>(stmt.get());
               if (IsReservedFor(ctx, d->name))
               {
                  ctx.Fail("'" + d->name + "' is a reserved name (in/out/sr/n) and cannot be declared", stmt->span);
                  return;
               }
               if (scope.count(d->name))
               {
                  ctx.Fail("duplicate declaration of '" + d->name + "'", stmt->span);
                  return;
               }
               if (!d->typeName.empty() && d->typeName != "float")
               {
                  ctx.Fail("param type '" + d->typeName + "' is not supported in the sample domain in v1",
                           stmt->span, "v1 params are scalar float only");
                  return;
               }
               if ((int)ctx.prog.params.size() >= 128)
               {
                  ctx.Fail("param count exceeds kMaxParams (128) in src/audio/ParamMailbox.h", stmt->span);
                  return;
               }
               SampleParamSlot ps;
               ps.name = d->name;
               ps.defaultValue = (float)d->defaultValue;
               ps.minValue = (float)d->minVal;
               ps.maxValue = (float)d->maxVal;
               int paramIndex = (int)ctx.prog.params.size();
               ctx.prog.params.push_back(ps);
               uint8_t dst = ctx.AllocReg(stmt->span);
               ctx.Emit(SampleOp::LoadParam, dst, (uint8_t)paramIndex, 0, 0, 0.0f, stmt->span);
               scope[d->name] = dst;
               return;
            }
            case AstKind::DeclAttrib:
               ctx.Fail("'attrib' is not defined in the sample domain", stmt->span,
                        "use 'state' for per-voice memory, or 'param' for a user control");
               return;
            case AstKind::DeclOutput:
            {
               // Build step 12 (doc S1.6): collected independently of
               // FieldIR.h's DeclOutput/DeclInput lowering - same grammar
               // and per-entry shape, genuinely separate implementation.
               auto* d = static_cast<AstDeclOutput*>(stmt.get());
               if (ctx.spectralHost)
               {
                  ctx.Fail("a spectral kernel has no declared outputs", stmt->span,
                           "its output is the spectrum: write mag, phase or freq");
                  return;
               }
               if (IsReservedFor(ctx, d->name))
               {
                  ctx.Fail("'" + d->name + "' is a reserved name (in/out/sr/n/freq/gate/noteOn/notePitch/noteVel) and cannot be declared", stmt->span);
                  return;
               }
               if (scope.count(d->name))
               {
                  ctx.Fail("duplicate declaration of '" + d->name + "'", stmt->span);
                  return;
               }
               static const std::unordered_set<std::string> kValidDomains = { "graph", "frame", "element", "pixel", "sample" };
               if (kValidDomains.find(d->domainName) == kValidDomains.end())
               {
                  ctx.Fail("unknown domain '" + d->domainName + "' in output declaration", stmt->span);
                  return;
               }
               if (d->domainName == "graph")
               {
                  ctx.Fail("'output' cannot declare a graph-domain pin (graph domain has no per-frame dataflow to expose)", stmt->span);
                  return;
               }
               if (d->domainName == "element" || d->domainName == "pixel")
               {
                  ctx.Fail("a sample-domain kernel cannot declare a '" + d->domainName + "'-domain output pin in v1 (no path from sample to " + d->domainName + " here)", stmt->span);
                  return;
               }
               if (d->typeName != "float" && d->typeName != "audio")
               {
                  ctx.Fail("output type '" + d->typeName + "' is not supported in the sample domain in v1", stmt->span,
                           "v1 sample-domain outputs are float (or 'audio', an alias for float) only");
                  return;
               }
               // S5.6/S5.8 row 4: 'audio' is only legal at 'sample' rate.
               if (d->typeName == "audio" && d->domainName != "sample")
               {
                  ctx.Fail("'audio' pins are only legal in the 'sample' domain (got '" + d->domainName + "')", stmt->span,
                           "a cross-domain audio read would need an explicit resample, not supported in v1");
                  return;
               }
               if ((int)(ctx.prog.declaredOutputs.size() + ctx.prog.declaredInputs.size()) >= 16)
               {
                  ctx.Fail("declared pin count exceeds the 16-pin-per-kernel ceiling (build step 12 v1 limit)", stmt->span);
                  return;
               }

               bool isReduceRmsForm = d->initExpr && d->initExpr->kind == AstKind::Call &&
                                      static_cast<AstCall*>(d->initExpr.get())->callee == "reduce.rms";

               if (d->domainName == "frame")
               {
                  if (!isReduceRmsForm)
                  {
                     ctx.Fail("a frame-domain output declared inside a sample-domain kernel must be exactly reduce.rms(in, loHz, hiHz) in v1", stmt->span,
                              "a plain per-sample expression is sample-domain, not frame-domain; declare 'output sample float' instead, or wrap in reduce.rms");
                     return;
                  }
                  auto* call = static_cast<AstCall*>(d->initExpr.get());
                  if (ctx.prog.hasReduceRms)
                  {
                     ctx.Fail("only one reduce.rms(...) is supported per sample-domain kernel in v1", stmt->span);
                     return;
                  }
                  if (call->args.size() != 3 || call->args[0]->kind != AstKind::Ident ||
                      static_cast<AstIdent*>(call->args[0].get())->name != "in" ||
                      call->args[1]->kind != AstKind::Literal || call->args[2]->kind != AstKind::Literal)
                  {
                     ctx.Fail("reduce.rms in the sample domain requires the exact form reduce.rms(in, loHz, hiHz) with "
                              "compile-time constant loHz/hiHz", stmt->span);
                     return;
                  }
                  ctx.prog.hasReduceRms = true;
                  ctx.prog.reduceLoHz = (float)static_cast<AstLiteral*>(call->args[1].get())->numberValue;
                  ctx.prog.reduceHiHz = (float)static_cast<AstLiteral*>(call->args[2].get())->numberValue;
               }
               else // "sample"
               {
                  if (isReduceRmsForm)
                  {
                     ctx.Fail("reduce.rms(...) produces a frame-domain value; declare this as 'output frame float " + d->name + "', not 'output sample'", stmt->span);
                     return;
                  }
                  if (!d->initExpr)
                  {
                     ctx.Fail("output '" + d->name + "' requires an initializer expression", stmt->span);
                     return;
                  }
                  // Compiled only for validation - step 12 collects the
                  // declaration, it does not yet wire the resulting
                  // register to a node-level output pin (later work).
                  CompileExpr(ctx, d->initExpr, scope, tableScope);
                  if (ctx.Failed()) return;
               }

               SampleDeclaredPin pin;
               pin.name = d->name;
               pin.typeName = d->typeName;
               pin.domainName = d->domainName;
               ctx.prog.declaredOutputs.push_back(pin);
               return;
            }
            case AstKind::DeclInput:
            {
               auto* d = static_cast<AstDeclInput*>(stmt.get());
               if (IsReservedFor(ctx, d->name))
               {
                  ctx.Fail("'" + d->name + "' is a reserved name (in/out/sr/n/freq/gate/noteOn/notePitch/noteVel) and cannot be declared", stmt->span);
                  return;
               }
               if (scope.count(d->name))
               {
                  ctx.Fail("duplicate declaration of '" + d->name + "'", stmt->span);
                  return;
               }
               if (ctx.spectralHost)
               {
                  if (d->domainName != "bin" || d->typeName != "audio")
                  {
                     ctx.Fail("a spectral kernel's input must be 'input bin audio " + d->name + "'", stmt->span,
                              "its bins are read as " + d->name + ".mag, " + d->name + ".phase and " + d->name + ".freq");
                     return;
                  }
                  if (!ctx.specInputName.empty())
                  {
                     ctx.Fail("a spectral kernel takes at most one bin input", stmt->span);
                     return;
                  }
                  SampleDeclaredPin pin;
                  pin.name = d->name;
                  pin.typeName = d->typeName;
                  pin.domainName = d->domainName;
                  ctx.prog.declaredInputs.push_back(pin);
                  ctx.prog.hasSpectralInput = true;
                  ctx.prog.spectralInputName = d->name;
                  ctx.specInputName = d->name;
                  return;
               }
               static const std::unordered_set<std::string> kValidDomains = { "graph", "frame", "element", "pixel", "sample" };
               if (kValidDomains.find(d->domainName) == kValidDomains.end())
               {
                  ctx.Fail("unknown domain '" + d->domainName + "' in input declaration", stmt->span);
                  return;
               }
               if (d->domainName == "graph")
               {
                  ctx.Fail("'input' cannot declare a graph-domain pin (graph domain has no per-frame dataflow to receive into)", stmt->span);
                  return;
               }
               if (d->typeName != "float" && d->typeName != "audio")
               {
                  ctx.Fail("input type '" + d->typeName + "' is not supported in the sample domain in v1", stmt->span,
                           "v1 sample-domain inputs are float (or 'audio', an alias for float) only - 'geometry' has no meaning at sample rate");
                  return;
               }
               // S5.6/S5.8 row 4: 'audio' is only legal at 'sample' rate.
               if (d->typeName == "audio" && d->domainName != "sample")
               {
                  ctx.Fail("'audio' pins are only legal in the 'sample' domain (got '" + d->domainName + "')", stmt->span,
                           "a cross-domain audio read would need an explicit resample, not supported in v1");
                  return;
               }
               if ((int)(ctx.prog.declaredOutputs.size() + ctx.prog.declaredInputs.size()) >= 16)
               {
                  ctx.Fail("declared pin count exceeds the 16-pin-per-kernel ceiling (build step 12 v1 limit)", stmt->span);
                  return;
               }

               // Step 25 (OPEN-D): count 'audio'-typed declared inputs seen
               // so far (before this one is pushed) - this is this pin's
               // declared-audio-input ordinal, matching the order the node
               // side (FieldSampleNode.h/FieldSynthNode.h's AudioInputSlot(),
               // populated from mInputPins in the same declared order) wires
               // a real AudioCable and, each sample, a SampleRuntimeInput::
               // declaredIns[] entry.
               int audioOrdinal = 0;
               for (const auto& existing : ctx.prog.declaredInputs)
                  if (existing.typeName == "audio") audioOrdinal++;

               SampleDeclaredPin pin;
               pin.name = d->name;
               pin.typeName = d->typeName;
               pin.domainName = d->domainName;
               ctx.prog.declaredInputs.push_back(pin);

               if (d->typeName == "audio" && audioOrdinal < kSampleMaxDeclaredAudioInputs)
               {
                  // A declared 'audio' input is a real second (or third, ...)
                  // live audio-rate signal - bind it into scope for real,
                  // reading a per-sample value the caller supplies via
                  // SampleRuntimeInput::declaredIns[audioOrdinal], the same
                  // way `in` itself loads via LoadIn.
                  uint8_t dst = ctx.AllocReg(stmt->span);
                  ctx.Emit(SampleOp::LoadDeclaredIn, dst, (uint8_t)audioOrdinal, 0, 0, 0.0f, stmt->span);
                  scope[d->name] = dst;
               }
               // Else ('float'-typed, or a non-sample domain pin): collected
               // for save/load and cross-node identity purposes only, same
               // as build step 12 originally shipped - no live per-sample
               // source exists for it in v1. Deliberately NOT bound into
               // `scope`: referencing the name in an expression fails
               // loudly with "used before assignment" rather than silently
               // resolving to garbage (see CompileExpr's Ident case).
               return;
            }
            case AstKind::Assign:
            {
               auto* a = static_cast<AstAssign*>(stmt.get());

               if (a->lvalue->kind == AstKind::Index)
               {
                  auto* idx = static_cast<AstIndex*>(a->lvalue.get());
                  if (!idx->base || idx->base->kind != AstKind::Ident)
                  {
                     ctx.Fail("indexed assignment target must be a table identifier in the sample domain", stmt->span);
                     return;
                  }
                  const std::string& tblName = static_cast<AstIdent*>(idx->base.get())->name;
                  auto tit = tableScope.find(tblName);
                  if (tit == tableScope.end())
                  {
                     ctx.Fail("'" + tblName + "' is not a declared state table", idx->base->span);
                     return;
                  }

                  int tblIdx = tit->second;
                  uint8_t idxReg = CompileExpr(ctx, idx->index, scope, tableScope);
                  if (ctx.Failed()) return;
                  uint8_t rhs = CompileExpr(ctx, a->rvalue, scope, tableScope);
                  if (ctx.Failed()) return;

                  uint8_t valToStore = rhs;
                  if (a->op != "=")
                  {
                     uint8_t curVal = ctx.AllocReg(stmt->span);
                     ctx.Emit(SampleOp::LoadTable, curVal, (uint8_t)tblIdx, idxReg, 0, 0.0f, stmt->span);

                     SampleOp op;
                     if (a->op == "+=") op = SampleOp::Add;
                     else if (a->op == "-=") op = SampleOp::Sub;
                     else if (a->op == "*=") op = SampleOp::Mul;
                     else if (a->op == "/=") op = SampleOp::Div;
                     else
                     {
                        ctx.Fail("assignment operator '" + a->op + "' is not supported for tables", stmt->span);
                        return;
                     }
                     valToStore = ctx.AllocReg(stmt->span);
                     ctx.Emit(op, valToStore, curVal, rhs, 0, 0.0f, stmt->span);
                  }

                  // If inside an 'if' block, predicate the store branchlessly:
                  // StoreTable(tbl, idx, Select(activeCond, valToStore, curVal))
                  if (ctx.HasActiveCond())
                  {
                     uint8_t curVal = ctx.AllocReg(stmt->span);
                     ctx.Emit(SampleOp::LoadTable, curVal, (uint8_t)tblIdx, idxReg, 0, 0.0f, stmt->span);
                     uint8_t predVal = ctx.AllocReg(stmt->span);
                     ctx.Emit(SampleOp::Select, predVal, ctx.ActiveCond(), valToStore, curVal, 0.0f, stmt->span);
                     valToStore = predVal;
                  }

                  ctx.Emit(SampleOp::StoreTable, 0, (uint8_t)tblIdx, idxReg, valToStore, 0.0f, stmt->span);
                  return;
               }

               if (a->lvalue->kind != AstKind::Ident)
               {
                  ctx.Fail("assignment target must be a plain name in the sample domain in v1", stmt->span,
                           "v1 is scalar-only; swizzle/field assignment is not supported");
                  return;
               }
               const std::string& name = static_cast<AstIdent*>(a->lvalue.get())->name;
               if (tableScope.count(name))
               {
                  ctx.Fail("cannot assign directly to table '" + name + "'", stmt->span,
                           "assign to an indexed element: '" + name + "[idx] = val'");
                  return;
               }
               if (ctx.spectralHost)
               {
                  if (IsSpectralRefused(name))
                  {
                     FailSpectralRefused(ctx, name, stmt->span);
                     return;
                  }
                  if (name == "bin" || name == "bins" || name == "binhz" || name == "hop" || name == "sr")
                  {
                     ctx.Fail("cannot assign to '" + name + "' (reserved, read-only)", stmt->span);
                     return;
                  }
                  if (!ctx.specInputName.empty() && name == ctx.specInputName)
                  {
                     ctx.Fail("cannot assign to bin input '" + name + "'", stmt->span);
                     return;
                  }
                  if (name == "phase") ctx.prog.writesPhase = true;
                  if (name == "freq") ctx.prog.writesFreq = true;
               }
               else if (name == "in" || name == "sr" || name == "n" || name == "freq" || name == "gate" ||
                   name == "noteOn" || name == "notePitch" || name == "noteVel" ||
                   name == "noteNum" || name == "beat")
               {
                  ctx.Fail("cannot assign to '" + name + "' (reserved, read-only)", stmt->span);
                  return;
               }

               uint8_t rhs = CompileExpr(ctx, a->rvalue, scope, tableScope);
               if (ctx.Failed()) return;

               uint8_t finalReg;
               if (a->op == "=")
               {
                  finalReg = rhs;
               }
               else
               {
                  auto it = scope.find(name);
                  if (it == scope.end())
                  {
                     ctx.Fail("used before assignment: '" + name + "'", stmt->span);
                     return;
                  }
                  uint8_t prevReg = it->second;
                  SampleOp op;
                  if (a->op == "+=") op = SampleOp::Add;
                  else if (a->op == "-=") op = SampleOp::Sub;
                  else if (a->op == "*=") op = SampleOp::Mul;
                  else if (a->op == "/=") op = SampleOp::Div;
                  else
                  {
                     ctx.Fail("assignment operator '" + a->op + "' is not supported", stmt->span);
                     return;
                  }
                  finalReg = ctx.AllocReg(stmt->span);
                  ctx.Emit(op, finalReg, prevReg, rhs, 0, 0.0f, stmt->span);
               }
               scope[name] = finalReg;
               return;
            }
            case AstKind::If:
            {
               auto* ifs = static_cast<AstIf*>(stmt.get());
               uint8_t condReg = CompileExpr(ctx, ifs->cond, scope, tableScope);
               if (ctx.Failed()) return;

               Scope baseScope = scope;

               // Maintain active condition on condStack so side-effects like StoreTable
               // can be branchlessly predicated using Select.
               uint8_t thenCond = condReg;
               if (ctx.HasActiveCond())
               {
                  uint8_t combined = ctx.AllocReg(stmt->span);
                  ctx.Emit(SampleOp::LogAnd, combined, ctx.ActiveCond(), condReg, 0, 0.0f, stmt->span);
                  thenCond = combined;
               }

               ctx.condStack.push_back(thenCond);
               Scope thenScope = baseScope;
               CompileBodyNode(ctx, ifs->thenBlock, thenScope, tableScope);
               ctx.condStack.pop_back();
               if (ctx.Failed()) return;

               uint8_t elseCond = ctx.AllocReg(stmt->span);
               ctx.Emit(SampleOp::LogNot, elseCond, condReg, 0, 0, 0.0f, stmt->span);
               if (ctx.HasActiveCond())
               {
                  uint8_t combined = ctx.AllocReg(stmt->span);
                  ctx.Emit(SampleOp::LogAnd, combined, ctx.ActiveCond(), elseCond, 0, 0.0f, stmt->span);
                  elseCond = combined;
               }

               ctx.condStack.push_back(elseCond);
               Scope elseScope = baseScope;
               CompileBodyNode(ctx, ifs->elseBlock, elseScope, tableScope);
               ctx.condStack.pop_back();
               if (ctx.Failed()) return;

               // Only names that already existed before the if merge across
               // it (branchless Select) - a name first declared inside a
               // branch is local to that branch, matching ordinary lexical
               // scoping, and never reaches code after the if.
               for (auto& kv : baseScope)
               {
                  uint8_t thenReg = thenScope.count(kv.first) ? thenScope[kv.first] : kv.second;
                  uint8_t elseReg = elseScope.count(kv.first) ? elseScope[kv.first] : kv.second;
                  if (thenReg == elseReg)
                  {
                     scope[kv.first] = thenReg;
                     continue;
                  }
                  uint8_t dst = ctx.AllocReg(stmt->span);
                  ctx.Emit(SampleOp::Select, dst, condReg, thenReg, elseReg, 0.0f, stmt->span);
                  scope[kv.first] = dst;
               }
               return;
            }
            case AstKind::For:
            {
               auto* f = static_cast<AstFor*>(stmt.get());

               auto fail = [&]()
               {
                  ctx.Fail("for-loop bounds must be compile-time integer constants in the sample domain",
                           stmt->span, "e.g. 'for i = 0; i < 8; i += 1 { ... }'");
               };

               if (!f->init || f->init->kind != AstKind::Assign) { fail(); return; }
               auto* initA = static_cast<AstAssign*>(f->init.get());
               if (initA->op != "=" || initA->lvalue->kind != AstKind::Ident ||
                   initA->rvalue->kind != AstKind::Literal) { fail(); return; }
               const std::string loopVar = static_cast<AstIdent*>(initA->lvalue.get())->name;
               if (IsReservedFor(ctx, loopVar) || scope.count(loopVar) || tableScope.count(loopVar))
               {
                  ctx.Fail("'" + loopVar + "' cannot be used as a for-loop variable (reserved or already declared)",
                           stmt->span);
                  return;
               }
               double startVal = static_cast<AstLiteral*>(initA->rvalue.get())->numberValue;

               if (!f->cond || f->cond->kind != AstKind::Binary) { fail(); return; }
               auto* condB = static_cast<AstBinary*>(f->cond.get());
               bool inclusive;
               if (condB->op == "<") inclusive = false;
               else if (condB->op == "<=") inclusive = true;
               else { fail(); return; }
               if (condB->lhs->kind != AstKind::Ident || static_cast<AstIdent*>(condB->lhs.get())->name != loopVar ||
                   condB->rhs->kind != AstKind::Literal) { fail(); return; }
               double boundVal = static_cast<AstLiteral*>(condB->rhs.get())->numberValue;

               bool stepOk = false;
               if (f->step)
               {
                  if (f->step->kind == AstKind::Assign)
                  {
                     auto* stepA = static_cast<AstAssign*>(f->step.get());
                     if (stepA->lvalue->kind == AstKind::Ident &&
                         static_cast<AstIdent*>(stepA->lvalue.get())->name == loopVar)
                     {
                        if (stepA->op == "+=" && stepA->rvalue->kind == AstKind::Literal &&
                            static_cast<AstLiteral*>(stepA->rvalue.get())->numberValue == 1.0)
                           stepOk = true;
                        else if (stepA->op == "=" && stepA->rvalue->kind == AstKind::Binary)
                        {
                           auto* stepB = static_cast<AstBinary*>(stepA->rvalue.get());
                           if (stepB->op == "+" && stepB->lhs->kind == AstKind::Ident &&
                               static_cast<AstIdent*>(stepB->lhs.get())->name == loopVar &&
                               stepB->rhs->kind == AstKind::Literal &&
                               static_cast<AstLiteral*>(stepB->rhs.get())->numberValue == 1.0)
                              stepOk = true;
                        }
                     }
                  }
               }
               if (!stepOk) { fail(); return; }

               int start = (int)startVal;
               int bound = (int)boundVal;
               int tripCount = inclusive ? (bound - start + 1) : (bound - start);
               if (tripCount < 0) tripCount = 0;
               if (tripCount > kSampleMaxUnroll)
               {
                  ctx.Fail("for-loop trip count (" + std::to_string(tripCount) + ") exceeds the sample-domain unroll cap (" +
                           std::to_string(kSampleMaxUnroll) + ")", stmt->span);
                  return;
               }

               for (int k = start; k < start + tripCount; k++)
               {
                  uint8_t iterReg = EmitImm(ctx, (float)k, stmt->span);
                  scope[loopVar] = iterReg;
                  CompileBodyNode(ctx, f->body, scope, tableScope);
                  if (ctx.Failed()) return;
               }
               scope.erase(loopVar);
               return;
            }
            case AstKind::Call:
            {
               auto* call = static_cast<AstCall*>(stmt.get());
               if (ctx.spectralHost)
               {
                  ctx.Fail("'" + call->callee + "' is not available in a spectral kernel", stmt->span,
                           "a spectral kernel only assigns mag, phase, freq, state and locals");
                  return;
               }
               if (call->callee == "delay")
               {
                  CompileCall(ctx, *call, scope, tableScope);
                  return;
               }
               if (call->callee == "note")
               {
                  if (!ctx.notesHost)
                  {
                     ctx.Fail("note() needs a Field Notes node", stmt->span,
                              "only Field Notes can play notes; Field Synth/Effect read them with noteOn/noteNum");
                     return;
                  }
                  if (call->args.size() != 3)
                  {
                     ctx.Fail("'note' takes exactly 3 arguments (pitch, vel, len)", stmt->span);
                     return;
                  }
                  if (!ctx.HasActiveCond())
                  {
                     ctx.Fail("note() outside an if plays 48000 notes a second; guard it", stmt->span,
                              "e.g. if (tick(1/16) > 0.5) { note(...) }");
                     return;
                  }
                  uint8_t pitch = CompileExpr(ctx, call->args[0], scope, tableScope);
                  uint8_t vel = CompileExpr(ctx, call->args[1], scope, tableScope);
                  uint8_t len = CompileExpr(ctx, call->args[2], scope, tableScope);
                  if (ctx.Failed()) return;
                  ctx.Emit(SampleOp::EmitNote, len, ctx.ActiveCond(), pitch, vel, 0.0f, stmt->span);
                  ctx.prog.hasNoteEmit = true;
                  return;
               }
               if (call->callee != "reduce.rms")
               {
                  ctx.Fail("'" + call->callee + "' is not supported inside a sample-domain kernel in v1", stmt->span);
                  return;
               }
               if (ctx.prog.hasReduceRms)
               {
                  ctx.Fail("only one reduce.rms(...) is supported per sample-domain kernel in v1", stmt->span);
                  return;
               }
               if (call->args.size() != 3 || call->args[0]->kind != AstKind::Ident ||
                   static_cast<AstIdent*>(call->args[0].get())->name != "in" ||
                   call->args[1]->kind != AstKind::Literal || call->args[2]->kind != AstKind::Literal)
               {
                  ctx.Fail("reduce.rms in the sample domain requires the exact form reduce.rms(in, loHz, hiHz) with "
                           "compile-time constant loHz/hiHz", stmt->span);
                  return;
               }
               ctx.prog.hasReduceRms = true;
               ctx.prog.reduceLoHz = (float)static_cast<AstLiteral*>(call->args[1].get())->numberValue;
               ctx.prog.reduceHiHz = (float)static_cast<AstLiteral*>(call->args[2].get())->numberValue;
               return;
            }
            case AstKind::Block:
               CompileBlock(ctx, static_cast<AstBlock*>(stmt.get())->statements, scope, tableScope);
               return;
            default:
               ctx.Fail("statement kind is not supported inside a sample-domain kernel in v1", stmt->span,
                        "map/broadcast/resample/downsample are not available inside sample kernels yet");
               return;
         }
      }

      void CompileBlock(Ctx& ctx, const std::vector<AstNodePtr>& stmts, Scope& scope, TableScope& tableScope)
      {
         for (const auto& s : stmts)
         {
            if (ctx.Failed()) return;
            CompileStmt(ctx, s, scope, tableScope);
         }
      }
   }

   namespace
   {
   bool CompileRegisterProgram(const std::string& code,
                               const SampleProgram* previous,
                               SampleProgram& outProgram,
                               FieldError& outError,
                               bool notesHost,
                               bool spectralHost)
   {
      outProgram = SampleProgram{};
      outError.Clear();

      std::vector<Token> tokens;
      if (!Lex(code, tokens, outError))
         return false;

      AstNodePtr astProgram;
      if (!ParseProgram(tokens, astProgram, outError))
         return false;

      if (!astProgram || astProgram->kind != AstKind::Program)
      {
         outError.message = "internal error: expected a Program AST node";
         return false;
      }

      Ctx ctx { outProgram, outError };
      ctx.notesHost = notesHost;
      ctx.spectralHost = spectralHost;
      Scope scope;
      TableScope tableScope;

      if (spectralHost)
      {
         // mag/phase/freq behave like locals seeded with this bin's
         // analysis values; their registers at program end are the output.
         ctx.binReg = ctx.AllocReg(SourceSpan{});
         ctx.Emit(SampleOp::LoadBin, ctx.binReg, 0, 0, 0, 0.0f, SourceSpan{});
         const char* names[3] = { "mag", "phase", "freq" };
         const uint8_t arrays[3] = { kBinArrayMag, kBinArrayPhase, kBinArrayFreq };
         for (int i = 0; i < 3; i++)
         {
            uint8_t r = ctx.AllocReg(SourceSpan{});
            ctx.Emit(SampleOp::BinAt, r, arrays[i], ctx.binReg, 0, 0.0f, SourceSpan{});
            scope[names[i]] = r;
         }
      }
      else
      {
         // 'out' behaves like an ordinary local, seeded to silence so a kernel
         // that never assigns it is a valid (if useless) always-silent program
         // rather than a compile error.
         scope["out"] = EmitImm(ctx, 0.0f, SourceSpan{});
      }

      CompileBlock(ctx, static_cast<AstProgram*>(astProgram.get())->statements, scope, tableScope);
      if (ctx.Failed())
      {
         outProgram = SampleProgram{};
         return false;
      }

      if (spectralHost)
      {
         outProgram.spectral = true;
         outProgram.outReg = -1;
         outProgram.magOutReg = (int)scope["mag"];
         outProgram.phaseOutReg = (int)scope["phase"];
         outProgram.freqOutReg = (int)scope["freq"];
      }
      else
         outProgram.outReg = (int)scope["out"];
      // Field Notes publishes a value the way the other Field nodes do (Field Patcher §13 #4): whatever `publish`
      // holds after the sample's run. Other sample hosts keep their own outputs.
      if (notesHost)
      {
         auto pub = scope.find("publish");
         if (pub != scope.end())
            outProgram.publishReg = (int)pub->second;
      }

      // Emit the final state write-back, once per declared cell, using
      // whatever register that cell's name is bound to at the very end of
      // the program (its value after every assignment/branch this sample).
      for (int i = 0; i < (int)outProgram.state.size(); i++)
      {
         const std::string& name = outProgram.state[i].name;
         auto it = scope.find(name);
         uint8_t finalReg = (it != scope.end()) ? it->second : 0;
         ctx.Emit(SampleOp::StoreState, 0, (uint8_t)i, finalReg, 0, 0.0f, SourceSpan{});
      }
      if (ctx.Failed())
      {
         outProgram = SampleProgram{};
         return false;
      }

      // Dense mailbox ids: recomputed fresh every successful compile, never
      // persisted (see SampleParamSlot's comment / ParamTable's separate
      // stable `id` column, which this does not touch).
      for (int i = 0; i < (int)outProgram.params.size(); i++)
         outProgram.params[i].mailboxId = i;

      // (name,type) state transplant resolution against the previous
      // program, on the main thread, once - never string-compared on the
      // audio thread.
      if (previous)
      {
         for (auto& cell : outProgram.state)
         {
            cell.transplantFromIndex = -1;
            for (int j = 0; j < (int)previous->state.size(); j++)
            {
               if (previous->state[j].name == cell.name && previous->state[j].typeName == cell.typeName)
               {
                  cell.transplantFromIndex = j;
                  break;
               }
            }
         }

         // Step 19: Delay line transplant resolution. If delay line lengths match at
         // the same AST call site index, reuse the existing buffer offset and cursor.
         for (int i = 0; i < (int)outProgram.delays.size(); i++)
         {
            auto& dl = outProgram.delays[i];
            dl.transplantFromOffset = -1;
            dl.transplantFromLength = 0;
            dl.transplantFromCursor = -1;
            if (i < (int)previous->delays.size())
            {
               const auto& prevDl = previous->delays[i];
               if (prevDl.length == dl.length)
               {
                  dl.transplantFromOffset = prevDl.bufferOffset;
                  dl.transplantFromLength = prevDl.length;
                  dl.transplantFromCursor = prevDl.cursorIndex;
               }
            }
         }

         // Step 24: Table transplant resolution. If table name and length match,
         // reuse existing buffer offset to preserve table data across recompile.
         for (auto& tbl : outProgram.tables)
         {
            tbl.transplantFromOffset = -1;
            tbl.transplantFromLength = 0;
            for (const auto& prevTbl : previous->tables)
            {
               if (prevTbl.name == tbl.name && prevTbl.length == tbl.length)
               {
                  tbl.transplantFromOffset = prevTbl.bufferOffset;
                  tbl.transplantFromLength = prevTbl.length;
                  break;
               }
            }
         }
      }

      // Main-thread straight-line register bytecode optimizer:
      // constant folding, algebraic identities, copy propagation, pure-op CSE,
      // and backward dead-code elimination. Zero audio-thread cost.
      {
         auto writesDst = [](SampleOp op) -> bool {
            return op != SampleOp::Nop && op != SampleOp::StoreState && op != SampleOp::StoreTable && op != SampleOp::EmitNote;
         };
         auto hasSideEffect = [](SampleOp op) -> bool {
            switch (op)
            {
               case SampleOp::StoreState:
               case SampleOp::Delay:
               case SampleOp::StoreTable:
               case SampleOp::EmitNote:
               case SampleOp::Rand:
               case SampleOp::SvfLp:
               case SampleOp::SvfHp:
               case SampleOp::SvfBp:
               case SampleOp::OnePole:
               case SampleOp::DcBlock:
               case SampleOp::AdaaTanh:
               case SampleOp::Allpass:
                  return true;
               default:
                  return false;
            }
         };
         auto isPureCse = [](SampleOp op) -> bool {
            switch (op)
            {
               case SampleOp::LoadImm:
               case SampleOp::LoadIn:
               case SampleOp::LoadSr:
               case SampleOp::LoadN:
               case SampleOp::LoadFreq:
               case SampleOp::LoadGate:
               case SampleOp::LoadNoteOn:
               case SampleOp::LoadNotePitch:
               case SampleOp::LoadNoteVel:
               case SampleOp::LoadNoteNum:
               case SampleOp::LoadBeat:
               case SampleOp::LoadDeclaredIn:
               case SampleOp::LoadParam:
               case SampleOp::LoadState:
               case SampleOp::LoadBin:
               case SampleOp::LoadBins:
               case SampleOp::LoadBinHz:
               case SampleOp::LoadHop:
               case SampleOp::Add:
               case SampleOp::Sub:
               case SampleOp::Mul:
               case SampleOp::Div:
               case SampleOp::Mod:
               case SampleOp::Pow:
               case SampleOp::Neg:
               case SampleOp::Lt:
               case SampleOp::Le:
               case SampleOp::Gt:
               case SampleOp::Ge:
               case SampleOp::Eq:
               case SampleOp::Ne:
               case SampleOp::LogAnd:
               case SampleOp::LogOr:
               case SampleOp::LogNot:
               case SampleOp::Select:
               case SampleOp::Sin:
               case SampleOp::Cos:
               case SampleOp::Tan:
               case SampleOp::Tanh:
               case SampleOp::Sqrt:
               case SampleOp::Abs:
               case SampleOp::Floor:
               case SampleOp::Ceil:
               case SampleOp::Fract:
               case SampleOp::Exp:
               case SampleOp::Log:
               case SampleOp::Min:
               case SampleOp::Max:
               case SampleOp::Clamp:
               case SampleOp::PhaseShape:
               case SampleOp::BlepSaw:
               case SampleOp::BlepPulse:
                  return true;
               default:
                  return false;
            }
         };
         // (These say which of a, b, c hold a register; for some ops a is an index. A new SampleOp that
         // reads a register must be listed, or the dead-code pass throws its input away.)
         auto usesRegA = [](SampleOp op) -> bool {
            switch (op)
            {
               case SampleOp::Tick: case SampleOp::Deg: case SampleOp::EmitNote: case SampleOp::Move:
               case SampleOp::Add: case SampleOp::Sub: case SampleOp::Mul: case SampleOp::Div:
               case SampleOp::Mod: case SampleOp::Pow: case SampleOp::Neg:
               case SampleOp::Lt: case SampleOp::Le: case SampleOp::Gt: case SampleOp::Ge:
               case SampleOp::Eq: case SampleOp::Ne: case SampleOp::LogAnd: case SampleOp::LogOr:
               case SampleOp::LogNot: case SampleOp::Select:
               case SampleOp::Sin: case SampleOp::Cos: case SampleOp::Tan: case SampleOp::Tanh:
               case SampleOp::Sqrt: case SampleOp::Abs: case SampleOp::Floor: case SampleOp::Ceil:
               case SampleOp::Fract: case SampleOp::Exp: case SampleOp::Log:
               case SampleOp::Min: case SampleOp::Max: case SampleOp::Clamp:
               case SampleOp::PhaseShape: case SampleOp::BlepSaw: case SampleOp::BlepPulse:
               case SampleOp::SvfLp: case SampleOp::SvfHp: case SampleOp::SvfBp:
               case SampleOp::OnePole: case SampleOp::DcBlock: case SampleOp::AdaaTanh:
               case SampleOp::Round: case SampleOp::Sign: case SampleOp::Step: case SampleOp::Atan2: case SampleOp::SmoothStep:
               case SampleOp::Allpass:
                  return true;
               default:
                  return false;
            }
         };
         auto usesRegB = [](SampleOp op) -> bool {
            switch (op)
            {
               case SampleOp::StoreState: case SampleOp::Delay: case SampleOp::LoadTable:
               case SampleOp::StoreTable: case SampleOp::EmitNote:
               case SampleOp::Add: case SampleOp::Sub: case SampleOp::Mul: case SampleOp::Div:
               case SampleOp::Mod: case SampleOp::Pow:
               case SampleOp::Lt: case SampleOp::Le: case SampleOp::Gt: case SampleOp::Ge:
               case SampleOp::Eq: case SampleOp::Ne: case SampleOp::LogAnd: case SampleOp::LogOr:
               case SampleOp::Select: case SampleOp::Min: case SampleOp::Max: case SampleOp::Clamp:
               case SampleOp::PhaseShape: case SampleOp::BlepSaw: case SampleOp::BlepPulse:
               case SampleOp::SvfLp: case SampleOp::SvfHp: case SampleOp::SvfBp:
               case SampleOp::OnePole: case SampleOp::Allpass:
               case SampleOp::Step: case SampleOp::Atan2: case SampleOp::SmoothStep: case SampleOp::BinAt:
                  return true;
               default:
                  return false;
            }
         };
         auto usesRegC = [](SampleOp op) -> bool {
            switch (op)
            {
               case SampleOp::StoreTable: case SampleOp::EmitNote: case SampleOp::Select:
               case SampleOp::Clamp: case SampleOp::BlepPulse:
               case SampleOp::SvfLp: case SampleOp::SvfHp: case SampleOp::SvfBp:
               case SampleOp::Allpass: case SampleOp::SmoothStep:
                  return true;
               default:
                  return false;
            }
         };

         // Only run copy-prop/CSE when every register is single-assignment (standard for BackendRegister).
         bool isSsa = true;
         uint8_t writeCount[kSampleMaxRegs] = {};
         for (const SampleInstr& ins : outProgram.code)
         {
            if (writesDst(ins.op))
            {
               if (++writeCount[ins.dst] > 1) { isSsa = false; break; }
            }
         }
         // Spectral pre-populated registers (0..2 = mag/phase/freq) are read before written.
         if (spectralHost)
         {
            for (int r = 0; r < 3; r++)
               if (writeCount[r] > 0) isSsa = false;
         }

         if (isSsa && !outProgram.code.empty())
         {
            uint8_t alias[kSampleMaxRegs];
            bool isConst[kSampleMaxRegs] = {};
            float constVal[kSampleMaxRegs] = {};
            for (int r = 0; r < kSampleMaxRegs; r++) alias[r] = (uint8_t)r;

            struct CseKey
            {
               uint8_t op, a, b, c;
               uint32_t immBits;
               bool operator==(const CseKey& o) const {
                  return op == o.op && a == o.a && b == o.b && c == o.c && immBits == o.immBits;
               }
            };
            struct CseHash
            {
               size_t operator()(const CseKey& k) const {
                  uint64_t h = ((uint64_t)k.op << 24) | ((uint64_t)k.a << 16) | ((uint64_t)k.b << 8) | k.c;
                  h = (h << 32) | k.immBits;
                  h ^= h >> 30; h *= 0xbf58476d1ce4e5b9ull; h ^= h >> 27;
                  return (size_t)h;
               }
            };
            std::unordered_map<CseKey, uint8_t, CseHash> cse;
            cse.reserve(outProgram.code.size() * 2);

            auto floatBits = [](float f) -> uint32_t {
               uint32_t b = 0;
               std::memcpy(&b, &f, sizeof(b));
               return b;
            };

            for (SampleInstr& ins : outProgram.code)
            {
               if (usesRegA(ins.op)) ins.a = alias[ins.a];
               if (usesRegB(ins.op)) ins.b = alias[ins.b];
               if (usesRegC(ins.op)) ins.c = alias[ins.c];
               if (ins.op == SampleOp::EmitNote) ins.dst = alias[ins.dst];

               // 1. Copy propagation on Move
               if (ins.op == SampleOp::Move)
               {
                  alias[ins.dst] = ins.a;
                  isConst[ins.dst] = isConst[ins.a];
                  constVal[ins.dst] = constVal[ins.a];
                  ins.op = SampleOp::Nop;
                  continue;
               }

               // 2. Algebraic identities
               if (ins.op == SampleOp::Add)
               {
                  if (isConst[ins.b] && constVal[ins.b] == 0.0f) { alias[ins.dst] = ins.a; isConst[ins.dst] = isConst[ins.a]; constVal[ins.dst] = constVal[ins.a]; ins.op = SampleOp::Nop; continue; }
                  if (isConst[ins.a] && constVal[ins.a] == 0.0f) { alias[ins.dst] = ins.b; isConst[ins.dst] = isConst[ins.b]; constVal[ins.dst] = constVal[ins.b]; ins.op = SampleOp::Nop; continue; }
               }
               else if (ins.op == SampleOp::Sub)
               {
                  if (isConst[ins.b] && constVal[ins.b] == 0.0f) { alias[ins.dst] = ins.a; isConst[ins.dst] = isConst[ins.a]; constVal[ins.dst] = constVal[ins.a]; ins.op = SampleOp::Nop; continue; }
               }
               else if (ins.op == SampleOp::Mul)
               {
                  if (isConst[ins.b] && constVal[ins.b] == 1.0f) { alias[ins.dst] = ins.a; isConst[ins.dst] = isConst[ins.a]; constVal[ins.dst] = constVal[ins.a]; ins.op = SampleOp::Nop; continue; }
                  if (isConst[ins.a] && constVal[ins.a] == 1.0f) { alias[ins.dst] = ins.b; isConst[ins.dst] = isConst[ins.b]; constVal[ins.dst] = constVal[ins.b]; ins.op = SampleOp::Nop; continue; }
               }
               else if (ins.op == SampleOp::Div)
               {
                  if (isConst[ins.b] && constVal[ins.b] == 1.0f) { alias[ins.dst] = ins.a; isConst[ins.dst] = isConst[ins.a]; constVal[ins.dst] = constVal[ins.a]; ins.op = SampleOp::Nop; continue; }
               }

               // 3. Constant folding on pure ops
               bool folded = false;
               float fv = 0.0f;
               if (ins.op == SampleOp::LoadImm)
               {
                  isConst[ins.dst] = true;
                  constVal[ins.dst] = ins.imm;
               }
               else if (usesRegA(ins.op) && isConst[ins.a] && !usesRegB(ins.op) && !usesRegC(ins.op))
               {
                  const float a = constVal[ins.a];
                  switch (ins.op)
                  {
                     case SampleOp::Neg: fv = -a; folded = true; break;
                     case SampleOp::LogNot: fv = (a == 0.0f) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::Sin: fv = sinf(a); folded = true; break;
                     case SampleOp::Cos: fv = cosf(a); folded = true; break;
                     case SampleOp::Tan: fv = tanf(a); folded = true; break;
                     case SampleOp::Tanh: fv = tanhf(a); folded = true; break;
                     case SampleOp::Sqrt: fv = sqrtf(a > 0.0f ? a : 0.0f); folded = true; break;
                     case SampleOp::Abs: fv = fabsf(a); folded = true; break;
                     case SampleOp::Floor: fv = floorf(a); folded = true; break;
                     case SampleOp::Ceil: fv = ceilf(a); folded = true; break;
                     case SampleOp::Fract: fv = a - floorf(a); folded = true; break;
                     case SampleOp::Exp: fv = Rule::Exp(a); folded = true; break;
                     case SampleOp::Log: fv = Rule::Log(a); folded = true; break;
                     default: break;
                  }
               }
               else if (usesRegA(ins.op) && usesRegB(ins.op) && !usesRegC(ins.op) && isConst[ins.a] && isConst[ins.b])
               {
                  const float a = constVal[ins.a], b = constVal[ins.b];
                  switch (ins.op)
                  {
                     case SampleOp::Add: fv = a + b; folded = true; break;
                     case SampleOp::Sub: fv = a - b; folded = true; break;
                     case SampleOp::Mul: fv = a * b; folded = true; break;
                     case SampleOp::Div: fv = (b != 0.0f) ? a / b : 0.0f; folded = true; break;
                     case SampleOp::Mod: fv = (b != 0.0f) ? fmodf(a, b) : 0.0f; folded = true; break;
                     case SampleOp::Pow: fv = Rule::Pow(a, b); folded = true; break;
                     case SampleOp::Min: fv = fminf(a, b); folded = true; break;
                     case SampleOp::Max: fv = fmaxf(a, b); folded = true; break;
                     case SampleOp::Lt: fv = (a < b) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::Le: fv = (a <= b) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::Gt: fv = (a > b) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::Ge: fv = (a >= b) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::Eq: fv = (a == b) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::Ne: fv = (a != b) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::LogAnd: fv = (a != 0.0f && b != 0.0f) ? 1.0f : 0.0f; folded = true; break;
                     case SampleOp::LogOr: fv = (a != 0.0f || b != 0.0f) ? 1.0f : 0.0f; folded = true; break;
                     default: break;
                  }
               }
               else if (ins.op == SampleOp::Select && isConst[ins.a])
               {
                  const uint8_t chosen = (constVal[ins.a] != 0.0f) ? ins.b : ins.c;
                  alias[ins.dst] = chosen;
                  isConst[ins.dst] = isConst[chosen];
                  constVal[ins.dst] = constVal[chosen];
                  ins.op = SampleOp::Nop;
                  continue;
               }
               else if (ins.op == SampleOp::Clamp && isConst[ins.a] && isConst[ins.b] && isConst[ins.c])
               {
                  fv = fminf(fmaxf(constVal[ins.a], constVal[ins.b]), constVal[ins.c]);
                  folded = true;
               }

               if (folded && std::isfinite(fv))
               {
                  ins.op = SampleOp::LoadImm;
                  ins.a = ins.b = ins.c = 0;
                  ins.imm = fv;
                  isConst[ins.dst] = true;
                  constVal[ins.dst] = fv;
               }

               // 4. Common Subexpression Elimination (CSE / GVN) for pure ops
               if (isPureCse(ins.op))
               {
                  uint8_t ka = ins.a, kb = ins.b;
                  if ((ins.op == SampleOp::Add || ins.op == SampleOp::Mul || ins.op == SampleOp::Min ||
                       ins.op == SampleOp::Max || ins.op == SampleOp::Eq || ins.op == SampleOp::Ne) && ka > kb)
                     std::swap(ka, kb);
                  const CseKey key { (uint8_t)ins.op, ka, kb, ins.c, floatBits(ins.imm) };
                  auto it = cse.find(key);
                  if (it != cse.end())
                  {
                     alias[ins.dst] = it->second;
                     isConst[ins.dst] = isConst[it->second];
                     constVal[ins.dst] = constVal[it->second];
                     ins.op = SampleOp::Nop;
                     continue;
                  }
                  cse.emplace(key, ins.dst);
               }
            }

            // Remap output registers through copy/CSE aliases
            auto remapOut = [&](int& reg) {
               if (reg >= 0 && reg < kSampleMaxRegs) reg = (int)alias[reg];
            };
            remapOut(outProgram.outReg);
            remapOut(outProgram.magOutReg);
            remapOut(outProgram.phaseOutReg);
            remapOut(outProgram.freqOutReg);
            remapOut(outProgram.publishReg);

            // 5. Backward Dead Code Elimination (DCE)
            bool live[kSampleMaxRegs] = {};
            auto markLive = [&](int reg) {
               if (reg >= 0 && reg < kSampleMaxRegs) live[reg] = true;
            };
            markLive(outProgram.outReg);
            markLive(outProgram.magOutReg);
            markLive(outProgram.phaseOutReg);
            markLive(outProgram.freqOutReg);
            markLive(outProgram.publishReg);

            std::vector<uint8_t> keep(outProgram.code.size(), 0);
            for (int i = (int)outProgram.code.size() - 1; i >= 0; --i)
            {
               const SampleInstr& ins = outProgram.code[(size_t)i];
               if (ins.op == SampleOp::Nop)
                  continue;
               const bool needed = hasSideEffect(ins.op) || (writesDst(ins.op) && live[ins.dst]);
               if (!needed)
                  continue;
               keep[(size_t)i] = 1;
               if (usesRegA(ins.op)) live[ins.a] = true;
               if (usesRegB(ins.op)) live[ins.b] = true;
               if (usesRegC(ins.op)) live[ins.c] = true;
               if (ins.op == SampleOp::EmitNote) live[ins.dst] = true;
            }

            std::vector<SampleInstr> compacted;
            compacted.reserve(outProgram.code.size());
            for (size_t i = 0; i < outProgram.code.size(); i++)
               if (keep[i]) compacted.push_back(outProgram.code[i]);
            outProgram.code.swap(compacted);
         }
      }

      outProgram.valid = true;
      return true;
   }
   } // namespace

   bool CompileSampleProgram(const std::string& code,
                              const SampleProgram* previous,
                              SampleProgram& outProgram,
                              FieldError& outError,
                              bool notesHost)
   {
      return CompileRegisterProgram(code, previous, outProgram, outError, notesHost, false);
   }

   bool CompileSpectralProgram(const std::string& code,
                                const SampleProgram* previous,
                                SampleProgram& outProgram,
                                FieldError& outError)
   {
      return CompileRegisterProgram(code, previous, outProgram, outError, false, true);
   }
}
