#pragma once

#include "ElementStore.h"
#include "FieldBytecode.h"
#include "FieldError.h"
#include "FieldIR.h"
#include "FieldVM.h"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Field
{
   enum class ElemOpcode
   {
      OpLoadConst,
      OpLoadVar,
      OpAdd,
      OpSub,
      OpMul,
      OpDiv,
      OpMod,
      OpPow,
      OpLess,
      OpLessEqual,
      OpGreater,
      OpGreaterEqual,
      OpEqual,
      OpNotEqual,
      OpLogicalAnd,
      OpLogicalOr,
      OpNeg,
      OpNot,
      OpCallBuiltin,
      OpSwizzle,
      OpVecCtor,

      // Element-specific opcodes
      OpLoadP,
      OpStoreP,
      OpStorePComp,

      OpLoadN,
      OpStoreN,
      OpStoreNComp,

      OpLoadUv,
      OpStoreUv,
      OpStoreUvComp,

      OpLoadCd,
      OpStoreCd,
      OpStoreCdComp,

      OpLoadIndex,
      OpLoadCount,

      // Build step 23 (OPEN-B): `X.at(k)`. stringData names the base - a mesh
      // built-in ("P", "N", "uv", "Cd"), a user attrib, or an element state
      // cell - src1 holds the index register. Reads the cook's input snapshot,
      // never the live lane, so the element loop stays order-independent.
      OpLoadNeighbour,

      OpLoadAttrib,
      OpStoreAttrib,
      OpStoreAttribComp,

      OpLoadState,
      OpStoreState,
      OpStoreStateComp,

      OpReduceElementAttrib,

      OpLoadFrameVar, // reads variable computed in prologue
      OpStoreFrameVar,

      OpJumpIfFalse,
      OpJump,
      OpReturn
   };

   enum class ElemBuiltin : uint8_t
   {
      None = 0,
      Sin,
      Cos,
      Tan,
      Tanh,
      Abs,
      Floor,
      Ceil,
      Round,
      Sign,
      Exp,
      Sqrt,
      Log,
      Min,
      Max,
      Pow,
      Mod,
      Step,
      Fract,
      Fmod,
      Atan2,
      Clamp,
      Lerp,
      Smoothstep,
      If,
      Length,
      Normalize,
      Distance,
      Dot,
      Cross,
      Rand,
      Sh,
      Noise3,
      Noise4,
      Fbm,
      Voronoi3,
      Wave,
      Brick,
      Checker,
      Gradient,
      White,
      PhaseBend,
      PhasePinch,
      PhaseMirror,
      PhaseSkew,
      PhaseFormant
   };

   enum class ElemCompoundOp : uint8_t
   {
      Assign = 0,
      Add,
      Sub,
      Mul,
      Div
   };

   struct ElemInstruction
   {
      ElemOpcode op = ElemOpcode::OpReturn;
      ElemBuiltin builtin = ElemBuiltin::None;
      ElemCompoundOp compoundOp = ElemCompoundOp::Assign;
      int dst = 0;
      int src1 = 0;
      int src2 = 0;
      int src3 = 0;
      int lanes = 1;
      int src1Lanes = 1;
      int src2Lanes = 1;
      uint8_t swizzleIndices[4] = { 0, 1, 2, 3 };
      int swizzleCount = 0;
      std::string stringData;
      std::string stringData2;
      std::vector<int> argRegs;
      std::vector<int> argLanes;
      int jumpTarget = -1;
   };

   struct ElementCompiledCode
   {
      std::vector<ElemInstruction> code;
      std::vector<ConstantVector> constants;
      int numRegisters = 0;
   };

   class ElementProgram
   {
   public:
      ElementCompiledCode prologue;
      ElementCompiledCode loop;
      // Bugfix (reduce-local-variable-storage): frame-domain code that reads
      // this cook's just-finished element loop output (a reduce() over a
      // plain per-element local). Runs once, after `loop`, never before it -
      // see ElementVM::Execute and ElementIRProgram::postLoop.
      ElementCompiledCode postLoop;
      MeshWriteMask writeMask;
      std::vector<std::pair<std::string, DataType>> declaredAttribs;
      std::vector<DeclaredParam> declaredParams;
      std::vector<DeclaredState> declaredStates;
      bool isTimeDependent = false;

      // Build step 23: the bases this kernel reads with `.at()`, and how many
      // lanes each needs. Only these are snapshotted before the element loop -
      // a kernel with no neighbour read pays nothing.
      std::vector<std::pair<std::string, int>> neighbourBases;

      // Verification / profiling counters (§5.8)
      mutable uint64_t prologueEvalCount = 0;
      mutable uint64_t elementEvalCount = 0;

      const MeshWriteMask& WriteMask() const { return writeMask; }
      void ResetCounters() const { prologueEvalCount = 0; elementEvalCount = 0; }
   };

   bool EmitElementBytecode(const ElementIRProgram& ir, ElementProgram& outProgram, FieldError& outError);

   // What the element-domain opcodes need in order to touch an element. The frame
   // prologue runs with inElementLoop == false and null lane pointers, so a genuinely
   // element-only opcode reaching it is reported rather than silently ignored.
   // What one OpLoad* instruction in the element loop resolved to. The name lookups (state
   // cell, element attribute, frame variable, environment) are the same for every element, so
   // the first element resolves them and the rest read through the saved pointers. Valid for
   // one Execute only: the pointers belong to that cook's store and state.
   struct ElementLoadBind
   {
      enum Kind : unsigned char
      {
         Unresolved = 0,
         ElementCell,
         FrameCell,
         Attrib,
         FrameVar,
         EnvScalar,
         StoreElementCell,
         StoreFrameCell,
         StoreAttrib,
         StoreNone,
         NeighbourSnap
      };
      Kind kind = Unresolved;
      int lanes = 0;
      const std::vector<float>* lane[4] = { nullptr, nullptr, nullptr, nullptr }; // ElementCell, Attrib, NeighbourSnap
      float* mutLane[4] = { nullptr, nullptr, nullptr, nullptr };                 // StoreElementCell, StoreAttrib (raw data)
      size_t mutLaneSize[4] = { 0, 0, 0, 0 };                                     // StoreElementCell, StoreAttrib
      const float* frame[4] = { nullptr, nullptr, nullptr, nullptr };             // FrameCell
      float* mutFrame[4] = { nullptr, nullptr, nullptr, nullptr };                // StoreFrameCell
      const VectorResult* frameVar = nullptr;                                      // FrameVar (map entry, stable)
      double scalar = 0.0;                                                         // EnvScalar
   };

   struct ElementExecContext
   {
      bool inElementLoop = false;
      size_t index = 0;
      size_t count = 0;
      ElementStore* store = nullptr;

      float* px = nullptr;
      float* py = nullptr;
      float* pz = nullptr;
      float* nx = nullptr;
      float* ny = nullptr;
      float* nz = nullptr;
      float* u = nullptr;
      float* v = nullptr;
      float* cr = nullptr;
      float* cg = nullptr;
      float* cb = nullptr;

      // Element loop only: one slot per loop instruction (null = resolve every time), and whether
      // an environment scalar may be cached (false when the loop itself writes frame variables).
      ElementLoadBind* binds = nullptr;
      bool bindEnvScalars = false;
   };

   class ElementVM
   {
   public:
      ElementVM() = default;

      bool Execute(const ElementProgram& prog,
                   ElementStore& store,
                   const ExecutionEnv& env,
                   std::string& outError);

      // Reads a Frame-domain-hoisted assignment (OpStoreFrameVar) from the
      // most recent Execute() call - e.g. `publish = ...` written at
      // prologue scope. An element-loop (per-element) assignment to the
      // same name never populates mFrameVars (it becomes an ordinary mesh
      // attribute instead via OpStoreAttrib), so this deliberately returns
      // false for that case rather than reading something else. Used by
      // FieldElementNode's "publish scalar" second output (build step 11,
      // §5.1) - reads register lane 0 only, since a publish output is a
      // scalar float.
      bool ReadFrameVar(const std::string& name, float& out) const
      {
         auto it = mFrameVars.find(name);
         if (it == mFrameVars.end())
            return false;
         out = (float)it->second.v[0];
         return true;
      }

      // For a kernel run somewhere else (the GPU points pass, see
      // ElementGlslBackend.h): the prologue alone, as Execute() would run it
      // over `count` elements, then the value the element loop would see for
      // a name no element storage owns - a hoisted prologue variable, else
      // t/dt/frame/age/count/a param/a sibling, the order loadByName uses.
      // ResolveName returns the lanes written to out (1 for an env scalar).
      bool RunPrologue(const ElementProgram& prog, size_t count, const ExecutionEnv& env, std::string& outError);
      int ResolveName(const std::string& name, const ExecutionEnv& env, size_t count, double out[4]) const;

   private:
      // ONE interpreter for both banks. The prologue and the element loop used to be
      // two near-duplicate switches over the same ElemOpcode set, and they had already
      // drifted: the prologue implemented no comparison, logical, unary or branch
      // opcode at all, so `k = t > 1.0` hoisted to frame rate silently evaluated to 0.
      bool ExecuteBlock(const ElementCompiledCode& block,
                        std::vector<VectorResult>& regs,
                        const ExecutionEnv& env,
                        const ElementExecContext& ctx,
                        bool& outRanAnInstruction,
                        std::string& outError);

      // Build step 23: the input buffer every `.at()` reads, name -> lane ->
      // per-element values. Rebuilt in place each cook so a steady-state graph
      // does no allocation after the first.
      std::unordered_map<std::string, std::vector<std::vector<float>>> mNeighbourSnapshot;

      std::vector<VectorResult> mFrameRegisters;
      std::vector<VectorResult> mLoopRegisters;
      std::vector<ElementLoadBind> mLoadBinds;
      std::unordered_map<std::string, VectorResult> mFrameVars;
   };
}
