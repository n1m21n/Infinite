// Field kernel text: the whole compile pipeline every Field node runs on a
// keystroke (Lex -> Parse -> IR -> backend), then a short run of the compiled
// sample program on the real register VM with node-sized buffers. Byte 0 picks
// the host:
//   0 pixel     LowerPixelProgramToIR + EmitGlsl
//   1 element   LowerElementProgramToIR + EmitElementBytecode
//   2 sample    CompileSampleProgram, recompiled with itself as `previous`
//               (the state-transplant path an edit takes), then 256 samples run
//   3 notes     the same with notesHost (Field Notes; note() allowed)
//   4 spectral  CompileSpectralProgram, then one 64-bin frame run
// A compile error is the expected answer for most inputs; the hunt is for
// crashes, UB, hangs and out-of-range register / buffer indexes the compiler
// emitted, which ASan sees as an overflow of the fixed arrays below.
#include "field/BackendRegister.h"
#include "field/ElementBackend.h"
#include "field/FieldIR.h"
#include "field/FieldLex.h"
#include "field/FieldParse.h"
#include "field/GlslBackend.h"
#include "field/SampleRuntime.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ExprGlobals
{
   struct Global { std::string name; std::string expr; float value = 0; std::string error; };
   std::vector<Global>& All() { static std::vector<Global> g; return g; }
}

namespace
{
   // Heap, not static, and exactly the node's sizes, so an index past the end
   // is an ASan report rather than a silent write into a neighbour.
   struct Buffers
   {
      std::vector<float> regs = std::vector<float>(Field::kSampleMaxRegs);
      std::vector<float> stateCur = std::vector<float>(Field::kSampleMaxStateCells);
      std::vector<float> stateNext = std::vector<float>(Field::kSampleMaxStateCells);
      std::vector<float> params = std::vector<float>(Field::kSampleMaxParams);
      std::vector<float> ins = std::vector<float>(Field::kSampleMaxDeclaredAudioInputs);
      std::vector<float> delay = std::vector<float>(Field::kSampleMaxDelayCells);
      std::vector<int> cursors = std::vector<int>(Field::kSampleMaxDelayLines);
      std::vector<float> table = std::vector<float>(Field::kSampleMaxTableCells);
   };

   void Prime(const Field::SampleProgram& p, Buffers& b)
   {
      for (size_t i = 0; i < p.state.size() && i < b.stateCur.size(); i++)
         b.stateCur[i] = p.state[i].initialValue;
      for (size_t i = 0; i < p.params.size() && i < b.params.size(); i++)
         b.params[i] = p.params[i].defaultValue;
      for (const auto& t : p.tables)
         for (int k = 0; k < t.length && t.bufferOffset + k < (int)b.table.size(); k++)
            b.table[t.bufferOffset + k] = t.initialValue;
   }

   Field::SampleRuntimeInput Input(Buffers& b)
   {
      Field::SampleRuntimeInput in;
      in.sr = 48000.0f;
      in.declaredIns = b.ins.data();
      in.paramVals = b.params.data();
      in.stateCur = b.stateCur.data();
      in.stateNext = b.stateNext.data();
      in.delayBuf = b.delay.data();
      in.delayCursors = b.cursors.data();
      in.tableBuf = b.table.data();
      return in;
   }

   void RunSample(const Field::SampleProgram& p, bool notes)
   {
      if (!p.valid || p.numRegs > Field::kSampleMaxRegs)
         return;
      Buffers b;
      Prime(p, b);
      Field::NoteEmitSink sink;
      uint32_t rng = 0x9e3779b9u;
      Field::SampleRuntimeInput in = Input(b);
      in.rng = &rng;
      in.emit = notes ? &sink : nullptr;
      for (int i = 0; i < 256; i++)
      {
         in.in = (float)((i * 37) % 200 - 100) / 100.0f;
         in.n = (float)i;
         in.freq = 220.0f;
         in.gate = i < 128 ? 1.0f : 0.0f;
         in.noteOn = i == 0 ? 1.0f : 0.0f;
         in.notePitch = 220.0f;
         in.noteVel = 0.8f;
         in.noteNum = 57.0f;
         in.beatPrev = in.beat;
         in.beat = i / 24000.0;
         Field::RunSampleProgram(p, in, b.regs.data());
         sink.count = 0; // the node drains its sink after every run
         std::memcpy(b.stateCur.data(), b.stateNext.data(), b.stateCur.size() * sizeof(float));
      }
   }

   void RunSpectral(const Field::SampleProgram& p)
   {
      if (!p.valid || p.numRegs > Field::kSampleMaxRegs)
         return;
      const int bins = 64;
      const int stride = (int)p.state.size();
      std::vector<float> mag(bins), phase(bins), freq(bins), bank((size_t)bins * (stride > 0 ? stride : 1));
      for (int k = 0; k < bins; k++)
      {
         mag[k] = 1.0f / (1 + k);
         phase[k] = 0.1f * k;
         freq[k] = 375.0f * k;
      }
      Field::SpectralBinInput sp;
      sp.mag = mag.data();
      sp.phase = phase.data();
      sp.freq = freq.data();
      sp.bmag = mag.data();
      sp.bphase = phase.data();
      sp.bfreq = freq.data();
      sp.statePrevBank = bank.data();
      sp.stateStride = stride;
      sp.bins = bins;
      sp.binhz = 375.0f;
      sp.hop = 256.0f;
      Buffers b;
      Prime(p, b);
      Field::SampleRuntimeInput in = Input(b);
      in.spec = &sp;
      for (int k = 0; k < bins; k++)
      {
         in.bin = k;
         Field::RunSampleProgram(p, in, b.regs.data());
      }
   }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
   if (size < 1 || size > (1u << 14))
      return 0;
   const int host = data[0] % 5;
   const std::string code((const char*)data + 1, size - 1);
   Field::FieldError err;

   if (host == 2 || host == 3)
   {
      Field::SampleProgram first, second;
      if (!Field::CompileSampleProgram(code, nullptr, first, err, host == 3))
         return 0;
      Field::CompileSampleProgram(code, &first, second, err, host == 3);
      RunSample(first, host == 3);
      RunSample(second, host == 3);
      return 0;
   }
   if (host == 4)
   {
      Field::SampleProgram prog;
      if (Field::CompileSpectralProgram(code, nullptr, prog, err))
         RunSpectral(prog);
      return 0;
   }

   std::vector<Field::Token> tokens;
   if (!Field::Lex(code, tokens, err))
      return 0;
   Field::AstNodePtr ast;
   if (!Field::ParseProgram(tokens, ast, err))
      return 0;
   if (host == 0)
   {
      Field::PixelIRProgram ir;
      if (Field::LowerPixelProgramToIR(ast, ir, err))
         Field::EmitGlsl(ir);
      return 0;
   }
   Field::ElementIRProgram ir;
   if (Field::LowerElementProgramToIR(ast, ir, err))
   {
      Field::ElementProgram prog;
      Field::EmitElementBytecode(ir, prog, err);
   }
   return 0;
}
