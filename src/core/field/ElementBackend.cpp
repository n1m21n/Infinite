#include "ElementBackend.h"
#include "FieldRules.h"
#include "FieldRandom.h"
#include "FieldNoise.h"
#include "FieldState.h"
#include "ReduceOps.h"
#include "core/bci/BciTypes.h"
#include "../../audio/PhaseShape.h"
#include "../../audio/dsp/SimdF4.h"

#include <cmath>
#include <algorithm>
#include <unordered_set>

namespace Field
{
   namespace
   {
      ElemBuiltin ResolveElemBuiltin(const std::string& fn)
      {
         if (fn == "sin") return ElemBuiltin::Sin;
         if (fn == "cos") return ElemBuiltin::Cos;
         if (fn == "tan") return ElemBuiltin::Tan;
         if (fn == "tanh") return ElemBuiltin::Tanh;
         if (fn == "abs") return ElemBuiltin::Abs;
         if (fn == "floor") return ElemBuiltin::Floor;
         if (fn == "ceil") return ElemBuiltin::Ceil;
         if (fn == "round") return ElemBuiltin::Round;
         if (fn == "sign") return ElemBuiltin::Sign;
         if (fn == "exp") return ElemBuiltin::Exp;
         if (fn == "sqrt") return ElemBuiltin::Sqrt;
         if (fn == "log") return ElemBuiltin::Log;
         if (fn == "min") return ElemBuiltin::Min;
         if (fn == "max") return ElemBuiltin::Max;
         if (fn == "pow") return ElemBuiltin::Pow;
         if (fn == "mod") return ElemBuiltin::Mod;
         if (fn == "step") return ElemBuiltin::Step;
         if (fn == "fract") return ElemBuiltin::Fract;
         if (fn == "fmod") return ElemBuiltin::Fmod;
         if (fn == "atan2") return ElemBuiltin::Atan2;
         if (fn == "clamp") return ElemBuiltin::Clamp;
         if (fn == "lerp" || fn == "mix") return ElemBuiltin::Lerp;
         if (fn == "smoothstep") return ElemBuiltin::Smoothstep;
         if (fn == "if") return ElemBuiltin::If;
         if (fn == "length") return ElemBuiltin::Length;
         if (fn == "normalize") return ElemBuiltin::Normalize;
         if (fn == "distance") return ElemBuiltin::Distance;
         if (fn == "dot") return ElemBuiltin::Dot;
         if (fn == "cross") return ElemBuiltin::Cross;
         if (fn == "rand" || fn == "noise") return ElemBuiltin::Rand;
         if (fn == "sh") return ElemBuiltin::Sh;
         if (fn == "noise3") return ElemBuiltin::Noise3;
         if (fn == "noise4") return ElemBuiltin::Noise4;
         if (fn == "fbm") return ElemBuiltin::Fbm;
         if (fn == "voronoi3") return ElemBuiltin::Voronoi3;
         if (fn == "wave") return ElemBuiltin::Wave;
         if (fn == "brick") return ElemBuiltin::Brick;
         if (fn == "checker") return ElemBuiltin::Checker;
         if (fn == "gradient") return ElemBuiltin::Gradient;
         if (fn == "white") return ElemBuiltin::White;
         if (fn == "bend") return ElemBuiltin::PhaseBend;
         if (fn == "pinch") return ElemBuiltin::PhasePinch;
         if (fn == "mirror") return ElemBuiltin::PhaseMirror;
         if (fn == "skew") return ElemBuiltin::PhaseSkew;
         if (fn == "formant") return ElemBuiltin::PhaseFormant;
         return ElemBuiltin::None;
      }

      ElemCompoundOp ResolveCompoundOp(const std::string& op)
      {
         if (op == "+=") return ElemCompoundOp::Add;
         if (op == "-=") return ElemCompoundOp::Sub;
         if (op == "*=") return ElemCompoundOp::Mul;
         if (op == "/=") return ElemCompoundOp::Div;
         return ElemCompoundOp::Assign;
      }

      struct CodeEmitter
      {
         ElementCompiledCode& compiled;
         int nextReg = 0;
         std::unordered_map<std::string, int> localRegs;
         // Lanes each local currently holds, so a compound assignment knows
         // whether to broadcast its right-hand side: `v += 1.0` on a vec3
         // local used to run with the rhs's one lane and bump only v.x.
         std::unordered_map<std::string, int> localLanes;
         std::unordered_set<std::string> stateNames;
         // Element-loop `attrib`s. Each lives in one register for the whole
         // element (loaded at the top, see EmitElementBytecode) and is written
         // back to the store after every assignment. They used to be stored
         // only on their first assignment, with the name then re-pointed at
         // that statement's right-hand side, so `size = 1` / `size *= 2` left
         // 1 in the store and `heat += 0.5` read back 0.5.
         std::unordered_set<std::string> attribNames;
         bool isPrologue = false;

         // Build step 23: bases this block reads with `.at()`, in first-seen
         // order, deduplicated. Copied onto the program so the VM knows the
         // exact - and usually very short - list of lanes to snapshot.
         std::vector<std::pair<std::string, int>> neighbourBases;

         void RecordNeighbourBase(const std::string& name, int lanes)
         {
            for (auto& nb : neighbourBases)
            {
               if (nb.first == name)
               {
                  if (lanes > nb.second) nb.second = lanes;
                  return;
               }
            }
            neighbourBases.push_back({ name, lanes });
         }

         CodeEmitter(ElementCompiledCode& c, bool prologue)
            : compiled(c), isPrologue(prologue) {}

         int AllocReg()
         {
            int r = nextReg++;
            if (nextReg > compiled.numRegisters)
               compiled.numRegisters = nextReg;
            return r;
         }

         // Register-to-register copy. OpSwizzle with its default identity indices IS
         // the move: dst.v[l] = src.v[l]. Needed because a local must keep ONE register
         // for its whole lifetime - see the loop-carried comment in the Assign lowering.
         void EmitMove(int dstReg, int srcReg, int lanes)
         {
            if (dstReg == srcReg) return;
            ElemInstruction mov;
            mov.op = ElemOpcode::OpSwizzle;
            mov.dst = dstReg;
            mov.src1 = srcReg;
            mov.lanes = lanes;
            compiled.code.push_back(mov);
         }

         // A local's first assignment adopts the right-hand side's register.
         // When that register already belongs to another local (`b = a`), the
         // two names would share it and `b += 1` would move `a` too, so the
         // value is copied into a register of its own first.
         int OwnRegister(int rhsReg, int lanes)
         {
            for (const auto& kv : localRegs)
            {
               if (kv.second == rhsReg)
               {
                  int r = AllocReg();
                  EmitMove(r, rhsReg, lanes);
                  return r;
               }
            }
            return rhsReg;
         }

         void EmitAttribWriteBack(const std::string& name)
         {
            if (isPrologue || attribNames.find(name) == attribNames.end()) return;
            auto it = localRegs.find(name);
            if (it == localRegs.end()) return;
            ElemInstruction st;
            st.op = ElemOpcode::OpStoreAttrib;
            st.src1 = it->second;
            st.stringData = name + ":=";
            auto ln = localLanes.find(name);
            st.lanes = (ln != localLanes.end()) ? ln->second : 1;
            compiled.code.push_back(st);
         }

         // Every local a `for` statement assigns, first-seen order, with the
         // width its first assignment gives it (3 for a component write).
         static void CollectLoopTargets(const IRStmtPtr& st, std::vector<std::pair<std::string, int>>& out)
         {
            if (!st) return;
            if (st->kind == IRStmtKind::Assign)
            {
               const std::string& n = st->assignTarget;
               if (n == "P" || n == "N" || n == "uv" || n == "Cd") return;
               for (const auto& o : out)
                  if (o.first == n) return;
               const int lanes = !st->assignField.empty() ? 3 : (st->rvalueExpr ? std::max(1, std::min(4, st->rvalueExpr->type.lanes)) : 1);
               out.push_back({ n, lanes });
               return;
            }
            CollectLoopTargets(st->forInit, out);
            for (const auto* list : { &st->thenStmts, &st->elseStmts, &st->forBody })
               for (const auto& c : *list)
                  CollectLoopTargets(c, out);
            CollectLoopTargets(st->forStep, out);
         }

         int AddConstant(double val)
         {
            ConstantVector cv;
            cv.v[0] = val;
            cv.lanes = 1;
            compiled.constants.push_back(cv);
            return (int)compiled.constants.size() - 1;
         }

         int AddConstantVector(const double* v, int lanes)
         {
            ConstantVector cv;
            for (int i = 0; i < lanes && i < 4; ++i)
               cv.v[i] = v[i];
            cv.lanes = lanes;
            compiled.constants.push_back(cv);
            return (int)compiled.constants.size() - 1;
         }

         int EmitExpr(const IRNodePtr& node)
         {
            if (!node) return 0;

            // Build step 23 (OPEN-B): `X.at(k)`. Checked before the kind switch
            // because the base may be either a mesh attribute (IRKind::Variable)
            // or an element state cell (IRKind::StateRead), and in the latter
            // case the ordinary path would return the pre-loaded local register
            // holding THIS element's value - which is exactly the wrong answer.
            if (node->isNeighbourRead && !node->children.empty())
            {
               int idxReg = EmitExpr(node->children[0]);
               int reg = AllocReg();
               ElemInstruction inst;
               inst.op = ElemOpcode::OpLoadNeighbour;
               inst.dst = reg;
               inst.src1 = idxReg;
               inst.stringData = node->varName;
               inst.lanes = node->type.lanes;
               compiled.code.push_back(inst);
               RecordNeighbourBase(node->varName, node->type.lanes);
               return reg;
            }

            switch (node->kind)
            {
               case IRKind::ImageRead:
                  // Rejected by the front end outside a pixel kernel.
                  break;

               case IRKind::Literal:
               {
                  int reg = AllocReg();
                  int constIdx = AddConstantVector(node->vecValues, node->type.lanes);
                  ElemInstruction inst;
                  inst.op = ElemOpcode::OpLoadConst;
                  inst.dst = reg;
                  inst.src1 = constIdx;
                  inst.lanes = node->type.lanes;
                  compiled.code.push_back(inst);
                  return reg;
               }

               case IRKind::StateRead:
               {
                  auto it = localRegs.find(node->varName);
                  if (it != localRegs.end()) return it->second;
                  int reg = AllocReg();
                  ElemInstruction inst;
                  inst.op = isPrologue ? ElemOpcode::OpLoadVar : ElemOpcode::OpLoadState;
                  inst.dst = reg;
                  inst.stringData = node->varName;
                  inst.lanes = node->type.lanes;
                  compiled.code.push_back(inst);
                  localRegs[node->varName] = reg;
                  return reg;
               }

               case IRKind::Variable:
               {
                  int reg = AllocReg();
                  if (node->varName == "P")
                  {
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadP;
                     inst.dst = reg;
                     inst.lanes = 3;
                     compiled.code.push_back(inst);
                     return reg;
                  }
                  if (node->varName == "N")
                  {
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadN;
                     inst.dst = reg;
                     inst.lanes = 3;
                     compiled.code.push_back(inst);
                     return reg;
                  }
                  if (node->varName == "uv")
                  {
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadUv;
                     inst.dst = reg;
                     inst.lanes = 2;
                     compiled.code.push_back(inst);
                     return reg;
                  }
                  if (node->varName == "Cd")
                  {
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadCd;
                     inst.dst = reg;
                     inst.lanes = 3;
                     compiled.code.push_back(inst);
                     return reg;
                  }
                  if (node->varName == "i")
                  {
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadIndex;
                     inst.dst = reg;
                     inst.lanes = 1;
                     compiled.code.push_back(inst);
                     return reg;
                  }
                  if (node->varName == "count")
                  {
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadCount;
                     inst.dst = reg;
                     inst.lanes = 1;
                     compiled.code.push_back(inst);
                     return reg;
                  }

                  // Check if it's a local register in this block
                  auto it = localRegs.find(node->varName);
                  if (it != localRegs.end())
                  {
                     return it->second;
                  }

                  // Otherwise it's a frame-domain variable or custom attribute
                  if (isPrologue)
                  {
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadVar;
                     inst.dst = reg;
                     inst.stringData = node->varName;
                     inst.lanes = node->type.lanes;
                     compiled.code.push_back(inst);
                  }
                  else
                  {
                     // In loop: could be custom attrib or frame variable
                     ElemInstruction inst;
                     inst.op = ElemOpcode::OpLoadAttrib;
                     inst.dst = reg;
                     inst.stringData = node->varName;
                     inst.lanes = node->type.lanes;
                     compiled.code.push_back(inst);
                  }
                  return reg;
               }

               case IRKind::Access:
               {
                  int baseReg = EmitExpr(node->children[0]);
                  int reg = AllocReg();
                  ElemInstruction inst;
                  inst.op = ElemOpcode::OpSwizzle;
                  inst.dst = reg;
                  inst.src1 = baseReg;
                  inst.lanes = node->type.lanes;
                  inst.src1Lanes = node->children[0]->type.lanes;
                  for (int i = 0; i < 4; ++i)
                     inst.swizzleIndices[i] = node->swizzleIndices[i];
                  compiled.code.push_back(inst);
                  return reg;
               }

               case IRKind::Unary:
               {
                  int opndReg = EmitExpr(node->children[0]);
                  int reg = AllocReg();
                  ElemInstruction inst;
                  inst.op = (node->op == "!") ? ElemOpcode::OpNot : ElemOpcode::OpNeg;
                  inst.dst = reg;
                  inst.src1 = opndReg;
                  inst.lanes = node->type.lanes;
                  compiled.code.push_back(inst);
                  return reg;
               }

               case IRKind::Binary:
               {
                  int lhsReg = EmitExpr(node->children[0]);
                  int rhsReg = EmitExpr(node->children[1]);
                  int reg = AllocReg();

                  ElemInstruction inst;
                  inst.dst = reg;
                  inst.src1 = lhsReg;
                  inst.src2 = rhsReg;
                  inst.lanes = node->type.lanes;
                  inst.src1Lanes = node->children[0]->type.lanes;
                  inst.src2Lanes = node->children[1]->type.lanes;

                  if (node->op == "+") inst.op = ElemOpcode::OpAdd;
                  else if (node->op == "-") inst.op = ElemOpcode::OpSub;
                  else if (node->op == "*") inst.op = ElemOpcode::OpMul;
                  else if (node->op == "/") inst.op = ElemOpcode::OpDiv;
                  else if (node->op == "%") inst.op = ElemOpcode::OpMod;
                  else if (node->op == "^") inst.op = ElemOpcode::OpPow;
                  else if (node->op == "<") inst.op = ElemOpcode::OpLess;
                  else if (node->op == "<=") inst.op = ElemOpcode::OpLessEqual;
                  else if (node->op == ">") inst.op = ElemOpcode::OpGreater;
                  else if (node->op == ">=") inst.op = ElemOpcode::OpGreaterEqual;
                  else if (node->op == "==") inst.op = ElemOpcode::OpEqual;
                  else if (node->op == "!=") inst.op = ElemOpcode::OpNotEqual;
                  else if (node->op == "&&") inst.op = ElemOpcode::OpLogicalAnd;
                  else if (node->op == "||") inst.op = ElemOpcode::OpLogicalOr;

                  compiled.code.push_back(inst);
                  return reg;
               }

               case IRKind::Call:
               {
                  int reg = AllocReg();
                  ElemInstruction inst;
                  inst.dst = reg;
                  inst.lanes = node->type.lanes;

                  if (node->transferKind == TransferKind::Reduce)
                  {
                     std::string reduceOp = node->callee.substr(7); // "sum", "rms", "min", "max", "mean"
                     std::string targetVar;
                     if (!node->children.empty())
                     {
                        const auto& child = node->children[0];
                        if (child->kind == IRKind::Variable || child->kind == IRKind::StateRead)
                           targetVar = child->varName;
                        else if (child->kind == IRKind::Access && !child->children.empty())
                           targetVar = child->children[0]->varName;
                     }

                     inst.op = ElemOpcode::OpReduceElementAttrib;
                     inst.stringData = targetVar;
                     inst.stringData2 = reduceOp;
                     compiled.code.push_back(inst);
                     return reg;
                  }
                  else if (node->transferKind == TransferKind::Resample || node->transferKind == TransferKind::Downsample)
                  {
                     if (!node->children.empty())
                     {
                        return EmitExpr(node->children[0]);
                     }
                     return reg;
                  }

                  if (node->callee == "vec2" || node->callee == "vec3" || node->callee == "vec4")
                  {
                     inst.op = ElemOpcode::OpVecCtor;
                     for (const auto& c : node->children)
                     {
                        int aReg = EmitExpr(c);
                        inst.argRegs.push_back(aReg);
                        inst.argLanes.push_back(c->type.lanes);
                     }
                  }
                  else
                  {
                     inst.op = ElemOpcode::OpCallBuiltin;
                     inst.builtin = ResolveElemBuiltin(node->callee);
                     inst.stringData = node->callee;
                     for (const auto& c : node->children)
                     {
                        int aReg = EmitExpr(c);
                        inst.argRegs.push_back(aReg);
                        inst.argLanes.push_back(c->type.lanes);
                     }
                  }

                  compiled.code.push_back(inst);
                  return reg;
               }
            }
            return 0;
         }

         void EmitStmt(const IRStmtPtr& stmt)
         {
            if (!stmt) return;

            switch (stmt->kind)
            {
               case IRStmtKind::DeclAttrib:
               {
                  // Handled in store setup
                  break;
               }

               case IRStmtKind::Assign:
               {
                  int rhsReg = EmitExpr(stmt->rvalueExpr);

                  if (stmt->assignTarget == "P")
                  {
                     ElemInstruction inst;
                     inst.compoundOp = ResolveCompoundOp(stmt->assignOp);
                     if (!stmt->assignField.empty())
                     {
                        inst.op = ElemOpcode::OpStorePComp;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.swizzleCount = stmt->swizzleCount;
                        for (int i = 0; i < 4; ++i)
                           inst.swizzleIndices[i] = stmt->swizzleIndices[i];
                     }
                     else
                     {
                        inst.op = ElemOpcode::OpStoreP;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.lanes = 3;
                        inst.src1Lanes = stmt->rvalueExpr->type.lanes;
                     }
                     compiled.code.push_back(inst);
                  }
                  else if (stmt->assignTarget == "N")
                  {
                     ElemInstruction inst;
                     inst.compoundOp = ResolveCompoundOp(stmt->assignOp);
                     if (!stmt->assignField.empty())
                     {
                        inst.op = ElemOpcode::OpStoreNComp;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.swizzleCount = stmt->swizzleCount;
                        for (int i = 0; i < 4; ++i)
                           inst.swizzleIndices[i] = stmt->swizzleIndices[i];
                     }
                     else
                     {
                        inst.op = ElemOpcode::OpStoreN;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.lanes = 3;
                        inst.src1Lanes = stmt->rvalueExpr->type.lanes;
                     }
                     compiled.code.push_back(inst);
                  }
                  else if (stmt->assignTarget == "uv")
                  {
                     ElemInstruction inst;
                     inst.compoundOp = ResolveCompoundOp(stmt->assignOp);
                     if (!stmt->assignField.empty())
                     {
                        inst.op = ElemOpcode::OpStoreUvComp;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.swizzleCount = stmt->swizzleCount;
                        for (int i = 0; i < 4; ++i)
                           inst.swizzleIndices[i] = stmt->swizzleIndices[i];
                     }
                     else
                     {
                        inst.op = ElemOpcode::OpStoreUv;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.lanes = 2;
                        inst.src1Lanes = stmt->rvalueExpr->type.lanes;
                     }
                     compiled.code.push_back(inst);
                  }
                  else if (stmt->assignTarget == "Cd")
                  {
                     ElemInstruction inst;
                     inst.compoundOp = ResolveCompoundOp(stmt->assignOp);
                     if (!stmt->assignField.empty())
                     {
                        inst.op = ElemOpcode::OpStoreCdComp;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.swizzleCount = stmt->swizzleCount;
                        for (int i = 0; i < 4; ++i)
                           inst.swizzleIndices[i] = stmt->swizzleIndices[i];
                     }
                     else
                     {
                        inst.op = ElemOpcode::OpStoreCd;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignOp;
                        inst.lanes = 3;
                        inst.src1Lanes = stmt->rvalueExpr->type.lanes;
                     }
                     compiled.code.push_back(inst);
                  }
                  else
                  {
                     auto it = localRegs.find(stmt->assignTarget);
                     if (it != localRegs.end())
                     {
                        int oldReg = it->second;
                        if (stmt->assignField.empty())
                        {
                           // A local keeps ONE register for its whole lifetime and every
                           // assignment writes into it. Re-pointing the name at a fresh
                           // register made a loop-carried variable invisible to its own
                           // condition, which is emitted BEFORE the body: the condition
                           // kept reading the pre-loop register, so
                           // `for (j = 0; j < 3; j += 1)` never terminated - a hang, not
                           // a wrong answer.
                           int lanes = stmt->rvalueExpr ? stmt->rvalueExpr->type.lanes : 1;
                           if (stmt->assignOp == "=")
                           {
                              EmitMove(oldReg, rhsReg, lanes);
                           }
                           else
                           {
                              auto ln = localLanes.find(stmt->assignTarget);
                              const int oldLanes = (ln != localLanes.end()) ? ln->second : lanes;
                              ElemInstruction bin;
                              if (stmt->assignOp == "+=") bin.op = ElemOpcode::OpAdd;
                              else if (stmt->assignOp == "-=") bin.op = ElemOpcode::OpSub;
                              else if (stmt->assignOp == "*=") bin.op = ElemOpcode::OpMul;
                              else bin.op = ElemOpcode::OpDiv;
                              bin.dst = oldReg;
                              bin.src1 = oldReg;
                              bin.src2 = rhsReg;
                              bin.lanes = std::max(oldLanes, lanes);
                              bin.src1Lanes = oldLanes;
                              bin.src2Lanes = lanes;
                              compiled.code.push_back(bin);
                              lanes = bin.lanes;
                           }
                           localLanes[stmt->assignTarget] = lanes;
                           EmitAttribWriteBack(stmt->assignTarget);

                           // Re-publish the frame var on EVERY assignment, not only the
                           // first. The element loop reads a hoisted local through
                           // OpStoreFrameVar's map, so a value written inside an `if` or
                           // `for` body - or by any later top-level re-assignment - was
                           // updated in the register and never seen downstream:
                           // `k = 0` / `if (t > 1) { k = 5 }` / `P.y += k` added 0.
                           // State cells are excluded: their write-back is the separate
                           // StateWrite statement that carries the unit delay.
                           if (isPrologue && stateNames.find(stmt->assignTarget) == stateNames.end())
                           {
                              ElemInstruction pub;
                              pub.op = ElemOpcode::OpStoreFrameVar;
                              pub.src1 = oldReg;
                              pub.stringData = stmt->assignTarget;
                              pub.lanes = lanes;
                              compiled.code.push_back(pub);
                           }
                        }
                        else
                        {
                           int rhsLanes = stmt->rvalueExpr ? stmt->rvalueExpr->type.lanes : 1;
                           int compReg = rhsReg;
                           if (stmt->assignOp != "=")
                           {
                              int oldCompReg = AllocReg();
                              ElemInstruction sw;
                              sw.op = ElemOpcode::OpSwizzle;
                              sw.dst = oldCompReg;
                              sw.src1 = oldReg;
                              sw.lanes = stmt->swizzleCount;
                              for (int i = 0; i < 4; ++i) sw.swizzleIndices[i] = stmt->swizzleIndices[i];
                              compiled.code.push_back(sw);

                              compReg = AllocReg();
                              ElemInstruction bin;
                              if (stmt->assignOp == "+=") bin.op = ElemOpcode::OpAdd;
                              else if (stmt->assignOp == "-=") bin.op = ElemOpcode::OpSub;
                              else if (stmt->assignOp == "*=") bin.op = ElemOpcode::OpMul;
                              else bin.op = ElemOpcode::OpDiv;
                              bin.dst = compReg;
                              bin.src1 = oldCompReg;
                              bin.src2 = rhsReg;
                              bin.lanes = stmt->swizzleCount;
                              bin.src1Lanes = stmt->swizzleCount;
                              bin.src2Lanes = rhsLanes;
                              compiled.code.push_back(bin);
                           }

                           int totalLanes = 3;
                           std::vector<int> argRegs;
                           for (int l = 0; l < totalLanes; ++l)
                           {
                              int swizzleMatch = -1;
                              for (int k = 0; k < stmt->swizzleCount; ++k)
                              {
                                 if (stmt->swizzleIndices[k] == l)
                                 {
                                    swizzleMatch = k;
                                    break;
                                 }
                              }
                              if (swizzleMatch >= 0)
                              {
                                 if (stmt->swizzleCount == 1)
                                 {
                                    argRegs.push_back(compReg);
                                 }
                                 else
                                 {
                                    int cReg = AllocReg();
                                    ElemInstruction sw;
                                    sw.op = ElemOpcode::OpSwizzle;
                                    sw.dst = cReg;
                                    sw.src1 = compReg;
                                    sw.lanes = 1;
                                    sw.swizzleIndices[0] = (uint8_t)swizzleMatch;
                                    compiled.code.push_back(sw);
                                    argRegs.push_back(cReg);
                                 }
                              }
                              else
                              {
                                 int cReg = AllocReg();
                                 ElemInstruction sw;
                                 sw.op = ElemOpcode::OpSwizzle;
                                 sw.dst = cReg;
                                 sw.src1 = oldReg;
                                 sw.lanes = 1;
                                 sw.swizzleIndices[0] = (uint8_t)l;
                                 compiled.code.push_back(sw);
                                 argRegs.push_back(cReg);
                              }
                           }

                           int newVecReg = AllocReg();
                           ElemInstruction vCtor;
                           vCtor.op = ElemOpcode::OpVecCtor;
                           vCtor.dst = newVecReg;
                           vCtor.lanes = totalLanes;
                           vCtor.argRegs = argRegs;
                           vCtor.argLanes.assign(argRegs.size(), 1);
                           compiled.code.push_back(vCtor);
                           localRegs[stmt->assignTarget] = newVecReg;
                           localLanes[stmt->assignTarget] = totalLanes;
                           EmitAttribWriteBack(stmt->assignTarget);
                        }
                     }
                     else if (isPrologue)
                     {
                        const int lanes = stmt->rvalueExpr ? stmt->rvalueExpr->type.lanes : 1;
                        rhsReg = OwnRegister(rhsReg, lanes);
                        ElemInstruction inst;
                        inst.op = ElemOpcode::OpStoreFrameVar;
                        inst.src1 = rhsReg;
                        inst.stringData = stmt->assignTarget;
                        inst.lanes = lanes;
                        compiled.code.push_back(inst);
                        localRegs[stmt->assignTarget] = rhsReg;
                        localLanes[stmt->assignTarget] = lanes;
                     }
                     else
                     {
                        ElemInstruction inst;
                        inst.compoundOp = ResolveCompoundOp(stmt->assignOp);
                        if (!stmt->assignField.empty())
                        {
                           inst.op = ElemOpcode::OpStoreAttribComp;
                           inst.src1 = rhsReg;
                           inst.stringData = stmt->assignTarget + ":" + stmt->assignOp;
                           inst.swizzleCount = stmt->swizzleCount;
                           for (int i = 0; i < 4; ++i)
                              inst.swizzleIndices[i] = stmt->swizzleIndices[i];
                        }
                        else
                        {
                           inst.op = ElemOpcode::OpStoreAttrib;
                           inst.src1 = rhsReg;
                           inst.stringData = stmt->assignTarget + ":" + stmt->assignOp;
                           inst.lanes = stmt->rvalueExpr ? stmt->rvalueExpr->type.lanes : 1;
                        }
                        compiled.code.push_back(inst);
                        const int lanes = stmt->rvalueExpr ? stmt->rvalueExpr->type.lanes : 1;
                        localRegs[stmt->assignTarget] = OwnRegister(rhsReg, lanes);
                        localLanes[stmt->assignTarget] = lanes;
                     }
                  }
                  break;
               }

               case IRStmtKind::DeclState:
                  break;

               case IRStmtKind::StateWrite:
               {
                  int srcReg = -1;
                  auto it = localRegs.find(stmt->assignTarget);
                  if (it != localRegs.end())
                  {
                     srcReg = it->second;
                  }
                  else
                  {
                     srcReg = EmitExpr(stmt->rvalueExpr);
                  }
                  ElemInstruction inst;
                  inst.op = isPrologue ? ElemOpcode::OpStoreFrameVar : ElemOpcode::OpStoreState;
                  inst.src1 = srcReg;
                  inst.stringData = stmt->assignTarget;
                  inst.stringData2 = "=";
                  inst.lanes = stmt->stateLanes;
                  inst.src1Lanes = stmt->stateLanes;
                  compiled.code.push_back(inst);
                  break;
               }

               case IRStmtKind::If:
               {
                  int condReg = EmitExpr(stmt->ifCond);

                  int jumpIfFalseIdx = (int)compiled.code.size();
                  ElemInstruction jmpFalse;
                  jmpFalse.op = ElemOpcode::OpJumpIfFalse;
                  jmpFalse.src1 = condReg;
                  compiled.code.push_back(jmpFalse);

                  for (const auto& s : stmt->thenStmts)
                     EmitStmt(s);

                  if (!stmt->elseStmts.empty())
                  {
                     int jumpEndIdx = (int)compiled.code.size();
                     ElemInstruction jmpEnd;
                     jmpEnd.op = ElemOpcode::OpJump;
                     compiled.code.push_back(jmpEnd);

                     compiled.code[jumpIfFalseIdx].jumpTarget = (int)compiled.code.size();

                     for (const auto& s : stmt->elseStmts)
                        EmitStmt(s);

                     compiled.code[jumpEndIdx].jumpTarget = (int)compiled.code.size();
                  }
                  else
                  {
                     compiled.code[jumpIfFalseIdx].jumpTarget = (int)compiled.code.size();
                  }
                  break;
               }

               case IRStmtKind::For:
               {
                  // A name the loop assigns that is not a local yet (a prologue
                  // value, or one first assigned in the body) gets its register
                  // here, loaded by name once before the loop. The body is
                  // emitted once and runs many times: left to the body, the
                  // first assignment re-ran every trip as a first assignment,
                  // so `s = 0` / `for (...) { s += x }` ended at x, not 4x.
                  if (!isPrologue)
                  {
                     std::vector<std::pair<std::string, int>> targets;
                     CollectLoopTargets(stmt, targets);
                     for (const auto& tg : targets)
                     {
                        if (localRegs.count(tg.first) || stateNames.count(tg.first)) continue;
                        const int reg = AllocReg();
                        ElemInstruction ld;
                        ld.op = ElemOpcode::OpLoadAttrib;
                        ld.dst = reg;
                        ld.stringData = tg.first;
                        ld.lanes = tg.second;
                        compiled.code.push_back(ld);
                        localRegs[tg.first] = reg;
                        localLanes[tg.first] = tg.second;
                        // Written back like an attrib, so storage that reads the
                        // name per element (reduce over a local) still sees it.
                        attribNames.insert(tg.first);
                     }
                  }
                  if (stmt->forInit) EmitStmt(stmt->forInit);

                  int loopHead = (int)compiled.code.size();
                  int condReg = EmitExpr(stmt->forCond);

                  int jumpOutIdx = (int)compiled.code.size();
                  ElemInstruction jmpOut;
                  jmpOut.op = ElemOpcode::OpJumpIfFalse;
                  jmpOut.src1 = condReg;
                  compiled.code.push_back(jmpOut);

                  for (const auto& s : stmt->forBody)
                     EmitStmt(s);

                  if (stmt->forStep) EmitStmt(stmt->forStep);

                  ElemInstruction jmpHead;
                  jmpHead.op = ElemOpcode::OpJump;
                  jmpHead.jumpTarget = loopHead;
                  compiled.code.push_back(jmpHead);

                  compiled.code[jumpOutIdx].jumpTarget = (int)compiled.code.size();
                  break;
               }

               case IRStmtKind::Expr:
               {
                  EmitExpr(stmt->expr);
                  break;
               }

               case IRStmtKind::DeclOutput:
               case IRStmtKind::DeclInput:
               case IRStmtKind::Emit:
               case IRStmtKind::Connect:
               case IRStmtKind::SetParam:
               case IRStmtKind::Place:
                  break;
            }
         }
      };
      // Phase 2: Straight-line basic-block optimizer + global backward DCE for
      // ElementCompiledCode (constant folding, lane-aware algebraic identities,
      // copy propagation, basic-block CSE/GVN, backward liveness DCE with
      // jump-target remapping). Preserves exact double semantics.
      bool InstWritesDst(ElemOpcode op)
      {
         switch (op)
         {
            case ElemOpcode::OpStoreP:
            case ElemOpcode::OpStorePComp:
            case ElemOpcode::OpStoreN:
            case ElemOpcode::OpStoreNComp:
            case ElemOpcode::OpStoreUv:
            case ElemOpcode::OpStoreUvComp:
            case ElemOpcode::OpStoreCd:
            case ElemOpcode::OpStoreCdComp:
            case ElemOpcode::OpStoreAttrib:
            case ElemOpcode::OpStoreAttribComp:
            case ElemOpcode::OpStoreState:
            case ElemOpcode::OpStoreStateComp:
            case ElemOpcode::OpStoreFrameVar:
            case ElemOpcode::OpJumpIfFalse:
            case ElemOpcode::OpJump:
            case ElemOpcode::OpReturn:
               return false;
            default:
               return true;
         }
      }

      bool InstHasSideEffect(ElemOpcode op)
      {
         return !InstWritesDst(op);
      }

      bool IsPureForCse(const ElemInstruction& inst)
      {
         switch (inst.op)
         {
            case ElemOpcode::OpLoadConst:
            case ElemOpcode::OpLoadP:
            case ElemOpcode::OpLoadN:
            case ElemOpcode::OpLoadUv:
            case ElemOpcode::OpLoadCd:
            case ElemOpcode::OpLoadIndex:
            case ElemOpcode::OpLoadCount:
            case ElemOpcode::OpLoadVar:
            case ElemOpcode::OpLoadAttrib:
            case ElemOpcode::OpLoadState:
            case ElemOpcode::OpLoadFrameVar:
            case ElemOpcode::OpLoadNeighbour:
            case ElemOpcode::OpAdd:
            case ElemOpcode::OpSub:
            case ElemOpcode::OpMul:
            case ElemOpcode::OpDiv:
            case ElemOpcode::OpMod:
            case ElemOpcode::OpPow:
            case ElemOpcode::OpLess:
            case ElemOpcode::OpLessEqual:
            case ElemOpcode::OpGreater:
            case ElemOpcode::OpGreaterEqual:
            case ElemOpcode::OpEqual:
            case ElemOpcode::OpNotEqual:
            case ElemOpcode::OpLogicalAnd:
            case ElemOpcode::OpLogicalOr:
            case ElemOpcode::OpNeg:
            case ElemOpcode::OpNot:
            case ElemOpcode::OpSwizzle:
            case ElemOpcode::OpVecCtor:
            case ElemOpcode::OpCallBuiltin:
               return true;
            default:
               return false;
         }
      }

      bool IsCommutativeBinary(ElemOpcode op)
      {
         return op == ElemOpcode::OpAdd || op == ElemOpcode::OpMul ||
                op == ElemOpcode::OpEqual || op == ElemOpcode::OpNotEqual ||
                op == ElemOpcode::OpLogicalAnd || op == ElemOpcode::OpLogicalOr;
      }

      bool AllLanesEqual(const ConstantVector& cv, double val)
      {
         for (int l = 0; l < cv.lanes; ++l)
            if (cv.v[l] != val) return false;
         return cv.lanes > 0;
      }

      void OptimizeElementCode(ElementCompiledCode& block)
      {
         if (block.code.size() <= 1) return;

         const int numRegs = std::max(1, block.numRegisters);

         // Identify basic-block leaders (targets of jumps + instruction after jumps)
         std::vector<uint8_t> isLeader(block.code.size(), 0);
         isLeader[0] = 1;
         for (size_t i = 0; i < block.code.size(); ++i)
         {
            const auto& inst = block.code[i];
            if (inst.op == ElemOpcode::OpJump || inst.op == ElemOpcode::OpJumpIfFalse)
            {
               if (inst.jumpTarget >= 0 && (size_t)inst.jumpTarget < block.code.size())
                  isLeader[(size_t)inst.jumpTarget] = 1;
               if (i + 1 < block.code.size())
                  isLeader[i + 1] = 1;
            }
         }

         auto addConst = [&](const ConstantVector& cv) -> int
         {
            for (size_t i = 0; i < block.constants.size(); ++i)
            {
               const auto& c = block.constants[i];
               if (c.lanes != cv.lanes) continue;
               bool eq = true;
               for (int l = 0; l < cv.lanes; ++l)
                  if (c.v[l] != cv.v[l] || std::signbit(c.v[l]) != std::signbit(cv.v[l])) { eq = false; break; }
               if (eq) return (int)i;
            }
            block.constants.push_back(cv);
            return (int)block.constants.size() - 1;
         };

         struct CseEntry
         {
            int dstReg = -1;
            uint32_t memVersion = 0;
            std::vector<int> depRegs;
         };

         // Pass 1: Per-basic-block copy propagation, constant folding, algebraic identities, CSE
         std::vector<int> copyOf(numRegs, -1);
         std::vector<int> regLanes(numRegs, 0);
         std::vector<uint8_t> hasConst(numRegs, 0);
         std::vector<ConstantVector> constVal(numRegs);
         std::unordered_map<std::string, CseEntry> cseTable;
         uint32_t verP = 0, verN = 0, verUv = 0, verCd = 0, verMem = 0;

         auto resetBlockState = [&]()
         {
            std::fill(copyOf.begin(), copyOf.end(), -1);
            std::fill(regLanes.begin(), regLanes.end(), 0);
            std::fill(hasConst.begin(), hasConst.end(), 0);
            cseTable.clear();
         };

         auto invalidateReg = [&](int r)
         {
            if (r < 0 || r >= numRegs) return;
            copyOf[r] = -1;
            hasConst[r] = 0;
            for (int i = 0; i < numRegs; ++i)
               if (copyOf[i] == r) copyOf[i] = -1;
            for (auto it = cseTable.begin(); it != cseTable.end(); )
            {
               bool clobbered = (it->second.dstReg == r);
               if (!clobbered)
               {
                  for (int d : it->second.depRegs)
                     if (d == r) { clobbered = true; break; }
               }
               if (clobbered) it = cseTable.erase(it);
               else ++it;
            }
         };

         auto resolveCopy = [&](int r) -> int
         {
            int cur = r;
            int guard = 0;
            while (cur >= 0 && cur < numRegs && copyOf[cur] >= 0 && guard++ < 16)
               cur = copyOf[cur];
            return cur;
         };

         auto makeCseKey = [&](const ElemInstruction& inst, uint32_t& outMemVer, std::vector<int>& outDeps) -> std::string
         {
            outMemVer = 0;
            outDeps.clear();
            std::string key;
            key.reserve(64);
            auto pushInt = [&](int v) {
               key.append(reinterpret_cast<const char*>(&v), sizeof(v));
            };
            pushInt((int)inst.op);
            pushInt((int)inst.builtin);
            pushInt(inst.lanes);

            switch (inst.op)
            {
               case ElemOpcode::OpLoadConst:
                  pushInt(inst.src1);
                  break;
               case ElemOpcode::OpLoadP: outMemVer = verP; break;
               case ElemOpcode::OpLoadN: outMemVer = verN; break;
               case ElemOpcode::OpLoadUv: outMemVer = verUv; break;
               case ElemOpcode::OpLoadCd: outMemVer = verCd; break;
               case ElemOpcode::OpLoadIndex:
               case ElemOpcode::OpLoadCount:
                  break;
               case ElemOpcode::OpLoadVar:
               case ElemOpcode::OpLoadAttrib:
               case ElemOpcode::OpLoadState:
               case ElemOpcode::OpLoadFrameVar:
                  outMemVer = verMem;
                  key.append(inst.stringData);
                  break;
               case ElemOpcode::OpLoadNeighbour:
                  pushInt(inst.src1);
                  outDeps.push_back(inst.src1);
                  key.append(inst.stringData);
                  break;
               case ElemOpcode::OpNeg:
               case ElemOpcode::OpNot:
                  pushInt(inst.src1);
                  outDeps.push_back(inst.src1);
                  break;
               case ElemOpcode::OpSwizzle:
                  pushInt(inst.src1);
                  outDeps.push_back(inst.src1);
                  for (int l = 0; l < inst.lanes; ++l) pushInt(inst.swizzleIndices[l]);
                  break;
               case ElemOpcode::OpAdd:
               case ElemOpcode::OpSub:
               case ElemOpcode::OpMul:
               case ElemOpcode::OpDiv:
               case ElemOpcode::OpMod:
               case ElemOpcode::OpPow:
               case ElemOpcode::OpLess:
               case ElemOpcode::OpLessEqual:
               case ElemOpcode::OpGreater:
               case ElemOpcode::OpGreaterEqual:
               case ElemOpcode::OpEqual:
               case ElemOpcode::OpNotEqual:
               case ElemOpcode::OpLogicalAnd:
               case ElemOpcode::OpLogicalOr:
               {
                  int s1 = inst.src1, s2 = inst.src2;
                  int l1 = inst.src1Lanes, l2 = inst.src2Lanes;
                  if (IsCommutativeBinary(inst.op) && s1 > s2)
                  {
                     std::swap(s1, s2);
                     std::swap(l1, l2);
                  }
                  pushInt(s1); pushInt(s2); pushInt(l1); pushInt(l2);
                  outDeps.push_back(s1);
                  outDeps.push_back(s2);
                  break;
               }
               case ElemOpcode::OpVecCtor:
               case ElemOpcode::OpCallBuiltin:
               {
                  if (inst.op == ElemOpcode::OpCallBuiltin && inst.builtin == ElemBuiltin::None)
                     key.append(inst.stringData);
                  pushInt((int)inst.argRegs.size());
                  for (size_t a = 0; a < inst.argRegs.size(); ++a)
                  {
                     pushInt(inst.argRegs[a]);
                     pushInt(a < inst.argLanes.size() ? inst.argLanes[a] : 1);
                     outDeps.push_back(inst.argRegs[a]);
                  }
                  break;
               }
               default:
                  return {};
            }
            pushInt((int)outMemVer);
            return key;
         };

         for (size_t pc = 0; pc < block.code.size(); ++pc)
         {
            if (isLeader[pc])
               resetBlockState();

            ElemInstruction& inst = block.code[pc];
            if (inst.op == ElemOpcode::OpReturn || inst.op == ElemOpcode::OpJump)
            {
               resetBlockState();
               continue;
            }

            // 1. Rewrite source operands through copyOf
            switch (inst.op)
            {
               case ElemOpcode::OpLoadConst:
               case ElemOpcode::OpLoadP:
               case ElemOpcode::OpLoadN:
               case ElemOpcode::OpLoadUv:
               case ElemOpcode::OpLoadCd:
               case ElemOpcode::OpLoadIndex:
               case ElemOpcode::OpLoadCount:
               case ElemOpcode::OpLoadVar:
               case ElemOpcode::OpLoadAttrib:
               case ElemOpcode::OpLoadState:
               case ElemOpcode::OpLoadFrameVar:
               case ElemOpcode::OpReduceElementAttrib:
                  break;
               case ElemOpcode::OpAdd:
               case ElemOpcode::OpSub:
               case ElemOpcode::OpMul:
               case ElemOpcode::OpDiv:
               case ElemOpcode::OpMod:
               case ElemOpcode::OpPow:
               case ElemOpcode::OpLess:
               case ElemOpcode::OpLessEqual:
               case ElemOpcode::OpGreater:
               case ElemOpcode::OpGreaterEqual:
               case ElemOpcode::OpEqual:
               case ElemOpcode::OpNotEqual:
               case ElemOpcode::OpLogicalAnd:
               case ElemOpcode::OpLogicalOr:
                  inst.src1 = resolveCopy(inst.src1);
                  inst.src2 = resolveCopy(inst.src2);
                  break;
               case ElemOpcode::OpNeg:
               case ElemOpcode::OpNot:
               case ElemOpcode::OpSwizzle:
               case ElemOpcode::OpLoadNeighbour:
               case ElemOpcode::OpStoreP:
               case ElemOpcode::OpStorePComp:
               case ElemOpcode::OpStoreN:
               case ElemOpcode::OpStoreNComp:
               case ElemOpcode::OpStoreUv:
               case ElemOpcode::OpStoreUvComp:
               case ElemOpcode::OpStoreCd:
               case ElemOpcode::OpStoreCdComp:
               case ElemOpcode::OpStoreAttrib:
               case ElemOpcode::OpStoreAttribComp:
               case ElemOpcode::OpStoreState:
               case ElemOpcode::OpStoreStateComp:
               case ElemOpcode::OpStoreFrameVar:
               case ElemOpcode::OpJumpIfFalse:
                  inst.src1 = resolveCopy(inst.src1);
                  break;
               case ElemOpcode::OpVecCtor:
               case ElemOpcode::OpCallBuiltin:
                  for (int& r : inst.argRegs) r = resolveCopy(r);
                  break;
               default:
                  break;
            }

            if (inst.op == ElemOpcode::OpJumpIfFalse)
            {
               resetBlockState();
               continue;
            }

            // Track memory writes to invalidate memory-dependent CSE entries
            if (inst.op == ElemOpcode::OpStoreP || inst.op == ElemOpcode::OpStorePComp) { verP++; continue; }
            if (inst.op == ElemOpcode::OpStoreN || inst.op == ElemOpcode::OpStoreNComp) { verN++; continue; }
            if (inst.op == ElemOpcode::OpStoreUv || inst.op == ElemOpcode::OpStoreUvComp) { verUv++; continue; }
            if (inst.op == ElemOpcode::OpStoreCd || inst.op == ElemOpcode::OpStoreCdComp) { verCd++; continue; }
            if (inst.op == ElemOpcode::OpStoreAttrib || inst.op == ElemOpcode::OpStoreAttribComp ||
                inst.op == ElemOpcode::OpStoreState || inst.op == ElemOpcode::OpStoreStateComp ||
                inst.op == ElemOpcode::OpStoreFrameVar)
            {
               verMem++;
               continue;
            }

            if (!InstWritesDst(inst.op))
               continue;

            const int dst = inst.dst;

            // 2. Constant folding & lane-aware algebraic identities
            bool foldedToConst = false;
            ConstantVector foldedCv;
            bool foldedToMove = false;
            int moveSrc = -1;

            if (inst.op == ElemOpcode::OpLoadConst)
            {
               foldedCv = block.constants[inst.src1];
               foldedToConst = true;
            }
            else if (inst.op == ElemOpcode::OpSwizzle && hasConst[inst.src1])
            {
               const ConstantVector& sc = constVal[inst.src1];
               foldedCv.lanes = inst.lanes;
               for (int l = 0; l < inst.lanes; ++l)
                  foldedCv.v[l] = sc.v[inst.swizzleIndices[l]];
               foldedToConst = true;
            }
            else if (inst.op == ElemOpcode::OpNeg && hasConst[inst.src1])
            {
               const ConstantVector& sc = constVal[inst.src1];
               foldedCv.lanes = inst.lanes;
               for (int l = 0; l < inst.lanes; ++l)
                  foldedCv.v[l] = -sc.v[l];
               foldedToConst = true;
            }
            else if (inst.op == ElemOpcode::OpNot && hasConst[inst.src1])
            {
               foldedCv.lanes = 1;
               foldedCv.v[0] = (constVal[inst.src1].v[0] == 0.0) ? 1.0 : 0.0;
               foldedToConst = true;
            }
            else if (inst.op == ElemOpcode::OpVecCtor)
            {
               bool allC = !inst.argRegs.empty();
               for (int r : inst.argRegs)
                  if (r < 0 || r >= numRegs || !hasConst[r]) { allC = false; break; }
               if (allC)
               {
                  foldedCv.lanes = inst.lanes;
                  if (inst.argRegs.size() == 1 && inst.argLanes[0] == 1)
                  {
                     double s = constVal[inst.argRegs[0]].v[0];
                     for (int l = 0; l < inst.lanes; ++l) foldedCv.v[l] = s;
                  }
                  else
                  {
                     int outIdx = 0;
                     for (size_t a = 0; a < inst.argRegs.size(); ++a)
                     {
                        const auto& arg = constVal[inst.argRegs[a]];
                        for (int l = 0; l < inst.argLanes[a] && outIdx < inst.lanes; ++l)
                           foldedCv.v[outIdx++] = arg.v[l];
                     }
                  }
                  foldedToConst = true;
               }
            }
            else if (inst.op == ElemOpcode::OpAdd || inst.op == ElemOpcode::OpSub ||
                     inst.op == ElemOpcode::OpMul || inst.op == ElemOpcode::OpDiv ||
                     inst.op == ElemOpcode::OpMod || inst.op == ElemOpcode::OpPow)
            {
               const bool c1 = (inst.src1 >= 0 && inst.src1 < numRegs && hasConst[inst.src1]);
               const bool c2 = (inst.src2 >= 0 && inst.src2 < numRegs && hasConst[inst.src2]);
               if (c1 && c2)
               {
                  const auto& r1 = constVal[inst.src1];
                  const auto& r2 = constVal[inst.src2];
                  foldedCv.lanes = inst.lanes;
                  for (int l = 0; l < inst.lanes; ++l)
                  {
                     double v1 = (inst.src1Lanes == 1) ? r1.v[0] : r1.v[l];
                     double v2 = (inst.src2Lanes == 1) ? r2.v[0] : r2.v[l];
                     if (inst.op == ElemOpcode::OpAdd) foldedCv.v[l] = v1 + v2;
                     else if (inst.op == ElemOpcode::OpSub) foldedCv.v[l] = v1 - v2;
                     else if (inst.op == ElemOpcode::OpMul) foldedCv.v[l] = v1 * v2;
                     else if (inst.op == ElemOpcode::OpDiv) foldedCv.v[l] = (v2 != 0.0) ? (v1 / v2) : 0.0;
                     else if (inst.op == ElemOpcode::OpMod) foldedCv.v[l] = (v2 != 0.0) ? std::fmod(v1, v2) : 0.0;
                     else if (inst.op == ElemOpcode::OpPow) foldedCv.v[l] = Rule::Pow(v1, v2);
                  }
                  foldedToConst = true;
               }
               else if (c2 && inst.src1Lanes == inst.lanes &&
                        ((inst.op == ElemOpcode::OpAdd && AllLanesEqual(constVal[inst.src2], 0.0)) ||
                         (inst.op == ElemOpcode::OpSub && AllLanesEqual(constVal[inst.src2], 0.0)) ||
                         (inst.op == ElemOpcode::OpMul && AllLanesEqual(constVal[inst.src2], 1.0)) ||
                         (inst.op == ElemOpcode::OpDiv && AllLanesEqual(constVal[inst.src2], 1.0))))
               {
                  foldedToMove = true;
                  moveSrc = inst.src1;
               }
               else if (c1 && inst.src2Lanes == inst.lanes &&
                        ((inst.op == ElemOpcode::OpAdd && AllLanesEqual(constVal[inst.src1], 0.0)) ||
                         (inst.op == ElemOpcode::OpMul && AllLanesEqual(constVal[inst.src1], 1.0))))
               {
                  foldedToMove = true;
                  moveSrc = inst.src2;
               }
            }

            if (foldedToConst && inst.op != ElemOpcode::OpLoadConst)
            {
               int cIdx = addConst(foldedCv);
               inst = ElemInstruction{};
               inst.op = ElemOpcode::OpLoadConst;
               inst.dst = dst;
               inst.src1 = cIdx;
               inst.lanes = foldedCv.lanes;
            }
            else if (foldedToMove && moveSrc >= 0)
            {
               int lanes = inst.lanes;
               inst = ElemInstruction{};
               inst.op = ElemOpcode::OpSwizzle;
               inst.dst = dst;
               inst.src1 = moveSrc;
               inst.lanes = lanes;
               inst.src1Lanes = lanes;
            }

            bool isIdentityMove = false;
            if (inst.op == ElemOpcode::OpSwizzle && inst.src1 >= 0 && inst.src1 < numRegs &&
                regLanes[inst.src1] == inst.lanes)
            {
               isIdentityMove = true;
               for (int l = 0; l < inst.lanes; ++l)
                  if (inst.swizzleIndices[l] != (uint8_t)l) { isIdentityMove = false; break; }
            }

            // 3. CSE lookup (only for non-identity-move pure ops)
            if (!isIdentityMove && IsPureForCse(inst))
            {
               uint32_t mver = 0;
               std::vector<int> deps;
               std::string key = makeCseKey(inst, mver, deps);
               if (!key.empty())
               {
                  auto it = cseTable.find(key);
                  if (it != cseTable.end() && it->second.dstReg != dst &&
                      regLanes[it->second.dstReg] == inst.lanes)
                  {
                     int prevReg = it->second.dstReg;
                     int lanes = inst.lanes;
                     inst = ElemInstruction{};
                     inst.op = ElemOpcode::OpSwizzle;
                     inst.dst = dst;
                     inst.src1 = prevReg;
                     inst.lanes = lanes;
                     inst.src1Lanes = lanes;
                     isIdentityMove = true;
                  }
                  else
                  {
                     invalidateReg(dst);
                     regLanes[dst] = inst.lanes;
                     if (foldedToConst)
                     {
                        hasConst[dst] = 1;
                        constVal[dst] = foldedCv;
                     }
                     CseEntry entry;
                     entry.dstReg = dst;
                     entry.memVersion = mver;
                     entry.depRegs = std::move(deps);
                     cseTable[key] = std::move(entry);
                     continue;
                  }
               }
            }

            int srcForMove = isIdentityMove ? inst.src1 : -1;
            invalidateReg(dst);
            regLanes[dst] = inst.lanes;
            if (foldedToConst)
            {
               hasConst[dst] = 1;
               constVal[dst] = foldedCv;
            }
            if (isIdentityMove && srcForMove >= 0 && srcForMove != dst)
            {
               copyOf[dst] = srcForMove;
               if (hasConst[srcForMove])
               {
                  hasConst[dst] = 1;
                  constVal[dst] = constVal[srcForMove];
               }
            }
         }

         // Pass 2: Global backward liveness fixpoint & Dead Code Elimination
         const size_t nInst = block.code.size();
         std::vector<std::vector<uint8_t>> liveIn(nInst, std::vector<uint8_t>(numRegs, 0));
         std::vector<uint8_t> instLive(nInst, 0);

         auto markUses = [&](const ElemInstruction& inst, std::vector<uint8_t>& live)
         {
            auto add = [&](int r) { if (r >= 0 && r < numRegs) live[r] = 1; };
            switch (inst.op)
            {
               case ElemOpcode::OpLoadConst:
               case ElemOpcode::OpLoadP:
               case ElemOpcode::OpLoadN:
               case ElemOpcode::OpLoadUv:
               case ElemOpcode::OpLoadCd:
               case ElemOpcode::OpLoadIndex:
               case ElemOpcode::OpLoadCount:
               case ElemOpcode::OpLoadVar:
               case ElemOpcode::OpLoadAttrib:
               case ElemOpcode::OpLoadState:
               case ElemOpcode::OpLoadFrameVar:
               case ElemOpcode::OpReduceElementAttrib:
               case ElemOpcode::OpJump:
               case ElemOpcode::OpReturn:
                  break;
               case ElemOpcode::OpAdd:
               case ElemOpcode::OpSub:
               case ElemOpcode::OpMul:
               case ElemOpcode::OpDiv:
               case ElemOpcode::OpMod:
               case ElemOpcode::OpPow:
               case ElemOpcode::OpLess:
               case ElemOpcode::OpLessEqual:
               case ElemOpcode::OpGreater:
               case ElemOpcode::OpGreaterEqual:
               case ElemOpcode::OpEqual:
               case ElemOpcode::OpNotEqual:
               case ElemOpcode::OpLogicalAnd:
               case ElemOpcode::OpLogicalOr:
                  add(inst.src1);
                  add(inst.src2);
                  break;
               case ElemOpcode::OpNeg:
               case ElemOpcode::OpNot:
               case ElemOpcode::OpSwizzle:
               case ElemOpcode::OpLoadNeighbour:
               case ElemOpcode::OpStoreP:
               case ElemOpcode::OpStorePComp:
               case ElemOpcode::OpStoreN:
               case ElemOpcode::OpStoreNComp:
               case ElemOpcode::OpStoreUv:
               case ElemOpcode::OpStoreUvComp:
               case ElemOpcode::OpStoreCd:
               case ElemOpcode::OpStoreCdComp:
               case ElemOpcode::OpStoreAttrib:
               case ElemOpcode::OpStoreAttribComp:
               case ElemOpcode::OpStoreState:
               case ElemOpcode::OpStoreStateComp:
               case ElemOpcode::OpStoreFrameVar:
               case ElemOpcode::OpJumpIfFalse:
                  add(inst.src1);
                  break;
               case ElemOpcode::OpVecCtor:
               case ElemOpcode::OpCallBuiltin:
                  for (int r : inst.argRegs) add(r);
                  break;
            }
         };

         bool changed = true;
         std::vector<uint8_t> liveOut(numRegs, 0);
         int iterGuard = 0;
         while (changed && iterGuard++ < 32)
         {
            changed = false;
            for (size_t i = nInst; i-- > 0; )
            {
               const auto& inst = block.code[i];
               std::fill(liveOut.begin(), liveOut.end(), 0);
               if (inst.op == ElemOpcode::OpReturn)
               {
                  // No successors
               }
               else if (inst.op == ElemOpcode::OpJump)
               {
                  if (inst.jumpTarget >= 0 && (size_t)inst.jumpTarget < nInst)
                     liveOut = liveIn[(size_t)inst.jumpTarget];
               }
               else if (inst.op == ElemOpcode::OpJumpIfFalse)
               {
                  if (i + 1 < nInst)
                     liveOut = liveIn[i + 1];
                  if (inst.jumpTarget >= 0 && (size_t)inst.jumpTarget < nInst)
                  {
                     const auto& tLive = liveIn[(size_t)inst.jumpTarget];
                     for (int r = 0; r < numRegs; ++r) liveOut[r] |= tLive[r];
                  }
               }
               else if (i + 1 < nInst)
               {
                  liveOut = liveIn[i + 1];
               }

               bool isLive = InstHasSideEffect(inst.op) ||
                             (inst.dst >= 0 && inst.dst < numRegs && liveOut[inst.dst]);
               instLive[i] = isLive ? 1 : 0;

               if (isLive)
               {
                  if (InstWritesDst(inst.op) && inst.dst >= 0 && inst.dst < numRegs)
                     liveOut[inst.dst] = 0;
                  markUses(inst, liveOut);
               }

               if (liveOut != liveIn[i])
               {
                  liveIn[i] = liveOut;
                  changed = true;
               }
            }
         }

         // Compact dead instructions & remap jump targets
         std::vector<int> oldToNew(nInst + 1, -1);
         std::vector<ElemInstruction> compacted;
         compacted.reserve(nInst);
         for (size_t i = 0; i < nInst; ++i)
         {
            oldToNew[i] = (int)compacted.size();
            if (instLive[i])
               compacted.push_back(std::move(block.code[i]));
         }
         oldToNew[nInst] = (int)compacted.size();

         for (auto& inst : compacted)
         {
            if (inst.op == ElemOpcode::OpJump || inst.op == ElemOpcode::OpJumpIfFalse)
            {
               if (inst.jumpTarget >= 0 && (size_t)inst.jumpTarget <= nInst)
                  inst.jumpTarget = oldToNew[(size_t)inst.jumpTarget];
            }
         }
         block.code = std::move(compacted);
      }
   }

   bool EmitElementBytecode(const ElementIRProgram& ir, ElementProgram& outProgram, FieldError& outError)
   {
      outError.Clear();
      outProgram = ElementProgram{};
      outProgram.writeMask = ir.writeMask;
      outProgram.declaredAttribs = ir.declaredAttribs;
      outProgram.declaredParams = ir.declaredParams;
      outProgram.declaredStates = ir.declaredStates;
      outProgram.isTimeDependent = ir.isTimeDependent;

      // 1. Emit Prologue bytecode (Frame domain, runs once per cook)
      {
         CodeEmitter pe(outProgram.prologue, true);
         for (const auto& ds : ir.declaredStates)
            pe.stateNames.insert(ds.name);
         for (const auto& ds : ir.declaredStates)
         {
            if (ds.domain == Domain::Frame || ds.domain == Domain::Graph)
            {
               int reg = pe.AllocReg();
               ElemInstruction inst;
               inst.op = ElemOpcode::OpLoadVar;
               inst.dst = reg;
               inst.stringData = ds.name;
               inst.lanes = ds.lanes;
               pe.compiled.code.push_back(inst);
               pe.localRegs[ds.name] = reg;
            }
         }
         for (const auto& s : ir.prologue)
         {
            pe.EmitStmt(s);
         }
         ElemInstruction ret;
         ret.op = ElemOpcode::OpReturn;
         outProgram.prologue.code.push_back(ret);
      }

      // 2. Emit Element Loop bytecode (Element domain, runs per vertex)
      {
         CodeEmitter le(outProgram.loop, false);
         for (const auto& ds : ir.declaredStates)
            le.stateNames.insert(ds.name);
         for (const auto& ds : ir.declaredStates)
         {
            if (ds.domain == Domain::Element)
            {
               int reg = le.AllocReg();
               ElemInstruction inst;
               inst.op = ElemOpcode::OpLoadState;
               inst.dst = reg;
               inst.stringData = ds.name;
               inst.lanes = ds.lanes;
               le.compiled.code.push_back(inst);
               le.localRegs[ds.name] = reg;
            }
         }
         for (const auto& da : ir.declaredAttribs)
         {
            if (le.stateNames.count(da.first) || le.localRegs.count(da.first)) continue;
            const int lanes = FieldType::GetLanesForType(da.second);
            if (lanes <= 0) continue;
            int reg = le.AllocReg();
            ElemInstruction inst;
            inst.op = ElemOpcode::OpLoadAttrib;
            inst.dst = reg;
            inst.stringData = da.first;
            inst.lanes = lanes;
            le.compiled.code.push_back(inst);
            le.localRegs[da.first] = reg;
            le.localLanes[da.first] = lanes;
            le.attribNames.insert(da.first);
         }
         for (const auto& s : ir.elementLoop)
         {
            le.EmitStmt(s);
         }
         outProgram.neighbourBases = le.neighbourBases;
         ElemInstruction ret;
         ret.op = ElemOpcode::OpReturn;
         outProgram.loop.code.push_back(ret);
      }

      // 3. Emit PostLoop bytecode (Frame domain, but the value being computed
      // reads this cook's just-finished element loop output - e.g. any
      // top-level statement whose expression reduces an Element-domain local;
      // see FieldIR.cpp's postLoop partitioning). Runs once, using its own
      // independent register bank: a named value it needs from the ordinary
      // prologue (a param, `t`, or another hoisted frame local) still
      // resolves correctly because those are looked up BY NAME through
      // mFrameVars/env at runtime (OpLoadVar's loadByName), not by register
      // index, so starting register numbering over at 0 here is safe.
      {
         CodeEmitter ple(outProgram.postLoop, true);
         for (const auto& ds : ir.declaredStates)
            ple.stateNames.insert(ds.name);
         for (const auto& s : ir.postLoop)
         {
            ple.EmitStmt(s);
         }
         ElemInstruction ret;
         ret.op = ElemOpcode::OpReturn;
         outProgram.postLoop.code.push_back(ret);
      }

      OptimizeElementCode(outProgram.prologue);
      OptimizeElementCode(outProgram.loop);
      OptimizeElementCode(outProgram.postLoop);

      return true;
   }

   namespace
   {
      // ONE implementation of the element bytecode's builtins, shared by the prologue
      // interpreter and the per-element loop. They used to be two copies and they had
      // already drifted: the prologue knew only sin/cos/abs/sqrt/rand and silently
      // produced 0.0 for everything else. That was invisible only because a broken
      // pre-scan meant nothing was ever hoisted into the prologue. Every name
      // ValidateFunction (FieldIR.cpp) accepts must be handled here.
      void EvalElementBuiltin(const ElemInstruction& inst,
                              std::vector<VectorResult>& regs,
                              const ExecutionEnv& env)
      {
         VectorResult& dst = regs[inst.dst];
         dst.lanes = inst.lanes;

         const ElemBuiltin b = (inst.builtin != ElemBuiltin::None) ? inst.builtin : ResolveElemBuiltin(inst.stringData);
         const size_t nArgs = inst.argRegs.size();

         auto lane = [&](size_t a, int l) -> double {
            const VectorResult& r = regs[inst.argRegs[a]];
            return (a < inst.argLanes.size() && inst.argLanes[a] == 1) ? r.v[0] : r.v[l];
         };
         auto scalar = [&](size_t a) -> double { return regs[inst.argRegs[a]].v[0]; };

         switch (b)
         {
            case ElemBuiltin::Noise3:
            case ElemBuiltin::Noise4:
            case ElemBuiltin::Fbm:
            case ElemBuiltin::Voronoi3:
            case ElemBuiltin::Wave:
            case ElemBuiltin::Brick:
            case ElemBuiltin::Checker:
            case ElemBuiltin::Gradient:
            case ElemBuiltin::White:
            {
               double flat[8] = { 0 }, res[3] = { 0, 0, 0 };
               int n = 0;
               for (size_t a = 0; a < nArgs; ++a)
                  for (int l = 0; l < std::max(inst.argLanes[a], 1) && n < 8; ++l)
                     flat[n++] = regs[inst.argRegs[a]].v[l];
               EvalNoiseBuiltin(inst.stringData, flat, n, res);
               for (int l = 0; l < dst.lanes && l < 3; ++l)
                  dst.v[l] = res[l];
               return;
            }

            case ElemBuiltin::Rand:
            case ElemBuiltin::Sh:
            {
               double rMin = 0.0, rMax = 1.0, rSpeed = 1.0, rSeed = 0.0;
               if (nArgs == 1)
               {
                  rSpeed = scalar(0);
               }
               else if (nArgs >= 2)
               {
                  rMin = scalar(0);
                  rMax = scalar(1);
                  if (nArgs >= 3) rSpeed = scalar(2);
                  if (nArgs >= 4) rSeed = scalar(3);
               }
               const double v = (b == ElemBuiltin::Sh) ? Sh(rMin, rMax, rSpeed, rSeed, env.t)
                                                       : Rand(rMin, rMax, rSpeed, rSeed, env.t);
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = v;
               return;
            }

            case ElemBuiltin::If:
            {
               const double cond = scalar(0);
               for (int l = 0; l < inst.lanes; ++l)
                  dst.v[l] = (cond != 0.0) ? lane(1, l) : lane(2, l);
               return;
            }

            case ElemBuiltin::Length:
            {
               const VectorResult& a0 = regs[inst.argRegs[0]];
               const int n = std::max(1, std::min(4, (!inst.argLanes.empty()) ? inst.argLanes[0] : a0.lanes));
               double sum = 0.0;
               for (int l = 0; l < n; ++l) sum += a0.v[l] * a0.v[l];
               dst.lanes = 1;
               dst.v[0] = std::sqrt(sum);
               return;
            }

            case ElemBuiltin::Normalize:
            {
               const VectorResult& a0 = regs[inst.argRegs[0]];
               const int n = std::max(1, std::min(4, (!inst.argLanes.empty()) ? inst.argLanes[0] : a0.lanes));
               double sum = 0.0;
               for (int l = 0; l < n; ++l) sum += a0.v[l] * a0.v[l];
               const double len = std::sqrt(sum);
               dst.lanes = inst.lanes;
               if (len > 1e-20)
               {
                  const double invLen = 1.0 / len;
                  for (int l = 0; l < inst.lanes; ++l)
                     dst.v[l] = (l < n) ? a0.v[l] * invLen : 0.0;
               }
               else
               {
                  for (int l = 0; l < inst.lanes; ++l) dst.v[l] = 0.0;
               }
               return;
            }

            case ElemBuiltin::Distance:
            {
               const VectorResult& a0 = regs[inst.argRegs[0]];
               const VectorResult& a1 = regs[inst.argRegs[1]];
               const int n0 = std::max(1, std::min(4, (inst.argLanes.size() > 0) ? inst.argLanes[0] : a0.lanes));
               const int n1 = std::max(1, std::min(4, (inst.argLanes.size() > 1) ? inst.argLanes[1] : a1.lanes));
               const int n = std::max(n0, n1);
               double sum = 0.0;
               for (int l = 0; l < n; ++l)
               {
                  const double d = a0.v[l] - a1.v[l];
                  sum += d * d;
               }
               dst.lanes = 1;
               dst.v[0] = std::sqrt(sum);
               return;
            }

            case ElemBuiltin::Dot:
            {
               const VectorResult& a0 = regs[inst.argRegs[0]];
               const VectorResult& a1 = regs[inst.argRegs[1]];
               const int n0 = std::max(1, std::min(4, (inst.argLanes.size() > 0) ? inst.argLanes[0] : a0.lanes));
               const int n1 = std::max(1, std::min(4, (inst.argLanes.size() > 1) ? inst.argLanes[1] : a1.lanes));
               const int n = std::max(n0, n1);
               double sum = 0.0;
               for (int l = 0; l < n; ++l) sum += a0.v[l] * a1.v[l];
               dst.lanes = 1;
               dst.v[0] = sum;
               return;
            }

            case ElemBuiltin::Cross:
            {
               const VectorResult& a0 = regs[inst.argRegs[0]];
               const VectorResult& a1 = regs[inst.argRegs[1]];
               dst.lanes = 3;
               dst.v[0] = a0.v[1] * a1.v[2] - a0.v[2] * a1.v[1];
               dst.v[1] = a0.v[2] * a1.v[0] - a0.v[0] * a1.v[2];
               dst.v[2] = a0.v[0] * a1.v[1] - a0.v[1] * a1.v[0];
               return;
            }

            case ElemBuiltin::Sin:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::sin(lane(0, l));
               return;
            case ElemBuiltin::Cos:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::cos(lane(0, l));
               return;
            case ElemBuiltin::Tan:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::tan(lane(0, l));
               return;
            case ElemBuiltin::Tanh:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::tanh(lane(0, l));
               return;
            case ElemBuiltin::Abs:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::fabs(lane(0, l));
               return;
            case ElemBuiltin::Floor:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::floor(lane(0, l));
               return;
            case ElemBuiltin::Ceil:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::ceil(lane(0, l));
               return;
            case ElemBuiltin::Round:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::floor(lane(0, l) + 0.5);
               return;
            case ElemBuiltin::Sign:
               for (int l = 0; l < inst.lanes; ++l)
               {
                  const double x = lane(0, l);
                  dst.v[l] = (x > 0.0) ? 1.0 : ((x < 0.0) ? -1.0 : 0.0);
               }
               return;
            case ElemBuiltin::Exp:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = Rule::Exp(lane(0, l));
               return;
            case ElemBuiltin::Sqrt:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = Rule::Sqrt(lane(0, l));
               return;
            case ElemBuiltin::Log:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = Rule::Log(lane(0, l));
               return;
            case ElemBuiltin::Min:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::min(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Max:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = std::max(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Pow:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = Rule::Pow(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Mod:
            case ElemBuiltin::Fmod:
               for (int l = 0; l < inst.lanes; ++l)
               {
                  const double d = lane(1, l);
                  dst.v[l] = (d != 0.0) ? std::fmod(lane(0, l), d) : 0.0;
               }
               return;
            case ElemBuiltin::Step:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = (lane(1, l) < lane(0, l)) ? 0.0 : 1.0;
               return;
            case ElemBuiltin::Fract:
               for (int l = 0; l < inst.lanes; ++l)
               {
                  const double x = lane(0, l);
                  dst.v[l] = x - std::floor(x);
               }
               return;
            case ElemBuiltin::Atan2:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = Rule::Atan2(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Clamp:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = Rule::Clamp(lane(0, l), lane(1, l), lane(2, l));
               return;
            case ElemBuiltin::Lerp:
               for (int l = 0; l < inst.lanes; ++l)
               {
                  const double a = lane(0, l);
                  dst.v[l] = a + lane(2, l) * (lane(1, l) - a);
               }
               return;
            case ElemBuiltin::Smoothstep:
               for (int l = 0; l < inst.lanes; ++l)
               {
                  const double e0 = lane(0, l);
                  const double e1 = lane(1, l);
                  const double x = (e1 == e0) ? ((lane(2, l) < e0) ? 0.0 : 1.0)
                                              : std::max(0.0, std::min(1.0, (lane(2, l) - e0) / (e1 - e0)));
                  dst.v[l] = (e1 == e0) ? x : x * x * (3.0 - 2.0 * x);
               }
               return;
            case ElemBuiltin::PhaseBend:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Bend, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhasePinch:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Pinch, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhaseMirror:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Mirror, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhaseSkew:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Skew, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhaseFormant:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Formant, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::None:
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = 0.0;
               return;
         }
      }

      // Resolves a bare name that owns no element storage: the frame-domain reserved
      // words, then a hoisted prologue variable, then a param, then a sibling.
      // Returning 0.0 for `t` inside the element loop is exactly the bug that made
      // the Field Element node's default program flat.
      bool LoadEnvScalar(const std::string& name,
                         const ExecutionEnv& env,
                         size_t elementCount,
                         double& outValue)
      {
         if (name == "t") { outValue = env.t; return true; }
         if (name == "dt") { outValue = env.dt; return true; }
         if (name == "frame") { outValue = env.frame; return true; }
         if (name == "age") { outValue = env.age; return true; }
         if (name == "noteOn") { outValue = env.noteOn; return true; }
         if (name == "notePitch") { outValue = env.notePitch; return true; }
         if (name == "noteVel") { outValue = env.noteVel; return true; }
         if (name == "count") { outValue = (double)elementCount; return true; }
         if (env.params)
         {
            auto it = env.params->find(name);
            if (it != env.params->end()) { outValue = (double)it->second; return true; }
         }
         if (env.siblings)
         {
            auto it = env.siblings->find(name);
            if (it != env.siblings->end()) { outValue = (double)it->second; return true; }
         }
         if (name.rfind("brain.", 0) == 0 && Bci::IsBrainGlobalField(name.substr(6)))
         {
            outValue = (double)Bci::ReadBrainGlobal(name);
            return true;
         }
         outValue = 0.0;
         return false;
      }
   }

   // Applies one compound-assignment operator to a mesh lane. Every store opcode goes
   // through this: the hand-written chains used to disagree about which operators they
   // understood (`N /= x` and `Cd -= x` silently became plain assignment), which is the
   // same silent-wrong-answer bug class as a missing opcode.
   static inline void ApplyCompound(float& slot, ElemCompoundOp op, double val)
   {
      switch (op)
      {
         case ElemCompoundOp::Assign: slot = (float)val; break;
         case ElemCompoundOp::Add:    slot += (float)val; break;
         case ElemCompoundOp::Sub:    slot -= (float)val; break;
         case ElemCompoundOp::Mul:    slot *= (float)val; break;
         case ElemCompoundOp::Div:    if (val != 0.0) slot /= (float)val; break;
      }
   }

   bool ElementVM::ExecuteBlock(const ElementCompiledCode& block,
                                std::vector<VectorResult>& regs,
                                const ExecutionEnv& env,
                                const ElementExecContext& ctx,
                                bool& outRanAnInstruction,
                                std::string& outError)
   {
      const auto& code = block.code;
      const auto& consts = block.constants;
      const size_t ei = ctx.index;

      // An element-only opcode outside the element loop means the rate partition put an
      // element statement in the frame prologue - a compiler bug, not a runtime state.
      // It is reported instead of skipped: falling through `default: break` and leaving
      // the destination register at 0 is exactly how the prologue came to be missing
      // every comparison, logical, unary and branch opcode without anyone noticing.
      auto requireElement = [&](const char* opName) -> bool
      {
         if (ctx.inElementLoop) return true;
         if (outError.empty())
            outError = std::string("internal: element opcode '") + opName + "' reached the frame prologue";
         return false;
      };

      // One name-resolution order for both banks: state cell, then element attrib, then
      // a value hoisted into the prologue, then the frame-domain environment.
      auto loadByName = [&](const ElemInstruction& inst, size_t pcIdx)
      {
         VectorResult& dst = regs[inst.dst];

         // In the element loop the first element resolves the name and records where it
         // lives; later elements skip the string-keyed lookups.
         ElementLoadBind* bind = (ctx.inElementLoop && ctx.binds != nullptr) ? &ctx.binds[pcIdx] : nullptr;
         if (bind != nullptr && bind->kind != ElementLoadBind::Unresolved)
         {
            switch (bind->kind)
            {
               case ElementLoadBind::ElementCell:
                  dst.lanes = bind->lanes;
                  for (int l = 0; l < bind->lanes; ++l)
                  {
                     const std::vector<float>* laneVec = bind->lane[l];
                     dst.v[l] = (laneVec && ei < laneVec->size()) ? (*laneVec)[ei] : 0.0;
                  }
                  return;
               case ElementLoadBind::FrameCell:
                  dst.lanes = bind->lanes;
                  for (int l = 0; l < bind->lanes; ++l)
                     dst.v[l] = bind->frame[l] ? *bind->frame[l] : 0.0;
                  return;
               case ElementLoadBind::Attrib:
                  dst.lanes = bind->lanes;
                  for (int l = 0; l < bind->lanes; ++l)
                     dst.v[l] = bind->lane[l] ? (*bind->lane[l])[ei] : 0.0;
                  return;
               case ElementLoadBind::FrameVar:
                  dst = *bind->frameVar;
                  return;
               case ElementLoadBind::EnvScalar:
                  dst.lanes = 1;
                  dst.v[0] = bind->scalar;
                  return;
               default:
                  break;
            }
         }

         if (env.state && env.state->HasCell(inst.stringData))
         {
            const auto* cell = env.state->FindCell(inst.stringData);
            if (cell)
            {
               dst.lanes = cell->lanes;
               if (bind != nullptr)
               {
                  bind->lanes = cell->lanes;
                  bind->kind = cell->domain == Domain::Element ? ElementLoadBind::ElementCell : ElementLoadBind::FrameCell;
               }
               for (int l = 0; l < cell->lanes; ++l)
               {
                  if (cell->domain == Domain::Element && ctx.inElementLoop)
                  {
                     auto* laneVec = env.state->GetElementLane((size_t)(cell->slotOffset + l));
                     if (bind != nullptr && l < 4)
                        bind->lane[l] = laneVec;
                     dst.v[l] = (laneVec && ei < laneVec->size()) ? (*laneVec)[ei] : 0.0;
                  }
                  else
                  {
                     const float* fVal = env.state->GetFrameValue((size_t)(cell->slotOffset + l));
                     if (bind != nullptr && l < 4)
                        bind->frame[l] = fVal;
                     dst.v[l] = fVal ? *fVal : 0.0;
                  }
               }
               return;
            }
         }

         if (ctx.inElementLoop && ctx.store && ctx.store->HasAttrib(inst.stringData))
         {
            int lanes = inst.lanes;
            dst.lanes = lanes;
            if (bind != nullptr)
            {
               bind->kind = ElementLoadBind::Attrib;
               bind->lanes = lanes;
            }
            for (int l = 0; l < lanes; ++l)
            {
               auto laneVec = ctx.store->GetAttribLane(inst.stringData, l);
               if (bind != nullptr && l < 4)
                  bind->lane[l] = laneVec;
               dst.v[l] = laneVec ? (*laneVec)[ei] : 0.0;
            }
            return;
         }

         auto it = mFrameVars.find(inst.stringData);
         if (it != mFrameVars.end())
         {
            if (bind != nullptr)
            {
               bind->kind = ElementLoadBind::FrameVar;
               bind->frameVar = &it->second;
            }
            dst = it->second;
            return;
         }

         // A name that resolves nowhere is rejected at IR lowering as undeclared; the
         // 0.0 here is only the residual for a forward reference, which by construction
         // has no value yet.
         double val = 0.0;
         LoadEnvScalar(inst.stringData, env, ctx.count, val);
         dst.lanes = 1;
         dst.v[0] = val;
         // Cacheable only when nothing in the loop can start defining a frame variable of this name.
         if (bind != nullptr && ctx.bindEnvScalars)
         {
            bind->kind = ElementLoadBind::EnvScalar;
            bind->scalar = val;
         }
      };

      size_t pc = 0;
      while (pc < code.size())
      {
         const ElemInstruction& inst = code[pc];
         if (inst.op == ElemOpcode::OpReturn)
            break;
         outRanAnInstruction = true;

         switch (inst.op)
         {
            case ElemOpcode::OpLoadConst:
            {
               const ConstantVector& cv = consts[inst.src1];
               regs[inst.dst].lanes = cv.lanes;
               for (int i = 0; i < cv.lanes; ++i)
                  regs[inst.dst].v[i] = cv.v[i];
               break;
            }

            case ElemOpcode::OpLoadVar:
            case ElemOpcode::OpLoadAttrib:
            case ElemOpcode::OpLoadState:
            case ElemOpcode::OpLoadFrameVar:
               loadByName(inst, pc);
               break;

            case ElemOpcode::OpStoreFrameVar:
            {
               mFrameVars[inst.stringData] = regs[inst.src1];
               if (env.state && env.state->HasCell(inst.stringData))
               {
                  const auto* cell = env.state->FindCell(inst.stringData);
                  if (cell)
                  {
                     const auto& src = regs[inst.src1];
                     for (int l = 0; l < cell->lanes; ++l)
                     {
                        float* fVal = env.state->GetFrameValue((size_t)(cell->slotOffset + l));
                        if (fVal)
                        {
                           double val = (cell->lanes == 1 || src.lanes == 1) ? src.v[0] : src.v[l];
                           *fVal = (float)val;
                        }
                     }
                  }
               }
               break;
            }

            case ElemOpcode::OpLoadP:
            case ElemOpcode::OpLoadN:
            case ElemOpcode::OpLoadUv:
            case ElemOpcode::OpLoadCd:
            {
               if (!requireElement("load builtin attribute")) return false;
               VectorResult& dst = regs[inst.dst];
               if (inst.op == ElemOpcode::OpLoadP)
               {
                  dst.lanes = 3;
                  dst.v[0] = ctx.px[ei]; dst.v[1] = ctx.py[ei]; dst.v[2] = ctx.pz[ei];
               }
               else if (inst.op == ElemOpcode::OpLoadN)
               {
                  dst.lanes = 3;
                  dst.v[0] = ctx.nx[ei]; dst.v[1] = ctx.ny[ei]; dst.v[2] = ctx.nz[ei];
               }
               else if (inst.op == ElemOpcode::OpLoadUv)
               {
                  dst.lanes = 2;
                  dst.v[0] = ctx.u[ei]; dst.v[1] = ctx.v[ei];
               }
               else
               {
                  dst.lanes = 3;
                  dst.v[0] = ctx.cr[ei]; dst.v[1] = ctx.cg[ei]; dst.v[2] = ctx.cb[ei];
               }
               break;
            }

            case ElemOpcode::OpStoreP:
            case ElemOpcode::OpStoreN:
            case ElemOpcode::OpStoreUv:
            case ElemOpcode::OpStoreCd:
            {
               if (!requireElement("store builtin attribute")) return false;
               float* comps[3] = { nullptr, nullptr, nullptr };
               int n = 3;
               if (inst.op == ElemOpcode::OpStoreP) { comps[0] = &ctx.px[ei]; comps[1] = &ctx.py[ei]; comps[2] = &ctx.pz[ei]; }
               else if (inst.op == ElemOpcode::OpStoreN) { comps[0] = &ctx.nx[ei]; comps[1] = &ctx.ny[ei]; comps[2] = &ctx.nz[ei]; }
               else if (inst.op == ElemOpcode::OpStoreUv) { comps[0] = &ctx.u[ei]; comps[1] = &ctx.v[ei]; n = 2; }
               else { comps[0] = &ctx.cr[ei]; comps[1] = &ctx.cg[ei]; comps[2] = &ctx.cb[ei]; }

               const auto& src = regs[inst.src1];
               for (int l = 0; l < n; ++l)
                  ApplyCompound(*comps[l], inst.compoundOp, (inst.src1Lanes == 1) ? src.v[0] : src.v[l]);
               break;
            }

            case ElemOpcode::OpStorePComp:
            case ElemOpcode::OpStoreNComp:
            case ElemOpcode::OpStoreUvComp:
            case ElemOpcode::OpStoreCdComp:
            {
               if (!requireElement("store builtin attribute component")) return false;
               float* comps[3] = { nullptr, nullptr, nullptr };
               if (inst.op == ElemOpcode::OpStorePComp) { comps[0] = &ctx.px[ei]; comps[1] = &ctx.py[ei]; comps[2] = &ctx.pz[ei]; }
               else if (inst.op == ElemOpcode::OpStoreNComp) { comps[0] = &ctx.nx[ei]; comps[1] = &ctx.ny[ei]; comps[2] = &ctx.nz[ei]; }
               else if (inst.op == ElemOpcode::OpStoreUvComp) { comps[0] = &ctx.u[ei]; comps[1] = &ctx.v[ei]; }
               else { comps[0] = &ctx.cr[ei]; comps[1] = &ctx.cg[ei]; comps[2] = &ctx.cb[ei]; }

               const auto& src = regs[inst.src1];
               for (int k = 0; k < inst.swizzleCount; ++k)
               {
                  int idx = inst.swizzleIndices[k];
                  if (idx < 0 || idx > 2 || comps[idx] == nullptr) continue;
                  ApplyCompound(*comps[idx], inst.compoundOp, (inst.swizzleCount == 1) ? src.v[0] : src.v[k]);
               }
               break;
            }

            case ElemOpcode::OpLoadNeighbour:
            {
               if (!requireElement("neighbour read")) return false;
               VectorResult& dst = regs[inst.dst];
               dst.lanes = inst.lanes;

               // Clamped, per the OPEN-B decision: element 0 asking for i-1 sees
               // itself rather than wrapping to the far end of the mesh, so an
               // open chain behaves like an open chain instead of a torus.
               long long k = (long long)std::llround(regs[inst.src1].v[0]);
               if (k < 0) k = 0;
               if (ctx.count > 0 && (size_t)k >= ctx.count) k = (long long)ctx.count - 1;

               ElementLoadBind* bind = (ctx.inElementLoop && ctx.binds != nullptr) ? &ctx.binds[pc] : nullptr;
               if (bind != nullptr && bind->kind == ElementLoadBind::NeighbourSnap)
               {
                  for (int l = 0; l < inst.lanes; ++l)
                  {
                     const std::vector<float>* laneVec = bind->lane[l];
                     dst.v[l] = (laneVec && (size_t)k < laneVec->size()) ? (double)(*laneVec)[(size_t)k] : 0.0;
                  }
                  break;
               }

               auto snap = mNeighbourSnapshot.find(inst.stringData);
               if (bind != nullptr)
               {
                  bind->kind = ElementLoadBind::NeighbourSnap;
                  bind->lanes = inst.lanes;
                  for (int l = 0; l < 4; ++l) bind->lane[l] = nullptr;
               }
               for (int l = 0; l < inst.lanes; ++l)
               {
                  double val = 0.0;
                  if (snap != mNeighbourSnapshot.end() && l < (int)snap->second.size())
                  {
                     const std::vector<float>& lane = snap->second[l];
                     if (bind != nullptr && l < 4) bind->lane[l] = &lane;
                     if ((size_t)k < lane.size()) val = (double)lane[(size_t)k];
                  }
                  dst.v[l] = val;
               }
               break;
            }

            case ElemOpcode::OpLoadIndex:
            {
               if (!requireElement("index")) return false;
               regs[inst.dst].lanes = 1;
               regs[inst.dst].v[0] = (double)ei;
               break;
            }

            case ElemOpcode::OpLoadCount:
            {
               regs[inst.dst].lanes = 1;
               regs[inst.dst].v[0] = (double)ctx.count;
               break;
            }

            case ElemOpcode::OpStoreAttrib:
            case ElemOpcode::OpStoreAttribComp:
            case ElemOpcode::OpStoreState:
            case ElemOpcode::OpStoreStateComp:
            {
               const bool isComp = (inst.op == ElemOpcode::OpStoreAttribComp ||
                                    inst.op == ElemOpcode::OpStoreStateComp);
               const auto& src = regs[inst.src1];
               ElementLoadBind* bind = (ctx.inElementLoop && ctx.binds != nullptr) ? &ctx.binds[pc] : nullptr;

               if (bind != nullptr && bind->kind != ElementLoadBind::Unresolved)
               {
                  if (bind->kind == ElementLoadBind::StoreElementCell)
                  {
                     const int n = isComp ? inst.swizzleCount : bind->lanes;
                     for (int k = 0; k < n; ++k)
                     {
                        const int slot = isComp ? inst.swizzleIndices[k] : k;
                        const double val = isComp
                           ? ((inst.swizzleCount == 1) ? src.v[0] : src.v[k])
                           : ((bind->lanes == 1 || inst.src1Lanes == 1) ? src.v[0] : src.v[k]);
                        if (slot < 4 && bind->mutLane[slot] && ei < bind->mutLaneSize[slot])
                           ApplyCompound(bind->mutLane[slot][ei], inst.compoundOp, val);
                     }
                  }
                  else if (bind->kind == ElementLoadBind::StoreFrameCell)
                  {
                     const int n = isComp ? inst.swizzleCount : bind->lanes;
                     for (int k = 0; k < n; ++k)
                     {
                        const int slot = isComp ? inst.swizzleIndices[k] : k;
                        const double val = isComp
                           ? ((inst.swizzleCount == 1) ? src.v[0] : src.v[k])
                           : ((bind->lanes == 1 || inst.src1Lanes == 1) ? src.v[0] : src.v[k]);
                        if (slot < 4 && bind->mutFrame[slot])
                           ApplyCompound(*bind->mutFrame[slot], inst.compoundOp, val);
                     }
                  }
                  else if (bind->kind == ElementLoadBind::StoreAttrib)
                  {
                     const int n = isComp ? inst.swizzleCount : inst.lanes;
                     for (int k = 0; k < n; ++k)
                     {
                        const int slot = isComp ? inst.swizzleIndices[k] : k;
                        if (slot >= 4 || !bind->mutLane[slot]) continue;
                        const double val = isComp
                           ? ((inst.swizzleCount == 1) ? src.v[0] : src.v[k])
                           : ((src.lanes == 1) ? src.v[0] : src.v[k]);
                        ApplyCompound(bind->mutLane[slot][ei], inst.compoundOp, val);
                     }
                  }
                  break;
               }

               const bool isState = (inst.op == ElemOpcode::OpStoreState ||
                                     inst.op == ElemOpcode::OpStoreStateComp);

               std::string name = inst.stringData;
               ElemCompoundOp op = inst.compoundOp;
               if (!isState)
               {
                  size_t colon = inst.stringData.find(':');
                  if (colon != std::string::npos)
                  {
                     name = inst.stringData.substr(0, colon);
                     if (op == ElemCompoundOp::Assign && colon + 1 < inst.stringData.size())
                        op = ResolveCompoundOp(inst.stringData.substr(colon + 1));
                  }
               }

               if (env.state && env.state->HasCell(name))
               {
                  const auto* cell = env.state->FindCell(name);
                  if (cell)
                  {
                     if (bind != nullptr)
                     {
                        bind->lanes = cell->lanes;
                        bind->kind = (cell->domain == Domain::Element)
                           ? ElementLoadBind::StoreElementCell
                           : ElementLoadBind::StoreFrameCell;
                        for (int l = 0; l < cell->lanes && l < 4; ++l)
                        {
                           if (cell->domain == Domain::Element)
                           {
                              auto* lv = env.state->GetElementLane((size_t)(cell->slotOffset + l));
                              bind->mutLane[l] = lv ? lv->data() : nullptr;
                              bind->mutLaneSize[l] = lv ? lv->size() : 0;
                           }
                           else
                           {
                              bind->mutFrame[l] = env.state->GetFrameValue((size_t)(cell->slotOffset + l));
                           }
                        }
                     }
                     int n = isComp ? inst.swizzleCount : cell->lanes;
                     for (int k = 0; k < n; ++k)
                     {
                        int slot = isComp ? inst.swizzleIndices[k] : k;
                        double val;
                        if (isComp) val = (inst.swizzleCount == 1) ? src.v[0] : src.v[k];
                        else val = (cell->lanes == 1 || inst.src1Lanes == 1) ? src.v[0] : src.v[k];

                        if (cell->domain == Domain::Element)
                        {
                           if (!requireElement("store to element state cell")) return false;
                           auto* laneVec = env.state->GetElementLane((size_t)(cell->slotOffset + slot));
                           if (laneVec && ei < laneVec->size())
                              ApplyCompound((*laneVec)[ei], op, val);
                        }
                        else
                        {
                           float* fVal = env.state->GetFrameValue((size_t)(cell->slotOffset + slot));
                           if (fVal) ApplyCompound(*fVal, op, val);
                        }
                     }
                  }
                  break;
               }

               if (ctx.store && ctx.store->HasAttrib(name))
               {
                  if (!requireElement("store to element attrib")) return false;
                  if (bind != nullptr)
                  {
                     bind->kind = ElementLoadBind::StoreAttrib;
                     bind->lanes = inst.lanes;
                     for (int l = 0; l < 4; ++l)
                     {
                        auto* lv = ctx.store->GetAttribLane(name, l);
                        bind->mutLane[l] = lv ? lv->data() : nullptr;
                        bind->mutLaneSize[l] = lv ? lv->size() : 0;
                     }
                  }
                  int n = isComp ? inst.swizzleCount : inst.lanes;
                  for (int k = 0; k < n; ++k)
                  {
                     int slot = isComp ? inst.swizzleIndices[k] : k;
                     auto laneVec = ctx.store->GetAttribLane(name, slot);
                     if (!laneVec) continue;
                     double val;
                     if (isComp) val = (inst.swizzleCount == 1) ? src.v[0] : src.v[k];
                     else val = (src.lanes == 1) ? src.v[0] : src.v[k];
                     ApplyCompound((*laneVec)[ei], op, val);
                  }
                  break;
               }

               if (bind != nullptr)
                  bind->kind = ElementLoadBind::StoreNone;
               break;
            }

            case ElemOpcode::OpReduceElementAttrib:
            {
               outRanAnInstruction = true;
               const std::string& name = inst.stringData;
               const std::string& opName = inst.stringData2;
               ReduceOpKind opKind = ParseReduceOpKind(opName);
               auto& dst = regs[inst.dst];
               dst.lanes = inst.lanes;

               if (!ctx.store || ctx.count == 0)
               {
                  for (int l = 0; l < inst.lanes; ++l) dst.v[l] = 0.0;
                  break;
               }

               const float* lanePtrs[4] = { nullptr, nullptr, nullptr, nullptr };
               if (name == "P")
               {
                  if (ctx.store->Px().size() >= ctx.count) lanePtrs[0] = ctx.store->Px().data();
                  if (ctx.store->Py().size() >= ctx.count) lanePtrs[1] = ctx.store->Py().data();
                  if (ctx.store->Pz().size() >= ctx.count) lanePtrs[2] = ctx.store->Pz().data();
               }
               else if (name == "N")
               {
                  if (ctx.store->Nx().size() >= ctx.count) lanePtrs[0] = ctx.store->Nx().data();
                  if (ctx.store->Ny().size() >= ctx.count) lanePtrs[1] = ctx.store->Ny().data();
                  if (ctx.store->Nz().size() >= ctx.count) lanePtrs[2] = ctx.store->Nz().data();
               }
               else if (name == "uv")
               {
                  if (ctx.store->U().size() >= ctx.count) lanePtrs[0] = ctx.store->U().data();
                  if (ctx.store->V().size() >= ctx.count) lanePtrs[1] = ctx.store->V().data();
               }
               else if (name == "Cd")
               {
                  if (ctx.store->Cr().size() >= ctx.count) lanePtrs[0] = ctx.store->Cr().data();
                  if (ctx.store->Cg().size() >= ctx.count) lanePtrs[1] = ctx.store->Cg().data();
                  if (ctx.store->Cb().size() >= ctx.count) lanePtrs[2] = ctx.store->Cb().data();
               }
               else
               {
                  for (int l = 0; l < inst.lanes; ++l)
                  {
                     const auto* lVec = ctx.store->GetAttribLane(name, l);
                     if (lVec && lVec->size() >= ctx.count)
                        lanePtrs[l] = lVec->data();
                  }
               }

               for (int l = 0; l < inst.lanes; ++l)
               {
                  if (lanePtrs[l])
                  {
                     switch (opKind)
                     {
                        case ReduceOpKind::Sum:
                           dst.v[l] = ReduceSum(lanePtrs[l], ctx.count);
                           break;
                        case ReduceOpKind::Mean:
                           dst.v[l] = ReduceMean(lanePtrs[l], ctx.count);
                           break;
                        case ReduceOpKind::Rms:
                           dst.v[l] = ReduceRms(lanePtrs[l], ctx.count);
                           break;
                        case ReduceOpKind::Min:
                           dst.v[l] = ReduceMin(lanePtrs[l], ctx.count);
                           break;
                        case ReduceOpKind::Max:
                           dst.v[l] = ReduceMax(lanePtrs[l], ctx.count);
                           break;
                        default:
                           dst.v[l] = 0.0;
                           break;
                     }
                  }
                  else
                  {
                     dst.v[l] = 0.0;
                  }
               }
               break;
            }

            case ElemOpcode::OpAdd:
            case ElemOpcode::OpSub:
            case ElemOpcode::OpMul:
            case ElemOpcode::OpDiv:
            case ElemOpcode::OpMod:
            case ElemOpcode::OpPow:
            {
               const auto& r1 = regs[inst.src1];
               const auto& r2 = regs[inst.src2];
               auto& dst = regs[inst.dst];
               dst.lanes = inst.lanes;

               for (int l = 0; l < inst.lanes; ++l)
               {
                  double v1 = (inst.src1Lanes == 1) ? r1.v[0] : r1.v[l];
                  double v2 = (inst.src2Lanes == 1) ? r2.v[0] : r2.v[l];
                  double res = 0.0;

                  if (inst.op == ElemOpcode::OpAdd) res = v1 + v2;
                  else if (inst.op == ElemOpcode::OpSub) res = v1 - v2;
                  else if (inst.op == ElemOpcode::OpMul) res = v1 * v2;
                  else if (inst.op == ElemOpcode::OpDiv) res = (v2 != 0.0) ? (v1 / v2) : 0.0;
                  else if (inst.op == ElemOpcode::OpMod) res = (v2 != 0.0) ? std::fmod(v1, v2) : 0.0;
                  else if (inst.op == ElemOpcode::OpPow) res = Rule::Pow(v1, v2);

                  dst.v[l] = res;
               }
               break;
            }

            case ElemOpcode::OpLess:
            case ElemOpcode::OpLessEqual:
            case ElemOpcode::OpGreater:
            case ElemOpcode::OpGreaterEqual:
            case ElemOpcode::OpEqual:
            case ElemOpcode::OpNotEqual:
            {
               double v1 = regs[inst.src1].v[0];
               double v2 = regs[inst.src2].v[0];
               bool res = false;
               if (inst.op == ElemOpcode::OpLess) res = (v1 < v2);
               else if (inst.op == ElemOpcode::OpLessEqual) res = (v1 <= v2);
               else if (inst.op == ElemOpcode::OpGreater) res = (v1 > v2);
               else if (inst.op == ElemOpcode::OpGreaterEqual) res = (v1 >= v2);
               else if (inst.op == ElemOpcode::OpEqual) res = (v1 == v2);
               else if (inst.op == ElemOpcode::OpNotEqual) res = (v1 != v2);

               regs[inst.dst].lanes = 1;
               regs[inst.dst].v[0] = res ? 1.0 : 0.0;
               break;
            }

            case ElemOpcode::OpLogicalAnd:
            case ElemOpcode::OpLogicalOr:
            {
               double v1 = regs[inst.src1].v[0];
               double v2 = regs[inst.src2].v[0];
               bool res = (inst.op == ElemOpcode::OpLogicalAnd) ? (v1 != 0.0 && v2 != 0.0)
                                                                : (v1 != 0.0 || v2 != 0.0);
               regs[inst.dst].lanes = 1;
               regs[inst.dst].v[0] = res ? 1.0 : 0.0;
               break;
            }

            case ElemOpcode::OpNeg:
            {
               const auto& src = regs[inst.src1];
               auto& dst = regs[inst.dst];
               dst.lanes = inst.lanes;
               for (int l = 0; l < inst.lanes; ++l) dst.v[l] = -src.v[l];
               break;
            }

            case ElemOpcode::OpNot:
            {
               double v = regs[inst.src1].v[0];
               regs[inst.dst].lanes = 1;
               regs[inst.dst].v[0] = (v == 0.0) ? 1.0 : 0.0;
               break;
            }

            case ElemOpcode::OpCallBuiltin:
               EvalElementBuiltin(inst, regs, env);
               break;

            case ElemOpcode::OpVecCtor:
            {
               auto& dst = regs[inst.dst];
               dst.lanes = inst.lanes;
               if (inst.argRegs.size() == 1 && inst.argLanes[0] == 1)
               {
                  double s = regs[inst.argRegs[0]].v[0];
                  for (int l = 0; l < inst.lanes; ++l) dst.v[l] = s;
               }
               else
               {
                  int outIdx = 0;
                  for (size_t a = 0; a < inst.argRegs.size(); ++a)
                  {
                     const auto& arg = regs[inst.argRegs[a]];
                     for (int l = 0; l < inst.argLanes[a] && outIdx < inst.lanes; ++l)
                        dst.v[outIdx++] = arg.v[l];
                  }
               }
               break;
            }

            case ElemOpcode::OpSwizzle:
            {
               const auto& src = regs[inst.src1];
               auto& dst = regs[inst.dst];
               dst.lanes = inst.lanes;
               for (int l = 0; l < inst.lanes; ++l)
                  dst.v[l] = src.v[inst.swizzleIndices[l]];
               break;
            }

            case ElemOpcode::OpJumpIfFalse:
            {
               if (regs[inst.src1].v[0] == 0.0)
               {
                  pc = (size_t)inst.jumpTarget;
                  continue;
               }
               break;
            }

            case ElemOpcode::OpJump:
               pc = (size_t)inst.jumpTarget;
               continue;

            case ElemOpcode::OpReturn:
               break;

            // No `default:` on purpose. Every ElemOpcode is named above, so adding one
            // to the enum without teaching this switch is a -Wswitch compile error
            // rather than a register that silently stays 0.
         }
         pc++;
      }

      return true;
   }

   namespace
   {
      // Phase 3: Compact 24-byte POD instruction stream for the element loop.
      // Lowered once per cook (microseconds) from prog.loop after resolving all
      // per-cook pointers and hoisting single-def loop-invariant loads (constants,
      // count, params, env scalars, frame vars, frame state cells) out of the
      // per-element loop. Preserves exact double semantics (bit-exact with Phase 0).
      enum class FastOp : uint8_t
      {
         LoadConst,
         LoadP,
         LoadN,
         LoadUv,
         LoadCd,
         LoadIndex,
         LoadCount,
         LoadRawElem,       // bindIdx -> readPtr[0..lanes-1][ei]
         LoadNeighbourRaw,  // bindIdx -> readPtr[0..lanes-1][clamp(llround(a0))]
         StoreP,
         StorePComp,
         StoreN,
         StoreNComp,
         StoreUv,
         StoreUvComp,
         StoreCd,
         StoreCdComp,
         StoreRawElem,      // bindIdx -> writePtr[0..lanes-1][ei]
         StoreRawElemComp,
         StoreRawFrame,
         StoreRawFrameComp,
         Add1,
         Sub1,
         Mul1,
         Div1,
         AddN,
         SubN,
         MulN,
         DivN,
         Mod,
         Pow,
         Less,
         LessEqual,
         Greater,
         GreaterEqual,
         Equal,
         NotEqual,
         LogicalAnd,
         LogicalOr,
         Neg,
         Not,
         Swizzle,
         VecCtor,
         CallBuiltin,
         JumpIfFalse,
         Jump,
         Return
      };

      struct FastInst
      {
         FastOp op = FastOp::Return;
         uint8_t sub = 0;       // ElemBuiltin / ElemCompoundOp / swizzleCount
         uint8_t lanes = 1;
         uint8_t argCount = 0;
         uint16_t dst = 0;
         uint16_t a0 = 0;
         uint16_t a1 = 0;
         uint16_t a2 = 0;
         uint16_t a3 = 0;
         uint8_t l0 = 1;
         uint8_t l1 = 1;
         uint8_t swz[4] = { 0, 1, 2, 3 }; // swizzleIndices or argLanes[0..3]
      };

      struct FastBind
      {
         const float* rPtr[4] = { nullptr, nullptr, nullptr, nullptr };
         float* wPtr[4] = { nullptr, nullptr, nullptr, nullptr };
         size_t size[4] = { 0, 0, 0, 0 };
         int lanes = 0;
         bool allFullCount = false;
      };

      static inline void EvalFastBuiltin(const FastInst& fi,
                                         VectorResult* __restrict regs,
                                         const ExecutionEnv& env,
                                         const std::string* noiseName)
      {
         VectorResult& dst = regs[fi.dst];
         const int lanes = fi.lanes;
         dst.lanes = lanes;
         const ElemBuiltin b = (ElemBuiltin)fi.sub;
         const uint16_t argR[4] = { fi.a0, fi.a1, fi.a2, fi.a3 };

         auto lane = [&](int a, int l) -> double {
            const VectorResult& r = regs[argR[a]];
            return (fi.swz[a] == 1) ? r.v[0] : r.v[l];
         };

         switch (b)
         {
            case ElemBuiltin::Sin:
               if (lanes == 1) { dst.v[0] = std::sin(regs[fi.a0].v[0]); return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::sin(lane(0, l));
               return;
            case ElemBuiltin::Cos:
               if (lanes == 1) { dst.v[0] = std::cos(regs[fi.a0].v[0]); return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::cos(lane(0, l));
               return;
            case ElemBuiltin::Abs:
               if (lanes == 1) { dst.v[0] = std::fabs(regs[fi.a0].v[0]); return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::fabs(lane(0, l));
               return;
            case ElemBuiltin::Min:
               if (lanes == 1) { dst.v[0] = std::min(regs[fi.a0].v[0], regs[fi.a1].v[0]); return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::min(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Max:
               if (lanes == 1) { dst.v[0] = std::max(regs[fi.a0].v[0], regs[fi.a1].v[0]); return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::max(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Clamp:
               if (lanes == 1) { dst.v[0] = Rule::Clamp(regs[fi.a0].v[0], regs[fi.a1].v[0], regs[fi.a2].v[0]); return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = Rule::Clamp(lane(0, l), lane(1, l), lane(2, l));
               return;
            case ElemBuiltin::Lerp:
               if (lanes == 1)
               {
                  const double a = regs[fi.a0].v[0];
                  dst.v[0] = a + regs[fi.a2].v[0] * (regs[fi.a1].v[0] - a);
                  return;
               }
               for (int l = 0; l < lanes; ++l)
               {
                  const double a = lane(0, l);
                  dst.v[l] = a + lane(2, l) * (lane(1, l) - a);
               }
               return;
            case ElemBuiltin::Step:
               if (lanes == 1) { dst.v[0] = (regs[fi.a1].v[0] < regs[fi.a0].v[0]) ? 0.0 : 1.0; return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = (lane(1, l) < lane(0, l)) ? 0.0 : 1.0;
               return;
            case ElemBuiltin::Smoothstep:
               for (int l = 0; l < lanes; ++l)
               {
                  const double e0 = lane(0, l);
                  const double e1 = lane(1, l);
                  const double x = (e1 == e0) ? ((lane(2, l) < e0) ? 0.0 : 1.0)
                                              : std::max(0.0, std::min(1.0, (lane(2, l) - e0) / (e1 - e0)));
                  dst.v[l] = (e1 == e0) ? x : x * x * (3.0 - 2.0 * x);
               }
               return;
            case ElemBuiltin::If:
            {
               const double cond = regs[fi.a0].v[0];
               if (lanes == 1) { dst.v[0] = (cond != 0.0) ? regs[fi.a1].v[0] : regs[fi.a2].v[0]; return; }
               for (int l = 0; l < lanes; ++l) dst.v[l] = (cond != 0.0) ? lane(1, l) : lane(2, l);
               return;
            }
            case ElemBuiltin::Length:
            {
               const VectorResult& a0 = regs[fi.a0];
               const int n = std::max(1, std::min(4, (int)fi.swz[0]));
               double sum = 0.0;
               for (int l = 0; l < n; ++l) sum += a0.v[l] * a0.v[l];
               dst.lanes = 1;
               dst.v[0] = std::sqrt(sum);
               return;
            }
            case ElemBuiltin::Normalize:
            {
               const VectorResult& a0 = regs[fi.a0];
               const int n = std::max(1, std::min(4, (int)fi.swz[0]));
               double sum = 0.0;
               for (int l = 0; l < n; ++l) sum += a0.v[l] * a0.v[l];
               const double len = std::sqrt(sum);
               if (len > 1e-20)
               {
                  const double invLen = 1.0 / len;
                  for (int l = 0; l < lanes; ++l) dst.v[l] = (l < n) ? a0.v[l] * invLen : 0.0;
               }
               else
               {
                  for (int l = 0; l < lanes; ++l) dst.v[l] = 0.0;
               }
               return;
            }
            case ElemBuiltin::Distance:
            {
               const VectorResult& a0 = regs[fi.a0];
               const VectorResult& a1 = regs[fi.a1];
               const int n = std::max(1, std::min(4, (int)std::max(fi.swz[0], fi.swz[1])));
               double sum = 0.0;
               for (int l = 0; l < n; ++l) { const double d = a0.v[l] - a1.v[l]; sum += d * d; }
               dst.lanes = 1;
               dst.v[0] = std::sqrt(sum);
               return;
            }
            case ElemBuiltin::Dot:
            {
               const VectorResult& a0 = regs[fi.a0];
               const VectorResult& a1 = regs[fi.a1];
               const int n = std::max(1, std::min(4, (int)std::max(fi.swz[0], fi.swz[1])));
               double sum = 0.0;
               for (int l = 0; l < n; ++l) sum += a0.v[l] * a1.v[l];
               dst.lanes = 1;
               dst.v[0] = sum;
               return;
            }
            case ElemBuiltin::Cross:
            {
               const VectorResult& a0 = regs[fi.a0];
               const VectorResult& a1 = regs[fi.a1];
               dst.lanes = 3;
               dst.v[0] = a0.v[1] * a1.v[2] - a0.v[2] * a1.v[1];
               dst.v[1] = a0.v[2] * a1.v[0] - a0.v[0] * a1.v[2];
               dst.v[2] = a0.v[0] * a1.v[1] - a0.v[1] * a1.v[0];
               return;
            }
            case ElemBuiltin::Tan:
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::tan(lane(0, l));
               return;
            case ElemBuiltin::Tanh:
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::tanh(lane(0, l));
               return;
            case ElemBuiltin::Floor:
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::floor(lane(0, l));
               return;
            case ElemBuiltin::Ceil:
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::ceil(lane(0, l));
               return;
            case ElemBuiltin::Round:
               for (int l = 0; l < lanes; ++l) dst.v[l] = std::floor(lane(0, l) + 0.5);
               return;
            case ElemBuiltin::Sign:
               for (int l = 0; l < lanes; ++l)
               {
                  const double x = lane(0, l);
                  dst.v[l] = (x > 0.0) ? 1.0 : ((x < 0.0) ? -1.0 : 0.0);
               }
               return;
            case ElemBuiltin::Exp:
               for (int l = 0; l < lanes; ++l) dst.v[l] = Rule::Exp(lane(0, l));
               return;
            case ElemBuiltin::Sqrt:
               for (int l = 0; l < lanes; ++l) dst.v[l] = Rule::Sqrt(lane(0, l));
               return;
            case ElemBuiltin::Log:
               for (int l = 0; l < lanes; ++l) dst.v[l] = Rule::Log(lane(0, l));
               return;
            case ElemBuiltin::Pow:
               for (int l = 0; l < lanes; ++l) dst.v[l] = Rule::Pow(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Mod:
            case ElemBuiltin::Fmod:
               for (int l = 0; l < lanes; ++l)
               {
                  const double d = lane(1, l);
                  dst.v[l] = (d != 0.0) ? std::fmod(lane(0, l), d) : 0.0;
               }
               return;
            case ElemBuiltin::Fract:
               for (int l = 0; l < lanes; ++l)
               {
                  const double x = lane(0, l);
                  dst.v[l] = x - std::floor(x);
               }
               return;
            case ElemBuiltin::Atan2:
               for (int l = 0; l < lanes; ++l) dst.v[l] = Rule::Atan2(lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::Rand:
            case ElemBuiltin::Sh:
            {
               double rMin = 0.0, rMax = 1.0, rSpeed = 1.0, rSeed = 0.0;
               if (fi.argCount == 1) rSpeed = regs[fi.a0].v[0];
               else if (fi.argCount >= 2)
               {
                  rMin = regs[fi.a0].v[0];
                  rMax = regs[fi.a1].v[0];
                  if (fi.argCount >= 3) rSpeed = regs[fi.a2].v[0];
                  if (fi.argCount >= 4) rSeed = regs[fi.a3].v[0];
               }
               const double v = (b == ElemBuiltin::Sh) ? Sh(rMin, rMax, rSpeed, rSeed, env.t)
                                                       : Rand(rMin, rMax, rSpeed, rSeed, env.t);
               for (int l = 0; l < lanes; ++l) dst.v[l] = v;
               return;
            }
            case ElemBuiltin::Noise3:
            case ElemBuiltin::Noise4:
            case ElemBuiltin::Fbm:
            case ElemBuiltin::Voronoi3:
            case ElemBuiltin::Wave:
            case ElemBuiltin::Brick:
            case ElemBuiltin::Checker:
            case ElemBuiltin::Gradient:
            case ElemBuiltin::White:
            {
               double flat[8] = { 0 }, res[3] = { 0, 0, 0 };
               int n = 0;
               for (int a = 0; a < fi.argCount; ++a)
                  for (int l = 0; l < std::max((int)fi.swz[a], 1) && n < 8; ++l)
                     flat[n++] = regs[argR[a]].v[l];
               if (noiseName) EvalNoiseBuiltin(*noiseName, flat, n, res);
               for (int l = 0; l < lanes && l < 3; ++l) dst.v[l] = res[l];
               return;
            }
            case ElemBuiltin::PhaseBend:
               for (int l = 0; l < lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Bend, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhasePinch:
               for (int l = 0; l < lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Pinch, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhaseMirror:
               for (int l = 0; l < lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Mirror, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhaseSkew:
               for (int l = 0; l < lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Skew, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::PhaseFormant:
               for (int l = 0; l < lanes; ++l) dst.v[l] = PhaseShape::Apply(PhaseShape::Kind::Formant, lane(0, l), lane(1, l));
               return;
            case ElemBuiltin::None:
               for (int l = 0; l < lanes; ++l) dst.v[l] = 0.0;
               return;
         }
      }

      // Run a compiled FastInst stream over elements [startIdx, count).
      void ExecuteFastScalarRange(const std::vector<FastInst>& fastCode,
                                  const std::vector<ConstantVector>& consts,
                                  const std::vector<FastBind>& binds,
                                  const std::vector<const std::string*>& noiseNames,
                                  VectorResult* __restrict regs,
                                  const ExecutionEnv& env,
                                  const ElementExecContext& ctx,
                                  size_t startIdx,
                                  size_t count)
      {
         const FastInst* __restrict codePtr = fastCode.data();
         const size_t codeSize = fastCode.size();
         const ConstantVector* __restrict constPtr = consts.data();
         const FastBind* __restrict bindPtr = binds.data();

         float* __restrict px = ctx.px;
         float* __restrict py = ctx.py;
         float* __restrict pz = ctx.pz;
         float* __restrict nx = ctx.nx;
         float* __restrict ny = ctx.ny;
         float* __restrict nz = ctx.nz;
         float* __restrict u = ctx.u;
         float* __restrict v = ctx.v;
         float* __restrict cr = ctx.cr;
         float* __restrict cg = ctx.cg;
         float* __restrict cb = ctx.cb;

         for (size_t ei = startIdx; ei < count; ++ei)
         {
            size_t pc = 0;
            while (pc < codeSize)
            {
               const FastInst& fi = codePtr[pc];
               switch (fi.op)
               {
                  case FastOp::Return:
                     pc = codeSize;
                     continue;

                  case FastOp::LoadConst:
                  {
                     const ConstantVector& cv = constPtr[fi.a0];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = cv.lanes;
                     d.v[0] = cv.v[0]; d.v[1] = cv.v[1]; d.v[2] = cv.v[2]; d.v[3] = cv.v[3];
                     break;
                  }

                  case FastOp::LoadP:
                  {
                     VectorResult& d = regs[fi.dst];
                     d.lanes = 3;
                     d.v[0] = px[ei]; d.v[1] = py[ei]; d.v[2] = pz[ei];
                     break;
                  }
                  case FastOp::LoadN:
                  {
                     VectorResult& d = regs[fi.dst];
                     d.lanes = 3;
                     d.v[0] = nx[ei]; d.v[1] = ny[ei]; d.v[2] = nz[ei];
                     break;
                  }
                  case FastOp::LoadUv:
                  {
                     VectorResult& d = regs[fi.dst];
                     d.lanes = 2;
                     d.v[0] = u[ei]; d.v[1] = v[ei];
                     break;
                  }
                  case FastOp::LoadCd:
                  {
                     VectorResult& d = regs[fi.dst];
                     d.lanes = 3;
                     d.v[0] = cr[ei]; d.v[1] = cg[ei]; d.v[2] = cb[ei];
                     break;
                  }
                  case FastOp::LoadIndex:
                     regs[fi.dst].lanes = 1;
                     regs[fi.dst].v[0] = (double)ei;
                     break;
                  case FastOp::LoadCount:
                     regs[fi.dst].lanes = 1;
                     regs[fi.dst].v[0] = (double)count;
                     break;

                  case FastOp::LoadRawElem:
                  {
                     const FastBind& b = bindPtr[fi.a0];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = b.lanes;
                     if (b.allFullCount)
                     {
                        for (int l = 0; l < b.lanes; ++l)
                           d.v[l] = (double)b.rPtr[l][ei];
                     }
                     else
                     {
                        for (int l = 0; l < b.lanes; ++l)
                           d.v[l] = (b.rPtr[l] && ei < b.size[l]) ? (double)b.rPtr[l][ei] : 0.0;
                     }
                     break;
                  }

                  case FastOp::LoadNeighbourRaw:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     long long k = (long long)std::llround(regs[fi.a0].v[0]);
                     if (k < 0) k = 0;
                     if ((size_t)k >= count) k = (long long)count - 1;
                     const size_t uk = (size_t)k;
                     if (b.allFullCount)
                     {
                        for (int l = 0; l < fi.lanes; ++l)
                           d.v[l] = (double)b.rPtr[l][uk];
                     }
                     else
                     {
                        for (int l = 0; l < fi.lanes; ++l)
                           d.v[l] = (b.rPtr[l] && uk < b.size[l]) ? (double)b.rPtr[l][uk] : 0.0;
                     }
                     break;
                  }

                  case FastOp::StoreP:
                  {
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const double v0 = s.v[0];
                     const double v1 = (fi.l0 == 1) ? v0 : s.v[1];
                     const double v2 = (fi.l0 == 1) ? v0 : s.v[2];
                     ApplyCompound(px[ei], cop, v0);
                     ApplyCompound(py[ei], cop, v1);
                     ApplyCompound(pz[ei], cop, v2);
                     break;
                  }
                  case FastOp::StoreN:
                  {
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const double v0 = s.v[0];
                     const double v1 = (fi.l0 == 1) ? v0 : s.v[1];
                     const double v2 = (fi.l0 == 1) ? v0 : s.v[2];
                     ApplyCompound(nx[ei], cop, v0);
                     ApplyCompound(ny[ei], cop, v1);
                     ApplyCompound(nz[ei], cop, v2);
                     break;
                  }
                  case FastOp::StoreUv:
                  {
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const double v0 = s.v[0];
                     const double v1 = (fi.l0 == 1) ? v0 : s.v[1];
                     ApplyCompound(u[ei], cop, v0);
                     ApplyCompound(v[ei], cop, v1);
                     break;
                  }
                  case FastOp::StoreCd:
                  {
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const double v0 = s.v[0];
                     const double v1 = (fi.l0 == 1) ? v0 : s.v[1];
                     const double v2 = (fi.l0 == 1) ? v0 : s.v[2];
                     ApplyCompound(cr[ei], cop, v0);
                     ApplyCompound(cg[ei], cop, v1);
                     ApplyCompound(cb[ei], cop, v2);
                     break;
                  }

                  case FastOp::StorePComp:
                  case FastOp::StoreNComp:
                  case FastOp::StoreUvComp:
                  case FastOp::StoreCdComp:
                  {
                     float* comps[3] = { nullptr, nullptr, nullptr };
                     if (fi.op == FastOp::StorePComp) { comps[0] = &px[ei]; comps[1] = &py[ei]; comps[2] = &pz[ei]; }
                     else if (fi.op == FastOp::StoreNComp) { comps[0] = &nx[ei]; comps[1] = &ny[ei]; comps[2] = &nz[ei]; }
                     else if (fi.op == FastOp::StoreUvComp) { comps[0] = &u[ei]; comps[1] = &v[ei]; }
                     else { comps[0] = &cr[ei]; comps[1] = &cg[ei]; comps[2] = &cb[ei]; }

                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int sc = fi.argCount;
                     for (int k = 0; k < sc; ++k)
                     {
                        int idx = fi.swz[k];
                        if (idx <= 2 && comps[idx])
                           ApplyCompound(*comps[idx], cop, (sc == 1) ? s.v[0] : s.v[k]);
                     }
                     break;
                  }

                  case FastOp::StoreRawElem:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int n = b.lanes;
                     const bool bcast = (n == 1 || fi.l0 == 1 || s.lanes == 1);
                     if (b.allFullCount)
                     {
                        for (int k = 0; k < n; ++k)
                           ApplyCompound(b.wPtr[k][ei], cop, bcast ? s.v[0] : s.v[k]);
                     }
                     else
                     {
                        for (int k = 0; k < n; ++k)
                           if (b.wPtr[k] && ei < b.size[k])
                              ApplyCompound(b.wPtr[k][ei], cop, bcast ? s.v[0] : s.v[k]);
                     }
                     break;
                  }

                  case FastOp::StoreRawElemComp:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int sc = fi.argCount;
                     for (int k = 0; k < sc; ++k)
                     {
                        const int slot = fi.swz[k];
                        if (slot < 4 && b.wPtr[slot] && ei < b.size[slot])
                           ApplyCompound(b.wPtr[slot][ei], cop, (sc == 1) ? s.v[0] : s.v[k]);
                     }
                     break;
                  }

                  case FastOp::StoreRawFrame:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int n = b.lanes;
                     const bool bcast = (n == 1 || fi.l0 == 1);
                     for (int k = 0; k < n; ++k)
                        if (b.wPtr[k]) ApplyCompound(*b.wPtr[k], cop, bcast ? s.v[0] : s.v[k]);
                     break;
                  }

                  case FastOp::StoreRawFrameComp:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     const VectorResult& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int sc = fi.argCount;
                     for (int k = 0; k < sc; ++k)
                     {
                        const int slot = fi.swz[k];
                        if (slot < 4 && b.wPtr[slot])
                           ApplyCompound(*b.wPtr[slot], cop, (sc == 1) ? s.v[0] : s.v[k]);
                     }
                     break;
                  }

                  case FastOp::Add1:
                     regs[fi.dst].lanes = 1;
                     regs[fi.dst].v[0] = regs[fi.a0].v[0] + regs[fi.a1].v[0];
                     break;
                  case FastOp::Sub1:
                     regs[fi.dst].lanes = 1;
                     regs[fi.dst].v[0] = regs[fi.a0].v[0] - regs[fi.a1].v[0];
                     break;
                  case FastOp::Mul1:
                     regs[fi.dst].lanes = 1;
                     regs[fi.dst].v[0] = regs[fi.a0].v[0] * regs[fi.a1].v[0];
                     break;
                  case FastOp::Div1:
                  {
                     const double v2 = regs[fi.a1].v[0];
                     regs[fi.dst].lanes = 1;
                     regs[fi.dst].v[0] = (v2 != 0.0) ? (regs[fi.a0].v[0] / v2) : 0.0;
                     break;
                  }

                  case FastOp::AddN:
                  {
                     const VectorResult& r1 = regs[fi.a0];
                     const VectorResult& r2 = regs[fi.a1];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     for (int l = 0; l < fi.lanes; ++l)
                        d.v[l] = ((fi.l0 == 1) ? r1.v[0] : r1.v[l]) + ((fi.l1 == 1) ? r2.v[0] : r2.v[l]);
                     break;
                  }
                  case FastOp::SubN:
                  {
                     const VectorResult& r1 = regs[fi.a0];
                     const VectorResult& r2 = regs[fi.a1];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     for (int l = 0; l < fi.lanes; ++l)
                        d.v[l] = ((fi.l0 == 1) ? r1.v[0] : r1.v[l]) - ((fi.l1 == 1) ? r2.v[0] : r2.v[l]);
                     break;
                  }
                  case FastOp::MulN:
                  {
                     const VectorResult& r1 = regs[fi.a0];
                     const VectorResult& r2 = regs[fi.a1];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     for (int l = 0; l < fi.lanes; ++l)
                        d.v[l] = ((fi.l0 == 1) ? r1.v[0] : r1.v[l]) * ((fi.l1 == 1) ? r2.v[0] : r2.v[l]);
                     break;
                  }
                  case FastOp::DivN:
                  {
                     const VectorResult& r1 = regs[fi.a0];
                     const VectorResult& r2 = regs[fi.a1];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     for (int l = 0; l < fi.lanes; ++l)
                     {
                        const double v2 = (fi.l1 == 1) ? r2.v[0] : r2.v[l];
                        d.v[l] = (v2 != 0.0) ? (((fi.l0 == 1) ? r1.v[0] : r1.v[l]) / v2) : 0.0;
                     }
                     break;
                  }
                  case FastOp::Mod:
                  {
                     const VectorResult& r1 = regs[fi.a0];
                     const VectorResult& r2 = regs[fi.a1];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     for (int l = 0; l < fi.lanes; ++l)
                     {
                        const double v2 = (fi.l1 == 1) ? r2.v[0] : r2.v[l];
                        d.v[l] = (v2 != 0.0) ? std::fmod((fi.l0 == 1) ? r1.v[0] : r1.v[l], v2) : 0.0;
                     }
                     break;
                  }
                  case FastOp::Pow:
                  {
                     const VectorResult& r1 = regs[fi.a0];
                     const VectorResult& r2 = regs[fi.a1];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     for (int l = 0; l < fi.lanes; ++l)
                        d.v[l] = Rule::Pow((fi.l0 == 1) ? r1.v[0] : r1.v[l], (fi.l1 == 1) ? r2.v[0] : r2.v[l]);
                     break;
                  }

                  case FastOp::Less:         regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] <  regs[fi.a1].v[0]) ? 1.0 : 0.0; break;
                  case FastOp::LessEqual:    regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] <= regs[fi.a1].v[0]) ? 1.0 : 0.0; break;
                  case FastOp::Greater:      regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] >  regs[fi.a1].v[0]) ? 1.0 : 0.0; break;
                  case FastOp::GreaterEqual: regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] >= regs[fi.a1].v[0]) ? 1.0 : 0.0; break;
                  case FastOp::Equal:        regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] == regs[fi.a1].v[0]) ? 1.0 : 0.0; break;
                  case FastOp::NotEqual:     regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] != regs[fi.a1].v[0]) ? 1.0 : 0.0; break;
                  case FastOp::LogicalAnd:   regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] != 0.0 && regs[fi.a1].v[0] != 0.0) ? 1.0 : 0.0; break;
                  case FastOp::LogicalOr:    regs[fi.dst].lanes = 1; regs[fi.dst].v[0] = (regs[fi.a0].v[0] != 0.0 || regs[fi.a1].v[0] != 0.0) ? 1.0 : 0.0; break;

                  case FastOp::Neg:
                  {
                     const VectorResult& s = regs[fi.a0];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     for (int l = 0; l < fi.lanes; ++l) d.v[l] = -s.v[l];
                     break;
                  }
                  case FastOp::Not:
                     regs[fi.dst].lanes = 1;
                     regs[fi.dst].v[0] = (regs[fi.a0].v[0] == 0.0) ? 1.0 : 0.0;
                     break;

                  case FastOp::Swizzle:
                  {
                     const VectorResult& s = regs[fi.a0];
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     if (fi.lanes == 1) { d.v[0] = s.v[fi.swz[0]]; }
                     else
                     {
                        double tmp[4];
                        for (int l = 0; l < fi.lanes; ++l) tmp[l] = s.v[fi.swz[l]];
                        for (int l = 0; l < fi.lanes; ++l) d.v[l] = tmp[l];
                     }
                     break;
                  }

                  case FastOp::VecCtor:
                  {
                     VectorResult& d = regs[fi.dst];
                     d.lanes = fi.lanes;
                     if (fi.argCount == 1 && fi.swz[0] == 1)
                     {
                        const double s = regs[fi.a0].v[0];
                        for (int l = 0; l < fi.lanes; ++l) d.v[l] = s;
                     }
                     else
                     {
                        const uint16_t argR[4] = { fi.a0, fi.a1, fi.a2, fi.a3 };
                        double tmp[4] = { 0.0, 0.0, 0.0, 0.0 };
                        int outIdx = 0;
                        for (int a = 0; a < fi.argCount; ++a)
                        {
                           const VectorResult& arg = regs[argR[a]];
                           for (int l = 0; l < fi.swz[a] && outIdx < fi.lanes; ++l)
                              tmp[outIdx++] = arg.v[l];
                        }
                        for (int l = 0; l < fi.lanes; ++l) d.v[l] = tmp[l];
                     }
                     break;
                  }

                  case FastOp::CallBuiltin:
                     EvalFastBuiltin(fi, regs, env, (fi.l0 < noiseNames.size()) ? noiseNames[fi.l0] : nullptr);
                     break;

                  case FastOp::JumpIfFalse:
                     if (regs[fi.a0].v[0] == 0.0) { pc = fi.a1; continue; }
                     break;
                  case FastOp::Jump:
                     pc = fi.a1;
                     continue;
               }
               pc++;
            }
         }
      }
      // Phase 4: 4-wide float32 SIMD element execution engine (NEON on arm64,
      // SSE2 on x86-64, portable scalar fallback elsewhere). Runs on straight-line
      // FastInst loops (no jumps / frame-cell stores) for elements [0, count & ~3);
      // remaining tail elements run through ExecuteFastScalarRange.
      using VoiceSimd::F4;

      struct alignas(16) SimdReg
      {
         F4 c[4];
      };

      static inline F4 FloorF4(F4 x)
      {
#if defined(INFINITE_F4_NEON)
         return F4(vrndmq_f32(x.v));
#else
         float tmp[4];
         x.Store(tmp);
         for (int i = 0; i < 4; ++i) tmp[i] = std::floor(tmp[i]);
         return F4::Load(tmp);
#endif
      }

      static inline F4 CeilF4(F4 x)
      {
#if defined(INFINITE_F4_NEON)
         return F4(vrndpq_f32(x.v));
#else
         float tmp[4];
         x.Store(tmp);
         for (int i = 0; i < 4; ++i) tmp[i] = std::ceil(tmp[i]);
         return F4::Load(tmp);
#endif
      }

      static inline F4 SqrtF4(F4 x)
      {
#if defined(INFINITE_F4_NEON)
         return F4(vsqrtq_f32(vmaxq_f32(x.v, vdupq_n_f32(0.0f))));
#elif defined(INFINITE_F4_SSE)
         return F4(_mm_sqrt_ps(_mm_max_ps(x.v, _mm_setzero_ps())));
#else
         float tmp[4];
         x.Store(tmp);
         for (int i = 0; i < 4; ++i) tmp[i] = tmp[i] > 0.0f ? std::sqrt(tmp[i]) : 0.0f;
         return F4::Load(tmp);
#endif
      }

      static inline F4 SelectNonZeroF4(F4 cond, F4 tVal, F4 fVal)
      {
#if defined(INFINITE_F4_NEON)
         uint32x4_t m = vceqq_f32(cond.v, vdupq_n_f32(0.0f));
         return F4(vbslq_f32(m, fVal.v, tVal.v));
#elif defined(INFINITE_F4_SSE)
         __m128 m = _mm_cmpneq_ps(cond.v, _mm_setzero_ps());
         return F4(_mm_or_ps(_mm_and_ps(m, tVal.v), _mm_andnot_ps(m, fVal.v)));
#else
         float c[4], t[4], f[4], r[4];
         cond.Store(c); tVal.Store(t); fVal.Store(f);
         for (int i = 0; i < 4; ++i) r[i] = (c[i] != 0.0f) ? t[i] : f[i];
         return F4::Load(r);
#endif
      }

      static inline F4 SafeDivF4(F4 a, F4 b)
      {
         F4 safeB = SelectNonZeroF4(b, b, F4(1.0f));
         return SelectNonZeroF4(b, a / safeB, F4(0.0f));
      }

      static inline F4 CmpLessF4(F4 a, F4 b)    { return SelectLess(a, b, F4(1.0f), F4(0.0f)); }
      static inline F4 CmpGreaterF4(F4 a, F4 b) { return SelectLess(b, a, F4(1.0f), F4(0.0f)); }
      static inline F4 CmpLeF4(F4 a, F4 b)      { return SelectLess(b, a, F4(0.0f), F4(1.0f)); }
      static inline F4 CmpGeF4(F4 a, F4 b)      { return SelectLess(a, b, F4(0.0f), F4(1.0f)); }

      static inline F4 CmpEqF4(F4 a, F4 b)
      {
#if defined(INFINITE_F4_NEON)
         return F4(vbslq_f32(vceqq_f32(a.v, b.v), vdupq_n_f32(1.0f), vdupq_n_f32(0.0f)));
#elif defined(INFINITE_F4_SSE)
         __m128 m = _mm_cmpeq_ps(a.v, b.v);
         return F4(_mm_and_ps(m, _mm_set1_ps(1.0f)));
#else
         float va[4], vb[4], r[4];
         a.Store(va); b.Store(vb);
         for (int i = 0; i < 4; ++i) r[i] = (va[i] == vb[i]) ? 1.0f : 0.0f;
         return F4::Load(r);
#endif
      }

      // Accurate 4-wide sin/cos via Cody-Waite range reduction (mod pi/2) + degree-7/6 minimax.
      // Max abs error < 3e-7 for normal angles; zero branches.
      template <bool IsCos>
      static inline F4 SinCosF4(F4 x)
      {
#if defined(INFINITE_F4_NEON)
         const float32x4_t invHalfPi = vdupq_n_f32(0.63661977236758134308f);
         float32x4_t qf = vrndnq_f32(vmulq_f32(x.v, invHalfPi));
         int32x4_t qi = vcvtq_s32_f32(qf);
         if constexpr (IsCos) qi = vaddq_s32(qi, vdupq_n_s32(1));

         // 3-part Cody-Waite pi/2 = DP1 + DP2 + DP3 where DP1 (12-bit) and DP2 (12-bit)
         // multiply exactly with integer qf in float32 up to |q| < 4096 (0 rounding error).
         const float32x4_t dp1 = vdupq_n_f32(1.5703125f);
         const float32x4_t dp2 = vdupq_n_f32(4.837512969970703125e-4f);
         const float32x4_t dp3 = vdupq_n_f32(7.549789948768648e-8f);
         float32x4_t r = vfmsq_f32(x.v, qf, dp1);
         r = vfmsq_f32(r, qf, dp2);
         r = vfmsq_f32(r, qf, dp3);
         float32x4_t r2 = vmulq_f32(r, r);

         // sin(r) ~ r + r^3 * (s1 + r^2 * (s2 + r^2 * s3))
         float32x4_t ps = vfmaq_f32(vdupq_n_f32(8.3321608736e-3f), r2, vdupq_n_f32(-1.9515295891e-4f));
         ps = vfmaq_f32(vdupq_n_f32(-1.6666654611e-1f), r2, ps);
         ps = vfmaq_f32(r, vmulq_f32(r, r2), ps);

         // cos(r) ~ 1 - 0.5*r^2 + r^4 * (c1 + r^2 * (c2 + r^2 * c3))
         float32x4_t pc = vfmaq_f32(vdupq_n_f32(-1.388731625493765e-3f), r2, vdupq_n_f32(2.443315711809948e-5f));
         pc = vfmaq_f32(vdupq_n_f32(4.166664568298827e-2f), r2, pc);
         pc = vmulq_f32(pc, vmulq_f32(r2, r2));
         pc = vaddq_f32(vfmaq_f32(vdupq_n_f32(1.0f), r2, vdupq_n_f32(-0.5f)), pc);

         uint32x4_t useCos = vtstq_u32(vreinterpretq_u32_s32(qi), vdupq_n_u32(1));
         float32x4_t res = vbslq_f32(useCos, pc, ps);
         uint32x4_t negMask = vtstq_u32(vreinterpretq_u32_s32(qi), vdupq_n_u32(2));
         res = vbslq_f32(negMask, vnegq_f32(res), res);
         return F4(res);
#else
         float tmp[4];
         x.Store(tmp);
         for (int i = 0; i < 4; ++i)
            tmp[i] = IsCos ? std::cos(tmp[i]) : std::sin(tmp[i]);
         return F4::Load(tmp);
#endif
      }

      static inline void ApplyCompoundF4(float* __restrict dst, ElemCompoundOp cop, F4 val)
      {
         switch (cop)
         {
            case ElemCompoundOp::Assign: val.Store(dst); break;
            case ElemCompoundOp::Add:    (F4::Load(dst) + val).Store(dst); break;
            case ElemCompoundOp::Sub:    (F4::Load(dst) - val).Store(dst); break;
            case ElemCompoundOp::Mul:    (F4::Load(dst) * val).Store(dst); break;
            case ElemCompoundOp::Div:
            {
               F4 cur = F4::Load(dst);
               F4 safeV = SelectNonZeroF4(val, val, F4(1.0f));
               SelectNonZeroF4(val, cur / safeV, cur).Store(dst);
               break;
            }
         }
      }

      static inline bool CanRunFastSimd4(const std::vector<FastInst>& fastCode)
      {
         for (const FastInst& fi : fastCode)
         {
            if (fi.op == FastOp::Jump || fi.op == FastOp::JumpIfFalse ||
                fi.op == FastOp::StoreRawFrame || fi.op == FastOp::StoreRawFrameComp)
               return false;
         }
         return true;
      }

      void ExecuteFastSimd4Range(const std::vector<FastInst>& fastCode,
                                 const std::vector<ConstantVector>& consts,
                                 const std::vector<FastBind>& binds,
                                 const std::vector<const std::string*>& noiseNames,
                                 SimdReg* __restrict regs,
                                 const ExecutionEnv& env,
                                 const ElementExecContext& ctx,
                                 size_t simdEnd,
                                 size_t totalCount)
      {
         const FastInst* __restrict codePtr = fastCode.data();
         const size_t codeSize = fastCode.size();
         const ConstantVector* __restrict constPtr = consts.data();
         const FastBind* __restrict bindPtr = binds.data();

         float* __restrict px = ctx.px;
         float* __restrict py = ctx.py;
         float* __restrict pz = ctx.pz;
         float* __restrict nx = ctx.nx;
         float* __restrict ny = ctx.ny;
         float* __restrict nz = ctx.nz;
         float* __restrict u = ctx.u;
         float* __restrict v = ctx.v;
         float* __restrict cr = ctx.cr;
         float* __restrict cg = ctx.cg;
         float* __restrict cb = ctx.cb;

         const F4 kZero(0.0f);
         const F4 kOne(1.0f);
         const F4 kTwo(2.0f);
         const F4 kThree(3.0f);
         const F4 kHalf(0.5f);
         const float idxOffsets[4] = { 0.0f, 1.0f, 2.0f, 3.0f };
         const F4 kIdxOff = F4::Load(idxOffsets);

         for (size_t ei = 0; ei < simdEnd; ei += 4)
         {
            for (size_t pc = 0; pc < codeSize; ++pc)
            {
               const FastInst& fi = codePtr[pc];
               switch (fi.op)
               {
                  case FastOp::Return:
                     pc = codeSize;
                     break;

                  case FastOp::LoadConst:
                  {
                     const ConstantVector& cv = constPtr[fi.a0];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < cv.lanes; ++l) d.c[l] = F4((float)cv.v[l]);
                     break;
                  }

                  case FastOp::LoadP:
                  {
                     SimdReg& d = regs[fi.dst];
                     d.c[0] = F4::Load(px + ei);
                     d.c[1] = F4::Load(py + ei);
                     d.c[2] = F4::Load(pz + ei);
                     break;
                  }
                  case FastOp::LoadN:
                  {
                     SimdReg& d = regs[fi.dst];
                     d.c[0] = F4::Load(nx + ei);
                     d.c[1] = F4::Load(ny + ei);
                     d.c[2] = F4::Load(nz + ei);
                     break;
                  }
                  case FastOp::LoadUv:
                  {
                     SimdReg& d = regs[fi.dst];
                     d.c[0] = F4::Load(u + ei);
                     d.c[1] = F4::Load(v + ei);
                     break;
                  }
                  case FastOp::LoadCd:
                  {
                     SimdReg& d = regs[fi.dst];
                     d.c[0] = F4::Load(cr + ei);
                     d.c[1] = F4::Load(cg + ei);
                     d.c[2] = F4::Load(cb + ei);
                     break;
                  }
                  case FastOp::LoadIndex:
                     regs[fi.dst].c[0] = F4((float)ei) + kIdxOff;
                     break;
                  case FastOp::LoadCount:
                     regs[fi.dst].c[0] = F4((float)totalCount);
                     break;

                  case FastOp::LoadRawElem:
                  {
                     const FastBind& b = bindPtr[fi.a0];
                     SimdReg& d = regs[fi.dst];
                     if (b.allFullCount)
                     {
                        for (int l = 0; l < b.lanes; ++l)
                           d.c[l] = F4::Load(b.rPtr[l] + ei);
                     }
                     else
                     {
                        for (int l = 0; l < b.lanes; ++l)
                        {
                           if (b.rPtr[l] && ei + 4 <= b.size[l])
                              d.c[l] = F4::Load(b.rPtr[l] + ei);
                           else
                           {
                              float tmp[4] = { 0, 0, 0, 0 };
                              if (b.rPtr[l])
                                 for (int k = 0; k < 4; ++k)
                                    if (ei + k < b.size[l]) tmp[k] = b.rPtr[l][ei + k];
                              d.c[l] = F4::Load(tmp);
                           }
                        }
                     }
                     break;
                  }

                  case FastOp::LoadNeighbourRaw:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     SimdReg& d = regs[fi.dst];
                     float idxF[4];
                     regs[fi.a0].c[0].Store(idxF);
                     size_t uk[4];
                     for (int m = 0; m < 4; ++m)
                     {
                        long long k = (long long)std::llround((double)idxF[m]);
                        if (k < 0) k = 0;
                        if ((size_t)k >= totalCount) k = (long long)totalCount - 1;
                        uk[m] = (size_t)k;
                     }
                     for (int l = 0; l < fi.lanes; ++l)
                     {
                        float tmp[4] = { 0, 0, 0, 0 };
                        const float* p = b.rPtr[l];
                        if (p)
                        {
                           const size_t sz = b.size[l];
                           for (int m = 0; m < 4; ++m)
                              if (uk[m] < sz) tmp[m] = p[uk[m]];
                        }
                        d.c[l] = F4::Load(tmp);
                     }
                     break;
                  }

                  case FastOp::StoreP:
                  {
                     const SimdReg& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     ApplyCompoundF4(px + ei, cop, s.c[0]);
                     ApplyCompoundF4(py + ei, cop, (fi.l0 == 1) ? s.c[0] : s.c[1]);
                     ApplyCompoundF4(pz + ei, cop, (fi.l0 == 1) ? s.c[0] : s.c[2]);
                     break;
                  }
                  case FastOp::StoreN:
                  {
                     const SimdReg& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     ApplyCompoundF4(nx + ei, cop, s.c[0]);
                     ApplyCompoundF4(ny + ei, cop, (fi.l0 == 1) ? s.c[0] : s.c[1]);
                     ApplyCompoundF4(nz + ei, cop, (fi.l0 == 1) ? s.c[0] : s.c[2]);
                     break;
                  }
                  case FastOp::StoreUv:
                  {
                     const SimdReg& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     ApplyCompoundF4(u + ei, cop, s.c[0]);
                     ApplyCompoundF4(v + ei, cop, (fi.l0 == 1) ? s.c[0] : s.c[1]);
                     break;
                  }
                  case FastOp::StoreCd:
                  {
                     const SimdReg& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     ApplyCompoundF4(cr + ei, cop, s.c[0]);
                     ApplyCompoundF4(cg + ei, cop, (fi.l0 == 1) ? s.c[0] : s.c[1]);
                     ApplyCompoundF4(cb + ei, cop, (fi.l0 == 1) ? s.c[0] : s.c[2]);
                     break;
                  }

                  case FastOp::StorePComp:
                  case FastOp::StoreNComp:
                  case FastOp::StoreUvComp:
                  case FastOp::StoreCdComp:
                  {
                     float* comps[3] = { nullptr, nullptr, nullptr };
                     if (fi.op == FastOp::StorePComp) { comps[0] = px + ei; comps[1] = py + ei; comps[2] = pz + ei; }
                     else if (fi.op == FastOp::StoreNComp) { comps[0] = nx + ei; comps[1] = ny + ei; comps[2] = nz + ei; }
                     else if (fi.op == FastOp::StoreUvComp) { comps[0] = u + ei; comps[1] = v + ei; }
                     else { comps[0] = cr + ei; comps[1] = cg + ei; comps[2] = cb + ei; }

                     const SimdReg& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int sc = fi.argCount;
                     for (int k = 0; k < sc; ++k)
                     {
                        int idx = fi.swz[k];
                        if (idx <= 2 && comps[idx])
                           ApplyCompoundF4(comps[idx], cop, (sc == 1) ? s.c[0] : s.c[k]);
                     }
                     break;
                  }

                  case FastOp::StoreRawElem:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     const SimdReg& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int n = b.lanes;
                     const bool bcast = (n == 1 || fi.l0 == 1);
                     if (b.allFullCount)
                     {
                        for (int k = 0; k < n; ++k)
                           ApplyCompoundF4(b.wPtr[k] + ei, cop, bcast ? s.c[0] : s.c[k]);
                     }
                     else
                     {
                        for (int k = 0; k < n; ++k)
                           if (b.wPtr[k] && ei + 4 <= b.size[k])
                              ApplyCompoundF4(b.wPtr[k] + ei, cop, bcast ? s.c[0] : s.c[k]);
                     }
                     break;
                  }

                  case FastOp::StoreRawElemComp:
                  {
                     const FastBind& b = bindPtr[fi.a1];
                     const SimdReg& s = regs[fi.a0];
                     const ElemCompoundOp cop = (ElemCompoundOp)fi.sub;
                     const int sc = fi.argCount;
                     for (int k = 0; k < sc; ++k)
                     {
                        const int slot = fi.swz[k];
                        if (slot < 4 && b.wPtr[slot] && ei + 4 <= b.size[slot])
                           ApplyCompoundF4(b.wPtr[slot] + ei, cop, (sc == 1) ? s.c[0] : s.c[k]);
                     }
                     break;
                  }

                  case FastOp::Add1: regs[fi.dst].c[0] = regs[fi.a0].c[0] + regs[fi.a1].c[0]; break;
                  case FastOp::Sub1: regs[fi.dst].c[0] = regs[fi.a0].c[0] - regs[fi.a1].c[0]; break;
                  case FastOp::Mul1: regs[fi.dst].c[0] = regs[fi.a0].c[0] * regs[fi.a1].c[0]; break;
                  case FastOp::Div1: regs[fi.dst].c[0] = SafeDivF4(regs[fi.a0].c[0], regs[fi.a1].c[0]); break;

                  case FastOp::AddN:
                  {
                     const SimdReg& r1 = regs[fi.a0];
                     const SimdReg& r2 = regs[fi.a1];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < fi.lanes; ++l)
                        d.c[l] = ((fi.l0 == 1) ? r1.c[0] : r1.c[l]) + ((fi.l1 == 1) ? r2.c[0] : r2.c[l]);
                     break;
                  }
                  case FastOp::SubN:
                  {
                     const SimdReg& r1 = regs[fi.a0];
                     const SimdReg& r2 = regs[fi.a1];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < fi.lanes; ++l)
                        d.c[l] = ((fi.l0 == 1) ? r1.c[0] : r1.c[l]) - ((fi.l1 == 1) ? r2.c[0] : r2.c[l]);
                     break;
                  }
                  case FastOp::MulN:
                  {
                     const SimdReg& r1 = regs[fi.a0];
                     const SimdReg& r2 = regs[fi.a1];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < fi.lanes; ++l)
                        d.c[l] = ((fi.l0 == 1) ? r1.c[0] : r1.c[l]) * ((fi.l1 == 1) ? r2.c[0] : r2.c[l]);
                     break;
                  }
                  case FastOp::DivN:
                  {
                     const SimdReg& r1 = regs[fi.a0];
                     const SimdReg& r2 = regs[fi.a1];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < fi.lanes; ++l)
                        d.c[l] = SafeDivF4((fi.l0 == 1) ? r1.c[0] : r1.c[l], (fi.l1 == 1) ? r2.c[0] : r2.c[l]);
                     break;
                  }
                  case FastOp::Mod:
                  {
                     const SimdReg& r1 = regs[fi.a0];
                     const SimdReg& r2 = regs[fi.a1];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < fi.lanes; ++l)
                     {
                        float va[4], vb[4], vr[4];
                        ((fi.l0 == 1) ? r1.c[0] : r1.c[l]).Store(va);
                        ((fi.l1 == 1) ? r2.c[0] : r2.c[l]).Store(vb);
                        for (int m = 0; m < 4; ++m) vr[m] = (vb[m] != 0.0f) ? std::fmod(va[m], vb[m]) : 0.0f;
                        d.c[l] = F4::Load(vr);
                     }
                     break;
                  }
                  case FastOp::Pow:
                  {
                     const SimdReg& r1 = regs[fi.a0];
                     const SimdReg& r2 = regs[fi.a1];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < fi.lanes; ++l)
                     {
                        float va[4], vb[4], vr[4];
                        ((fi.l0 == 1) ? r1.c[0] : r1.c[l]).Store(va);
                        ((fi.l1 == 1) ? r2.c[0] : r2.c[l]).Store(vb);
                        for (int m = 0; m < 4; ++m) vr[m] = (float)Rule::Pow((double)va[m], (double)vb[m]);
                        d.c[l] = F4::Load(vr);
                     }
                     break;
                  }

                  case FastOp::Less:         regs[fi.dst].c[0] = CmpLessF4(regs[fi.a0].c[0], regs[fi.a1].c[0]); break;
                  case FastOp::LessEqual:    regs[fi.dst].c[0] = CmpLeF4(regs[fi.a0].c[0], regs[fi.a1].c[0]); break;
                  case FastOp::Greater:      regs[fi.dst].c[0] = CmpGreaterF4(regs[fi.a0].c[0], regs[fi.a1].c[0]); break;
                  case FastOp::GreaterEqual: regs[fi.dst].c[0] = CmpGeF4(regs[fi.a0].c[0], regs[fi.a1].c[0]); break;
                  case FastOp::Equal:        regs[fi.dst].c[0] = CmpEqF4(regs[fi.a0].c[0], regs[fi.a1].c[0]); break;
                  case FastOp::NotEqual:     regs[fi.dst].c[0] = kOne - CmpEqF4(regs[fi.a0].c[0], regs[fi.a1].c[0]); break;
                  case FastOp::LogicalAnd:
                  {
                     F4 a = SelectNonZeroF4(regs[fi.a0].c[0], kOne, kZero);
                     F4 b = SelectNonZeroF4(regs[fi.a1].c[0], kOne, kZero);
                     regs[fi.dst].c[0] = a * b;
                     break;
                  }
                  case FastOp::LogicalOr:
                  {
                     F4 a = SelectNonZeroF4(regs[fi.a0].c[0], kOne, kZero);
                     F4 b = SelectNonZeroF4(regs[fi.a1].c[0], kOne, kZero);
                     regs[fi.dst].c[0] = Max(a, b);
                     break;
                  }

                  case FastOp::Neg:
                  {
                     const SimdReg& s = regs[fi.a0];
                     SimdReg& d = regs[fi.dst];
                     for (int l = 0; l < fi.lanes; ++l) d.c[l] = kZero - s.c[l];
                     break;
                  }
                  case FastOp::Not:
                     regs[fi.dst].c[0] = SelectNonZeroF4(regs[fi.a0].c[0], kZero, kOne);
                     break;

                  case FastOp::Swizzle:
                  {
                     const SimdReg& s = regs[fi.a0];
                     SimdReg& d = regs[fi.dst];
                     if (fi.lanes == 1) { d.c[0] = s.c[fi.swz[0]]; }
                     else
                     {
                        F4 tmp[4];
                        for (int l = 0; l < fi.lanes; ++l) tmp[l] = s.c[fi.swz[l]];
                        for (int l = 0; l < fi.lanes; ++l) d.c[l] = tmp[l];
                     }
                     break;
                  }

                  case FastOp::VecCtor:
                  {
                     SimdReg& d = regs[fi.dst];
                     if (fi.argCount == 1 && fi.swz[0] == 1)
                     {
                        F4 s = regs[fi.a0].c[0];
                        for (int l = 0; l < fi.lanes; ++l) d.c[l] = s;
                     }
                     else
                     {
                        const uint16_t argR[4] = { fi.a0, fi.a1, fi.a2, fi.a3 };
                        F4 tmp[4];
                        int outIdx = 0;
                        for (int a = 0; a < fi.argCount; ++a)
                        {
                           const SimdReg& arg = regs[argR[a]];
                           for (int l = 0; l < fi.swz[a] && outIdx < fi.lanes; ++l)
                              tmp[outIdx++] = arg.c[l];
                        }
                        for (int l = 0; l < fi.lanes; ++l) d.c[l] = tmp[l];
                     }
                     break;
                  }

                  case FastOp::CallBuiltin:
                  {
                     SimdReg& d = regs[fi.dst];
                     const int lanes = fi.lanes;
                     const ElemBuiltin eb = (ElemBuiltin)fi.sub;
                     const uint16_t argR[4] = { fi.a0, fi.a1, fi.a2, fi.a3 };
                     auto laneF4 = [&](int a, int l) -> F4 {
                        return (fi.swz[a] == 1) ? regs[argR[a]].c[0] : regs[argR[a]].c[l];
                     };

                     switch (eb)
                     {
                        case ElemBuiltin::Sin:
                           for (int l = 0; l < lanes; ++l) d.c[l] = SinCosF4<false>(laneF4(0, l));
                           break;
                        case ElemBuiltin::Cos:
                           for (int l = 0; l < lanes; ++l) d.c[l] = SinCosF4<true>(laneF4(0, l));
                           break;
                        case ElemBuiltin::Abs:
                           for (int l = 0; l < lanes; ++l) d.c[l] = Abs(laneF4(0, l));
                           break;
                        case ElemBuiltin::Min:
                           for (int l = 0; l < lanes; ++l) d.c[l] = Min(laneF4(0, l), laneF4(1, l));
                           break;
                        case ElemBuiltin::Max:
                           for (int l = 0; l < lanes; ++l) d.c[l] = Max(laneF4(0, l), laneF4(1, l));
                           break;
                        case ElemBuiltin::Clamp:
                           for (int l = 0; l < lanes; ++l) d.c[l] = Clamp(laneF4(0, l), laneF4(1, l), laneF4(2, l));
                           break;
                        case ElemBuiltin::Lerp:
                           for (int l = 0; l < lanes; ++l)
                           {
                              F4 a = laneF4(0, l);
                              d.c[l] = a + laneF4(2, l) * (laneF4(1, l) - a);
                           }
                           break;
                        case ElemBuiltin::Step:
                           for (int l = 0; l < lanes; ++l)
                              d.c[l] = SelectLess(laneF4(1, l), laneF4(0, l), kZero, kOne);
                           break;
                        case ElemBuiltin::Smoothstep:
                           for (int l = 0; l < lanes; ++l)
                           {
                              F4 e0 = laneF4(0, l);
                              F4 e1 = laneF4(1, l);
                              F4 x = laneF4(2, l);
                              F4 diff = e1 - e0;
                              F4 t = Clamp(SafeDivF4(x - e0, diff), kZero, kOne);
                              F4 smooth = t * t * (kThree - kTwo * t);
                              F4 deg = SelectLess(x, e0, kZero, kOne);
                              d.c[l] = SelectNonZeroF4(diff, smooth, deg);
                           }
                           break;
                        case ElemBuiltin::If:
                        {
                           F4 cond = regs[fi.a0].c[0];
                           for (int l = 0; l < lanes; ++l)
                              d.c[l] = SelectNonZeroF4(cond, laneF4(1, l), laneF4(2, l));
                           break;
                        }
                        case ElemBuiltin::Floor:
                           for (int l = 0; l < lanes; ++l) d.c[l] = FloorF4(laneF4(0, l));
                           break;
                        case ElemBuiltin::Ceil:
                           for (int l = 0; l < lanes; ++l) d.c[l] = CeilF4(laneF4(0, l));
                           break;
                        case ElemBuiltin::Round:
                           for (int l = 0; l < lanes; ++l) d.c[l] = FloorF4(laneF4(0, l) + kHalf);
                           break;
                        case ElemBuiltin::Fract:
                           for (int l = 0; l < lanes; ++l)
                           {
                              F4 x = laneF4(0, l);
                              d.c[l] = x - FloorF4(x);
                           }
                           break;
                        case ElemBuiltin::Sqrt:
                           for (int l = 0; l < lanes; ++l) d.c[l] = SqrtF4(laneF4(0, l));
                           break;
                        case ElemBuiltin::Sign:
                           for (int l = 0; l < lanes; ++l)
                           {
                              F4 x = laneF4(0, l);
                              F4 pos = SelectLess(kZero, x, kOne, kZero);
                              d.c[l] = SelectLess(x, kZero, F4(-1.0f), pos);
                           }
                           break;
                        case ElemBuiltin::Length:
                        {
                           const SimdReg& a0 = regs[fi.a0];
                           const int n = std::max(1, std::min(4, (int)fi.swz[0]));
                           F4 sum = a0.c[0] * a0.c[0];
                           for (int l = 1; l < n; ++l) sum += a0.c[l] * a0.c[l];
                           d.c[0] = SqrtF4(sum);
                           break;
                        }
                        case ElemBuiltin::Normalize:
                        {
                           const SimdReg& a0 = regs[fi.a0];
                           const int n = std::max(1, std::min(4, (int)fi.swz[0]));
                           F4 sum = a0.c[0] * a0.c[0];
                           for (int l = 1; l < n; ++l) sum += a0.c[l] * a0.c[l];
                           F4 len = SqrtF4(sum);
                           F4 valid = SelectLess(F4(1e-20f), len, kOne, kZero);
                           F4 safeLen = SelectNonZeroF4(valid, len, kOne);
                           F4 invLen = SelectNonZeroF4(valid, kOne / safeLen, kZero);
                           for (int l = 0; l < lanes; ++l)
                              d.c[l] = (l < n) ? (a0.c[l] * invLen) : kZero;
                           break;
                        }
                        case ElemBuiltin::Distance:
                        {
                           const SimdReg& a0 = regs[fi.a0];
                           const SimdReg& a1 = regs[fi.a1];
                           const int n = std::max(1, std::min(4, (int)std::max(fi.swz[0], fi.swz[1])));
                           F4 diff0 = a0.c[0] - a1.c[0];
                           F4 sum = diff0 * diff0;
                           for (int l = 1; l < n; ++l) { F4 dl = a0.c[l] - a1.c[l]; sum += dl * dl; }
                           d.c[0] = SqrtF4(sum);
                           break;
                        }
                        case ElemBuiltin::Dot:
                        {
                           const SimdReg& a0 = regs[fi.a0];
                           const SimdReg& a1 = regs[fi.a1];
                           const int n = std::max(1, std::min(4, (int)std::max(fi.swz[0], fi.swz[1])));
                           F4 sum = a0.c[0] * a1.c[0];
                           for (int l = 1; l < n; ++l) sum += a0.c[l] * a1.c[l];
                           d.c[0] = sum;
                           break;
                        }
                        case ElemBuiltin::Cross:
                        {
                           const SimdReg& a0 = regs[fi.a0];
                           const SimdReg& a1 = regs[fi.a1];
                           F4 r0 = a0.c[1] * a1.c[2] - a0.c[2] * a1.c[1];
                           F4 r1 = a0.c[2] * a1.c[0] - a0.c[0] * a1.c[2];
                           F4 r2 = a0.c[0] * a1.c[1] - a0.c[1] * a1.c[0];
                           d.c[0] = r0; d.c[1] = r1; d.c[2] = r2;
                           break;
                        }
                        default:
                        {
                           // Scalar-per-element fallback for rare/transcendental/noise builtins
                           // (exp, log, tan, tanh, pow, mod, fmod, atan2, rand, sh, noise*, phase*).
                           for (int l = 0; l < lanes; ++l)
                           {
                              float a0v[4] = {0}, a1v[4] = {0}, a2v[4] = {0}, a3v[4] = {0}, rv[4] = {0};
                              if (fi.argCount > 0) laneF4(0, l).Store(a0v);
                              if (fi.argCount > 1) laneF4(1, l).Store(a1v);
                              if (fi.argCount > 2) laneF4(2, l).Store(a2v);
                              if (fi.argCount > 3) laneF4(3, l).Store(a3v);

                              if (eb == ElemBuiltin::Exp)
                                 for (int m = 0; m < 4; ++m) rv[m] = (float)Rule::Exp((double)a0v[m]);
                              else if (eb == ElemBuiltin::Log)
                                 for (int m = 0; m < 4; ++m) rv[m] = (float)Rule::Log((double)a0v[m]);
                              else if (eb == ElemBuiltin::Tan)
                                 for (int m = 0; m < 4; ++m) rv[m] = std::tan(a0v[m]);
                              else if (eb == ElemBuiltin::Tanh)
                                 for (int m = 0; m < 4; ++m) rv[m] = std::tanh(a0v[m]);
                              else if (eb == ElemBuiltin::Pow)
                                 for (int m = 0; m < 4; ++m) rv[m] = (float)Rule::Pow((double)a0v[m], (double)a1v[m]);
                              else if (eb == ElemBuiltin::Mod || eb == ElemBuiltin::Fmod)
                                 for (int m = 0; m < 4; ++m) rv[m] = (a1v[m] != 0.0f) ? std::fmod(a0v[m], a1v[m]) : 0.0f;
                              else if (eb == ElemBuiltin::Atan2)
                                 for (int m = 0; m < 4; ++m) rv[m] = (float)Rule::Atan2((double)a0v[m], (double)a1v[m]);
                              else if (eb == ElemBuiltin::Rand || eb == ElemBuiltin::Sh)
                              {
                                 for (int m = 0; m < 4; ++m)
                                 {
                                    double rMin = 0.0, rMax = 1.0, rSpeed = 1.0, rSeed = 0.0;
                                    if (fi.argCount == 1) rSpeed = a0v[m];
                                    else if (fi.argCount >= 2)
                                    {
                                       rMin = a0v[m]; rMax = a1v[m];
                                       if (fi.argCount >= 3) rSpeed = a2v[m];
                                       if (fi.argCount >= 4) rSeed = a3v[m];
                                    }
                                    rv[m] = (float)((eb == ElemBuiltin::Sh) ? Sh(rMin, rMax, rSpeed, rSeed, env.t)
                                                                            : Rand(rMin, rMax, rSpeed, rSeed, env.t));
                                 }
                              }
                              else if (eb >= ElemBuiltin::PhaseBend && eb <= ElemBuiltin::PhaseFormant)
                              {
                                 PhaseShape::Kind pk = PhaseShape::Kind::Bend;
                                 if (eb == ElemBuiltin::PhasePinch) pk = PhaseShape::Kind::Pinch;
                                 else if (eb == ElemBuiltin::PhaseMirror) pk = PhaseShape::Kind::Mirror;
                                 else if (eb == ElemBuiltin::PhaseSkew) pk = PhaseShape::Kind::Skew;
                                 else if (eb == ElemBuiltin::PhaseFormant) pk = PhaseShape::Kind::Formant;
                                 for (int m = 0; m < 4; ++m) rv[m] = (float)PhaseShape::Apply(pk, (double)a0v[m], (double)a1v[m]);
                              }
                              else if (eb >= ElemBuiltin::Noise3 && eb <= ElemBuiltin::White &&
                                       fi.l0 < noiseNames.size() && noiseNames[fi.l0])
                              {
                                 // Noise builtins write all lanes at once; handle once on l == 0
                                 if (l == 0)
                                 {
                                    float outLanes[3][4] = {};
                                    float argBuf[4][4][4] = {};
                                    for (int a = 0; a < fi.argCount; ++a)
                                       for (int al = 0; al < std::max((int)fi.swz[a], 1) && al < 4; ++al)
                                          regs[argR[a]].c[al].Store(argBuf[a][al]);
                                    for (int m = 0; m < 4; ++m)
                                    {
                                       double flat[8] = {0}, res[3] = {0, 0, 0};
                                       int n = 0;
                                       for (int a = 0; a < fi.argCount; ++a)
                                          for (int al = 0; al < std::max((int)fi.swz[a], 1) && n < 8; ++al)
                                             flat[n++] = (double)argBuf[a][al][m];
                                       EvalNoiseBuiltin(*noiseNames[fi.l0], flat, n, res);
                                       for (int ol = 0; ol < lanes && ol < 3; ++ol) outLanes[ol][m] = (float)res[ol];
                                    }
                                    for (int ol = 0; ol < lanes && ol < 3; ++ol) d.c[ol] = F4::Load(outLanes[ol]);
                                 }
                                 break;
                              }
                              d.c[l] = F4::Load(rv);
                           }
                           break;
                        }
                     }
                     break;
                  }

                  default:
                     break;
               }
            }
         }
      }
   }

   bool ElementVM::RunPrologue(const ElementProgram& prog, size_t count, const ExecutionEnv& env, std::string& outError)
   {
      outError.clear();
      if (mFrameRegisters.size() < (size_t)prog.prologue.numRegisters)
         mFrameRegisters.resize(prog.prologue.numRegisters);
      mFrameVars.clear();
      ElementExecContext frameCtx;
      frameCtx.inElementLoop = false;
      frameCtx.count = count;
      bool ran = false;
      return ExecuteBlock(prog.prologue, mFrameRegisters, env, frameCtx, ran, outError);
   }

   int ElementVM::ResolveName(const std::string& name, const ExecutionEnv& env, size_t count, double out[4]) const
   {
      for (int l = 0; l < 4; ++l) out[l] = 0.0;
      auto it = mFrameVars.find(name);
      if (it != mFrameVars.end())
      {
         for (int l = 0; l < 4; ++l) out[l] = it->second.v[l];
         return std::max(1, std::min(4, it->second.lanes));
      }
      LoadEnvScalar(name, env, count, out[0]);
      return 1;
   }

   bool ElementVM::Execute(const ElementProgram& prog,
                           ElementStore& store,
                           const ExecutionEnv& env,
                           std::string& outError)
   {
      outError.clear();

      // Allocate / size register banks
      if (mFrameRegisters.size() < (size_t)prog.prologue.numRegisters)
         mFrameRegisters.resize(prog.prologue.numRegisters);
      if (mLoopRegisters.size() < (size_t)prog.loop.numRegisters)
         mLoopRegisters.resize(prog.loop.numRegisters);

      mFrameVars.clear();

      size_t count = store.Count();

      // 1. Run Prologue (Frame domain) ONCE per cook (Field spec 5.5)
      // The counter is bumped only once the prologue has actually executed an
      // instruction. Bumping it unconditionally made "prologue ran exactly 1
      // time" true even for an EMPTY prologue, so the hoisting assertion could not
      // fail - and a test that cannot fail is not a test (field-testing 0.2).
      ElementExecContext frameCtx;
      frameCtx.inElementLoop = false;
      frameCtx.count = count;
      frameCtx.store = &store;

      bool prologueRanAnInstruction = false;
      if (!ExecuteBlock(prog.prologue, mFrameRegisters, env, frameCtx, prologueRanAnInstruction, outError))
         return false;

      if (prologueRanAnInstruction)
         prog.prologueEvalCount++;

      // 2. Run Element Loop per element (0..store.Count()-1)
      if (count > 0)
      {
         // Build step 23 (OPEN-B): snapshot the bases this kernel reads with
         // `.at()`, ONCE, before any element runs. Every neighbour read then sees
         // the cook's input - the incoming mesh for an attribute, the previous
         // cook's value for an element state cell - so the loop is a pure function
         // of its input and element order cannot change the result. Only the
         // named bases are copied: a kernel with no `.at()` copies nothing.
         for (const auto& nb : prog.neighbourBases)
         {
            const std::string& name = nb.first;
            const int lanes = nb.second;

            std::vector<std::vector<float>>& dst = mNeighbourSnapshot[name];
            if ((int)dst.size() < lanes) dst.resize(lanes);

            const std::vector<float>* src[4] = { nullptr, nullptr, nullptr, nullptr };
            if (name == "P") { src[0] = &store.Px(); src[1] = &store.Py(); src[2] = &store.Pz(); }
            else if (name == "N") { src[0] = &store.Nx(); src[1] = &store.Ny(); src[2] = &store.Nz(); }
            else if (name == "uv") { src[0] = &store.U(); src[1] = &store.V(); }
            else if (name == "Cd") { src[0] = &store.Cr(); src[1] = &store.Cg(); src[2] = &store.Cb(); }
            else if (store.HasAttrib(name))
            {
               for (int l = 0; l < lanes && l < 4; ++l)
                  src[l] = store.GetAttribLane(name, l);
            }
            else if (env.state && env.state->HasCell(name))
            {
               const StateCell* cell = env.state->FindCell(name);
               if (cell && cell->domain == Domain::Element)
               {
                  for (int l = 0; l < lanes && l < cell->lanes && l < 4; ++l)
                     src[l] = env.state->GetElementLane((size_t)(cell->slotOffset + l));
               }
            }

            for (int l = 0; l < lanes && l < 4; ++l)
            {
               if (src[l]) dst[l] = *src[l];
               else dst[l].assign(count, 0.0f);
            }
         }

         ElementExecContext elemCtx;
         elemCtx.inElementLoop = true;
         elemCtx.count = count;
         elemCtx.store = &store;
         elemCtx.px = store.Px().data();
         elemCtx.py = store.Py().data();
         elemCtx.pz = store.Pz().data();
         elemCtx.nx = store.Nx().data();
         elemCtx.ny = store.Ny().data();
         elemCtx.nz = store.Nz().data();
         elemCtx.u = store.U().data();
         elemCtx.v = store.V().data();
         elemCtx.cr = store.Cr().data();
         elemCtx.cg = store.Cg().data();
         elemCtx.cb = store.Cb().data();

         // Phase 3: Lower prog.loop into a compact 20-byte POD FastInst stream once per cook,
         // resolving all per-cook store/state/neighbour pointers and hoisting single-def loop-invariant
         // loads (constants, count, params, env scalars, frame vars, frame cells) out of the loop.
         bool canUseFast = (prog.loop.numRegisters < 65535 && !prog.loop.code.empty());
         if (canUseFast)
         {
            for (const ElemInstruction& li : prog.loop.code)
            {
               if (li.op == ElemOpcode::OpStoreFrameVar ||
                   li.op == ElemOpcode::OpReduceElementAttrib ||
                   li.argRegs.size() > 4)
               {
                  canUseFast = false;
                  break;
               }
            }
         }

         if (canUseFast)
         {
            const auto& code = prog.loop.code;
            std::vector<ConstantVector> consts = prog.loop.constants;
            const size_t nInst = code.size();
            const int nRegs = std::max(1, prog.loop.numRegisters);

            // Count how many instructions write each register so we only hoist
            // single-def invariant registers (safe even across branches and loops).
            std::vector<int> defCount(nRegs, 0);
            for (const ElemInstruction& li : code)
               if (InstWritesDst(li.op) && li.dst >= 0 && li.dst < nRegs)
                  defCount[li.dst]++;

            std::vector<FastInst> fastCode;
            fastCode.reserve(nInst);
            std::vector<FastBind> fastBinds;
            std::vector<const std::string*> noiseNames;
            std::vector<int> oldToNew(nInst + 1, 0);

            for (size_t pc = 0; pc < nInst; ++pc)
            {
               oldToNew[pc] = (int)fastCode.size();
               const ElemInstruction& inst = code[pc];
               const bool singleDef = (InstWritesDst(inst.op) && inst.dst >= 0 && inst.dst < nRegs && defCount[inst.dst] == 1);

               switch (inst.op)
               {
                  case ElemOpcode::OpReturn:
                  {
                     FastInst fi;
                     fi.op = FastOp::Return;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpLoadConst:
                  {
                     if (singleDef)
                     {
                        const ConstantVector& cv = consts[inst.src1];
                        VectorResult& d = mLoopRegisters[inst.dst];
                        d.lanes = cv.lanes;
                        for (int l = 0; l < cv.lanes; ++l) d.v[l] = cv.v[l];
                        break; // hoisted out of element loop!
                     }
                     FastInst fi;
                     fi.op = FastOp::LoadConst;
                     fi.dst = (uint16_t)inst.dst;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.lanes = (uint8_t)inst.lanes;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpLoadCount:
                  {
                     if (singleDef)
                     {
                        mLoopRegisters[inst.dst].lanes = 1;
                        mLoopRegisters[inst.dst].v[0] = (double)count;
                        break; // hoisted!
                     }
                     FastInst fi;
                     fi.op = FastOp::LoadCount;
                     fi.dst = (uint16_t)inst.dst;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpLoadP:
                  case ElemOpcode::OpLoadN:
                  case ElemOpcode::OpLoadUv:
                  case ElemOpcode::OpLoadCd:
                  case ElemOpcode::OpLoadIndex:
                  {
                     FastInst fi;
                     if (inst.op == ElemOpcode::OpLoadP) fi.op = FastOp::LoadP;
                     else if (inst.op == ElemOpcode::OpLoadN) fi.op = FastOp::LoadN;
                     else if (inst.op == ElemOpcode::OpLoadUv) fi.op = FastOp::LoadUv;
                     else if (inst.op == ElemOpcode::OpLoadCd) fi.op = FastOp::LoadCd;
                     else fi.op = FastOp::LoadIndex;
                     fi.dst = (uint16_t)inst.dst;
                     fi.lanes = (uint8_t)inst.lanes;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpLoadVar:
                  case ElemOpcode::OpLoadAttrib:
                  case ElemOpcode::OpLoadState:
                  case ElemOpcode::OpLoadFrameVar:
                  {
                     // Resolve name ONCE per cook
                     bool resolvedInvariant = false;
                     VectorResult invVal;

                     if (env.state && env.state->HasCell(inst.stringData))
                     {
                        const auto* cell = env.state->FindCell(inst.stringData);
                        if (cell)
                        {
                           if (cell->domain == Domain::Element)
                           {
                              FastBind b;
                              b.lanes = cell->lanes;
                              b.allFullCount = true;
                              for (int l = 0; l < cell->lanes && l < 4; ++l)
                              {
                                 auto* lv = env.state->GetElementLane((size_t)(cell->slotOffset + l));
                                 b.rPtr[l] = lv ? lv->data() : nullptr;
                                 b.size[l] = lv ? lv->size() : 0;
                                 if (!b.rPtr[l] || b.size[l] < count) b.allFullCount = false;
                              }
                              uint16_t bindIdx = (uint16_t)fastBinds.size();
                              fastBinds.push_back(b);
                              FastInst fi;
                              fi.op = FastOp::LoadRawElem;
                              fi.dst = (uint16_t)inst.dst;
                              fi.a0 = bindIdx;
                              fi.lanes = (uint8_t)cell->lanes;
                              fastCode.push_back(fi);
                              break;
                           }
                           else
                           {
                              invVal.lanes = cell->lanes;
                              for (int l = 0; l < cell->lanes && l < 4; ++l)
                              {
                                 const float* fVal = env.state->GetFrameValue((size_t)(cell->slotOffset + l));
                                 invVal.v[l] = fVal ? (double)*fVal : 0.0;
                              }
                              resolvedInvariant = true;
                           }
                        }
                     }
                     else if (store.HasAttrib(inst.stringData))
                     {
                        FastBind b;
                        b.lanes = inst.lanes;
                        b.allFullCount = true;
                        for (int l = 0; l < inst.lanes && l < 4; ++l)
                        {
                           const auto* lv = store.GetAttribLane(inst.stringData, l);
                           b.rPtr[l] = lv ? lv->data() : nullptr;
                           b.size[l] = lv ? lv->size() : 0;
                           if (!b.rPtr[l] || b.size[l] < count) b.allFullCount = false;
                        }
                        uint16_t bindIdx = (uint16_t)fastBinds.size();
                        fastBinds.push_back(b);
                        FastInst fi;
                        fi.op = FastOp::LoadRawElem;
                        fi.dst = (uint16_t)inst.dst;
                        fi.a0 = bindIdx;
                        fi.lanes = (uint8_t)inst.lanes;
                        fastCode.push_back(fi);
                        break;
                     }
                     else
                     {
                        auto it = mFrameVars.find(inst.stringData);
                        if (it != mFrameVars.end())
                        {
                           invVal = it->second;
                           resolvedInvariant = true;
                        }
                        else
                        {
                           double val = 0.0;
                           LoadEnvScalar(inst.stringData, env, count, val);
                           invVal.lanes = 1;
                           invVal.v[0] = val;
                           resolvedInvariant = true;
                        }
                     }

                     if (resolvedInvariant)
                     {
                        if (singleDef)
                        {
                           mLoopRegisters[inst.dst] = invVal;
                           break; // hoisted out of element loop!
                        }
                        ConstantVector cv;
                        cv.lanes = invVal.lanes;
                        for (int l = 0; l < 4; ++l) cv.v[l] = invVal.v[l];
                        uint16_t cIdx = (uint16_t)consts.size();
                        consts.push_back(cv);
                        FastInst fi;
                        fi.op = FastOp::LoadConst;
                        fi.dst = (uint16_t)inst.dst;
                        fi.a0 = cIdx;
                        fi.lanes = (uint8_t)invVal.lanes;
                        fastCode.push_back(fi);
                     }
                     break;
                  }
                  case ElemOpcode::OpLoadNeighbour:
                  {
                     FastBind b;
                     b.lanes = inst.lanes;
                     b.allFullCount = true;
                     auto snap = mNeighbourSnapshot.find(inst.stringData);
                     for (int l = 0; l < inst.lanes && l < 4; ++l)
                     {
                        if (snap != mNeighbourSnapshot.end() && l < (int)snap->second.size())
                        {
                           b.rPtr[l] = snap->second[l].data();
                           b.size[l] = snap->second[l].size();
                        }
                        if (!b.rPtr[l] || b.size[l] < count) b.allFullCount = false;
                     }
                     uint16_t bindIdx = (uint16_t)fastBinds.size();
                     fastBinds.push_back(b);
                     FastInst fi;
                     fi.op = FastOp::LoadNeighbourRaw;
                     fi.dst = (uint16_t)inst.dst;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.a1 = bindIdx;
                     fi.lanes = (uint8_t)inst.lanes;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpStoreP:
                  case ElemOpcode::OpStoreN:
                  case ElemOpcode::OpStoreUv:
                  case ElemOpcode::OpStoreCd:
                  {
                     FastInst fi;
                     if (inst.op == ElemOpcode::OpStoreP) fi.op = FastOp::StoreP;
                     else if (inst.op == ElemOpcode::OpStoreN) fi.op = FastOp::StoreN;
                     else if (inst.op == ElemOpcode::OpStoreUv) fi.op = FastOp::StoreUv;
                     else fi.op = FastOp::StoreCd;
                     fi.sub = (uint8_t)inst.compoundOp;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.l0 = (uint8_t)inst.src1Lanes;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpStorePComp:
                  case ElemOpcode::OpStoreNComp:
                  case ElemOpcode::OpStoreUvComp:
                  case ElemOpcode::OpStoreCdComp:
                  {
                     FastInst fi;
                     if (inst.op == ElemOpcode::OpStorePComp) fi.op = FastOp::StorePComp;
                     else if (inst.op == ElemOpcode::OpStoreNComp) fi.op = FastOp::StoreNComp;
                     else if (inst.op == ElemOpcode::OpStoreUvComp) fi.op = FastOp::StoreUvComp;
                     else fi.op = FastOp::StoreCdComp;
                     fi.sub = (uint8_t)inst.compoundOp;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.argCount = (uint8_t)inst.swizzleCount;
                     for (int k = 0; k < 4; ++k) fi.swz[k] = inst.swizzleIndices[k];
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpStoreAttrib:
                  case ElemOpcode::OpStoreAttribComp:
                  case ElemOpcode::OpStoreState:
                  case ElemOpcode::OpStoreStateComp:
                  {
                     const bool isComp = (inst.op == ElemOpcode::OpStoreAttribComp ||
                                          inst.op == ElemOpcode::OpStoreStateComp);
                     const bool isState = (inst.op == ElemOpcode::OpStoreState ||
                                           inst.op == ElemOpcode::OpStoreStateComp);
                     std::string name = inst.stringData;
                     ElemCompoundOp cop = inst.compoundOp;
                     if (!isState)
                     {
                        size_t colon = inst.stringData.find(':');
                        if (colon != std::string::npos)
                        {
                           name = inst.stringData.substr(0, colon);
                           if (cop == ElemCompoundOp::Assign && colon + 1 < inst.stringData.size())
                              cop = ResolveCompoundOp(inst.stringData.substr(colon + 1));
                        }
                     }

                     if (env.state && env.state->HasCell(name))
                     {
                        const auto* cell = env.state->FindCell(name);
                        if (cell)
                        {
                           FastBind b;
                           b.lanes = cell->lanes;
                           b.allFullCount = true;
                           for (int l = 0; l < cell->lanes && l < 4; ++l)
                           {
                              if (cell->domain == Domain::Element)
                              {
                                 auto* lv = env.state->GetElementLane((size_t)(cell->slotOffset + l));
                                 b.wPtr[l] = lv ? lv->data() : nullptr;
                                 b.size[l] = lv ? lv->size() : 0;
                                 if (!b.wPtr[l] || b.size[l] < count) b.allFullCount = false;
                              }
                              else
                              {
                                 b.wPtr[l] = env.state->GetFrameValue((size_t)(cell->slotOffset + l));
                                 b.size[l] = b.wPtr[l] ? 1 : 0;
                              }
                           }
                           uint16_t bindIdx = (uint16_t)fastBinds.size();
                           fastBinds.push_back(b);
                           FastInst fi;
                           if (cell->domain == Domain::Element)
                              fi.op = isComp ? FastOp::StoreRawElemComp : FastOp::StoreRawElem;
                           else
                              fi.op = isComp ? FastOp::StoreRawFrameComp : FastOp::StoreRawFrame;
                           fi.sub = (uint8_t)cop;
                           fi.a0 = (uint16_t)inst.src1;
                           fi.a1 = bindIdx;
                           fi.l0 = (uint8_t)inst.src1Lanes;
                           fi.argCount = (uint8_t)inst.swizzleCount;
                           for (int k = 0; k < 4; ++k) fi.swz[k] = inst.swizzleIndices[k];
                           fastCode.push_back(fi);
                        }
                     }
                     else if (store.HasAttrib(name))
                     {
                        FastBind b;
                        b.lanes = inst.lanes;
                        b.allFullCount = true;
                        for (int l = 0; l < 4; ++l)
                        {
                           auto* lv = store.GetAttribLane(name, l);
                           b.wPtr[l] = lv ? lv->data() : nullptr;
                           b.size[l] = lv ? lv->size() : 0;
                           if (l < inst.lanes && (!b.wPtr[l] || b.size[l] < count)) b.allFullCount = false;
                        }
                        uint16_t bindIdx = (uint16_t)fastBinds.size();
                        fastBinds.push_back(b);
                        FastInst fi;
                        fi.op = isComp ? FastOp::StoreRawElemComp : FastOp::StoreRawElem;
                        fi.sub = (uint8_t)cop;
                        fi.a0 = (uint16_t)inst.src1;
                        fi.a1 = bindIdx;
                        fi.l0 = (uint8_t)inst.lanes; // StoreAttrib checks s.lanes at runtime
                        fi.argCount = (uint8_t)inst.swizzleCount;
                        for (int k = 0; k < 4; ++k) fi.swz[k] = inst.swizzleIndices[k];
                        fastCode.push_back(fi);
                     }
                     break;
                  }
                  case ElemOpcode::OpAdd:
                  case ElemOpcode::OpSub:
                  case ElemOpcode::OpMul:
                  case ElemOpcode::OpDiv:
                  case ElemOpcode::OpMod:
                  case ElemOpcode::OpPow:
                  {
                     FastInst fi;
                     if (inst.lanes == 1 && inst.op == ElemOpcode::OpAdd) fi.op = FastOp::Add1;
                     else if (inst.lanes == 1 && inst.op == ElemOpcode::OpSub) fi.op = FastOp::Sub1;
                     else if (inst.lanes == 1 && inst.op == ElemOpcode::OpMul) fi.op = FastOp::Mul1;
                     else if (inst.lanes == 1 && inst.op == ElemOpcode::OpDiv) fi.op = FastOp::Div1;
                     else if (inst.op == ElemOpcode::OpAdd) fi.op = FastOp::AddN;
                     else if (inst.op == ElemOpcode::OpSub) fi.op = FastOp::SubN;
                     else if (inst.op == ElemOpcode::OpMul) fi.op = FastOp::MulN;
                     else if (inst.op == ElemOpcode::OpDiv) fi.op = FastOp::DivN;
                     else if (inst.op == ElemOpcode::OpMod) fi.op = FastOp::Mod;
                     else fi.op = FastOp::Pow;
                     fi.dst = (uint16_t)inst.dst;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.a1 = (uint16_t)inst.src2;
                     fi.lanes = (uint8_t)inst.lanes;
                     fi.l0 = (uint8_t)inst.src1Lanes;
                     fi.l1 = (uint8_t)inst.src2Lanes;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpLess:
                  case ElemOpcode::OpLessEqual:
                  case ElemOpcode::OpGreater:
                  case ElemOpcode::OpGreaterEqual:
                  case ElemOpcode::OpEqual:
                  case ElemOpcode::OpNotEqual:
                  case ElemOpcode::OpLogicalAnd:
                  case ElemOpcode::OpLogicalOr:
                  {
                     FastInst fi;
                     if (inst.op == ElemOpcode::OpLess) fi.op = FastOp::Less;
                     else if (inst.op == ElemOpcode::OpLessEqual) fi.op = FastOp::LessEqual;
                     else if (inst.op == ElemOpcode::OpGreater) fi.op = FastOp::Greater;
                     else if (inst.op == ElemOpcode::OpGreaterEqual) fi.op = FastOp::GreaterEqual;
                     else if (inst.op == ElemOpcode::OpEqual) fi.op = FastOp::Equal;
                     else if (inst.op == ElemOpcode::OpNotEqual) fi.op = FastOp::NotEqual;
                     else if (inst.op == ElemOpcode::OpLogicalAnd) fi.op = FastOp::LogicalAnd;
                     else fi.op = FastOp::LogicalOr;
                     fi.dst = (uint16_t)inst.dst;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.a1 = (uint16_t)inst.src2;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpNeg:
                  case ElemOpcode::OpNot:
                  {
                     FastInst fi;
                     fi.op = (inst.op == ElemOpcode::OpNeg) ? FastOp::Neg : FastOp::Not;
                     fi.dst = (uint16_t)inst.dst;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.lanes = (uint8_t)inst.lanes;
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpSwizzle:
                  {
                     FastInst fi;
                     fi.op = FastOp::Swizzle;
                     fi.dst = (uint16_t)inst.dst;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.lanes = (uint8_t)inst.lanes;
                     for (int k = 0; k < 4; ++k) fi.swz[k] = inst.swizzleIndices[k];
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpVecCtor:
                  {
                     FastInst fi;
                     fi.op = FastOp::VecCtor;
                     fi.dst = (uint16_t)inst.dst;
                     fi.lanes = (uint8_t)inst.lanes;
                     fi.argCount = (uint8_t)inst.argRegs.size();
                     if (fi.argCount > 0) fi.a0 = (uint16_t)inst.argRegs[0];
                     if (fi.argCount > 1) fi.a1 = (uint16_t)inst.argRegs[1];
                     if (fi.argCount > 2) fi.a2 = (uint16_t)inst.argRegs[2];
                     if (fi.argCount > 3) fi.a3 = (uint16_t)inst.argRegs[3];
                     for (int k = 0; k < fi.argCount && k < 4; ++k)
                        fi.swz[k] = (uint8_t)((size_t)k < inst.argLanes.size() ? inst.argLanes[k] : 1);
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpCallBuiltin:
                  {
                     FastInst fi;
                     fi.op = FastOp::CallBuiltin;
                     ElemBuiltin eb = (inst.builtin != ElemBuiltin::None) ? inst.builtin : ResolveElemBuiltin(inst.stringData);
                     fi.sub = (uint8_t)eb;
                     fi.dst = (uint16_t)inst.dst;
                     fi.lanes = (uint8_t)inst.lanes;
                     fi.argCount = (uint8_t)inst.argRegs.size();
                     if (fi.argCount > 0) fi.a0 = (uint16_t)inst.argRegs[0];
                     if (fi.argCount > 1) fi.a1 = (uint16_t)inst.argRegs[1];
                     if (fi.argCount > 2) fi.a2 = (uint16_t)inst.argRegs[2];
                     if (fi.argCount > 3) fi.a3 = (uint16_t)inst.argRegs[3];
                     for (int k = 0; k < fi.argCount && k < 4; ++k)
                        fi.swz[k] = (uint8_t)((size_t)k < inst.argLanes.size() ? inst.argLanes[k] : 1);
                     if (eb >= ElemBuiltin::Noise3 && eb <= ElemBuiltin::White)
                     {
                        fi.l0 = (uint8_t)noiseNames.size();
                        noiseNames.push_back(&inst.stringData);
                     }
                     else
                     {
                        fi.l0 = 255;
                     }
                     fastCode.push_back(fi);
                     break;
                  }
                  case ElemOpcode::OpJumpIfFalse:
                  case ElemOpcode::OpJump:
                  {
                     FastInst fi;
                     fi.op = (inst.op == ElemOpcode::OpJumpIfFalse) ? FastOp::JumpIfFalse : FastOp::Jump;
                     fi.a0 = (uint16_t)inst.src1;
                     fi.a1 = (uint16_t)inst.jumpTarget; // remapped below
                     fastCode.push_back(fi);
                     break;
                  }
                  default:
                     canUseFast = false;
                     break;
               }
               if (!canUseFast) break;
            }
            oldToNew[nInst] = (int)fastCode.size();

            if (canUseFast)
            {
               for (FastInst& fi : fastCode)
               {
                  if (fi.op == FastOp::Jump || fi.op == FastOp::JumpIfFalse)
                     fi.a1 = (uint16_t)oldToNew[fi.a1];
               }

               prog.elementEvalCount += count;
               const size_t simdEnd = count & ~size_t(3);
               if (simdEnd >= 4 && CanRunFastSimd4(fastCode))
               {
                  std::vector<SimdReg> simdRegs(nRegs);
                  for (int r = 0; r < nRegs; ++r)
                  {
                     const VectorResult& vr = mLoopRegisters[r];
                     for (int l = 0; l < 4; ++l)
                        simdRegs[r].c[l] = F4((float)vr.v[l]);
                  }
                  ExecuteFastSimd4Range(fastCode, consts, fastBinds, noiseNames,
                                        simdRegs.data(), env, elemCtx, simdEnd, count);
                  if (simdEnd < count)
                  {
                     ExecuteFastScalarRange(fastCode, consts, fastBinds, noiseNames,
                                            mLoopRegisters.data(), env, elemCtx, simdEnd, count);
                  }
               }
               else
               {
                  ExecuteFastScalarRange(fastCode, consts, fastBinds, noiseNames,
                                         mLoopRegisters.data(), env, elemCtx, 0, count);
               }
            }
         }

         if (!canUseFast)
         {
            // Per-instruction resolution cache for this cook's loop loads. An environment scalar is
            // only cached when no loop instruction can write a frame variable of that name.
            mLoadBinds.assign(prog.loop.code.size(), ElementLoadBind {});
            elemCtx.binds = mLoadBinds.data();
            elemCtx.bindEnvScalars = true;
            for (const ElemInstruction& li : prog.loop.code)
               if (li.op == ElemOpcode::OpStoreFrameVar)
               {
                  elemCtx.bindEnvScalars = false;
                  break;
               }

            for (size_t elemIdx = 0; elemIdx < count; ++elemIdx)
            {
               prog.elementEvalCount++;
               elemCtx.index = elemIdx;

               bool ranAnInstruction = false;
               if (!ExecuteBlock(prog.loop, mLoopRegisters, env, elemCtx, ranAnInstruction, outError))
                  return false;
            }
         }
      }

      // 3. Run PostLoop (Frame domain, but depends on this cook's element-loop
      // output - e.g. reduce.<op>(bareVar) over a plain element local). Must
      // run AFTER the element loop populates the reduced value's per-element
      // buffer for THIS cook, not before it like ordinary prologue code -
      // see ElementIRProgram::postLoop (FieldIR.h) for why the two can't
      // share one pass. Runs even when count == 0 - OpReduceElementAttrib
      // already defines a reduce over zero elements as 0.0.
      if (mFrameRegisters.size() < (size_t)prog.postLoop.numRegisters)
         mFrameRegisters.resize(prog.postLoop.numRegisters);

      bool postLoopRanAnInstruction = false;
      if (!ExecuteBlock(prog.postLoop, mFrameRegisters, env, frameCtx, postLoopRanAnInstruction, outError))
         return false;

      return true;
   }
}
