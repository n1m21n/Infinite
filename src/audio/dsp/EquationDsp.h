#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "PortableFft.h"

namespace EquationDsp
{
   constexpr int kFrameSize = 1024;
   constexpr int kMipLevels = 10;
   constexpr int kMaxHarmonics = kFrameSize / 2; // 512

   enum DomainMode
   {
      kDomainZeroToOne = 0,     // [0, 1]
      kDomainNegPiToPi = 1,     // [-pi, pi]
      kDomainNegOneToOne = 2,   // [-1, 1]
      kDomainCount
   };

   // Bank holding exact 10-level anti-aliased mip pyramid for one equation cycle
   struct EquationBank
   {
      std::vector<float> data; // kMipLevels * kFrameSize floats
      std::vector<float> previewCurve; // 1024 raw samples for UI graph

      EquationBank()
         : data(kMipLevels * kFrameSize, 0.0f)
         , previewCurve(kFrameSize, 0.0f)
      {
         // Default to sine wave
         for (int L = 0; L < kMipLevels; L++)
         {
            float* dst = data.data() + L * kFrameSize;
            for (int i = 0; i < kFrameSize; i++)
            {
               const float val = sinf(6.28318530717958647692f * (float)i / (float)kFrameSize);
               dst[i] = val;
               if (L == 0)
                  previewCurve[i] = val;
            }
         }
      }

      inline const float* Mip(int level) const
      {
         const int lvl = std::clamp(level, 0, kMipLevels - 1);
         return data.data() + lvl * kFrameSize;
      }
   };

   inline int MipForPhaseInc(double phaseInc)
   {
      if (phaseInc <= 0.0)
         return 0;
      const double maxHarmonic = 0.5 / phaseInc;
      int level = 0;
      int ceiling = kMaxHarmonics;
      while (level < kMipLevels - 1 && (double)ceiling > maxHarmonic)
      {
         ceiling >>= 1;
         level++;
      }
      return level;
   }

   inline float SampleBank(const EquationBank& bank, double phase01, double phaseInc)
   {
      phase01 -= floor(phase01);
      if (!(phase01 >= 0.0 && phase01 < 1.0)) // a non-finite pitch gives NaN here; the int cast below is UB on it
         phase01 = 0.0;
      const int mip = MipForPhaseInc(phaseInc);
      const float* frame = bank.Mip(mip);
      const double x = phase01 * (double)kFrameSize;
      const int i0 = (int)x & (kFrameSize - 1);
      const int i1 = (i0 + 1) & (kFrameSize - 1);
      const float fx = (float)(x - (double)i0);
      return frame[i0] + (frame[i1] - frame[i0]) * fx;
   }

   // -------------------------------------------------------------------------
   // Fast AST Expression Evaluator for y = f(x, a, b, c, d, t, pi)
   // -------------------------------------------------------------------------
   enum class TokenType
   {
      End,
      Number,
      Identifier,
      Plus,
      Minus,
      Mul,
      Div,
      Mod,
      Pow,
      LParen,
      RParen,
      Comma,
      Lt,
      Le,
      Gt,
      Ge,
      Eq,
      Ne,
      And,
      Or,
      Not
   };

   struct Token
   {
      TokenType type = TokenType::End;
      double numValue = 0.0;
      std::string strValue;
   };

   struct AstNode;
   using AstNodePtr = std::shared_ptr<AstNode>;

   enum class AstType
   {
      Constant,
      Variable,
      UnaryOp,
      BinaryOp,
      FunctionCall
   };

   enum class VarId : uint8_t
   {
      X, A, B, C, D, T, Pi, E, Phi
   };

   enum class FuncId : uint8_t
   {
      Unknown = 0,
      Sin, Cos, Tan, Asin, Acos, Atan, Atan2, Sinh, Cosh, Tanh,
      Abs, Sign, Sqrt, Cbrt, Exp, Log, Log2, Log10, Pow,
      Floor, Ceil, Round, Trunc, Min, Max, Clamp, Lerp, Step,
      Smoothstep, Sinc, Mod, Tri, Saw, Sqr, If
   };

   inline FuncId ResolveFuncId(const std::string& name)
   {
      if (name == "sin") return FuncId::Sin;
      if (name == "cos") return FuncId::Cos;
      if (name == "tan") return FuncId::Tan;
      if (name == "asin") return FuncId::Asin;
      if (name == "acos") return FuncId::Acos;
      if (name == "atan") return FuncId::Atan;
      if (name == "atan2") return FuncId::Atan2;
      if (name == "sinh") return FuncId::Sinh;
      if (name == "cosh") return FuncId::Cosh;
      if (name == "tanh") return FuncId::Tanh;
      if (name == "abs") return FuncId::Abs;
      if (name == "sign" || name == "sgn") return FuncId::Sign;
      if (name == "sqrt") return FuncId::Sqrt;
      if (name == "cbrt") return FuncId::Cbrt;
      if (name == "exp") return FuncId::Exp;
      if (name == "log" || name == "ln") return FuncId::Log;
      if (name == "log2") return FuncId::Log2;
      if (name == "log10") return FuncId::Log10;
      if (name == "pow") return FuncId::Pow;
      if (name == "floor") return FuncId::Floor;
      if (name == "ceil") return FuncId::Ceil;
      if (name == "round") return FuncId::Round;
      if (name == "trunc") return FuncId::Trunc;
      if (name == "min") return FuncId::Min;
      if (name == "max") return FuncId::Max;
      if (name == "clamp") return FuncId::Clamp;
      if (name == "lerp") return FuncId::Lerp;
      if (name == "step") return FuncId::Step;
      if (name == "smoothstep") return FuncId::Smoothstep;
      if (name == "sinc") return FuncId::Sinc;
      if (name == "mod") return FuncId::Mod;
      if (name == "tri") return FuncId::Tri;
      if (name == "saw") return FuncId::Saw;
      if (name == "sqr") return FuncId::Sqr;
      if (name == "if") return FuncId::If;
      return FuncId::Unknown;
   }

   inline double EvalFunc(FuncId fid, double v0, double v1, double v2)
   {
      switch (fid)
      {
         case FuncId::Sin:   return sin(v0);
         case FuncId::Cos:   return cos(v0);
         case FuncId::Tan:   return tan(v0);
         case FuncId::Asin:  return asin(std::clamp(v0, -1.0, 1.0));
         case FuncId::Acos:  return acos(std::clamp(v0, -1.0, 1.0));
         case FuncId::Atan:  return atan(v0);
         case FuncId::Atan2: return atan2(v0, v1);
         case FuncId::Sinh:  return sinh(std::clamp(v0, -20.0, 20.0));
         case FuncId::Cosh:  return cosh(std::clamp(v0, -20.0, 20.0));
         case FuncId::Tanh:  return tanh(v0);
         case FuncId::Abs:   return std::abs(v0);
         case FuncId::Sign:  return v0 > 0.0 ? 1.0 : (v0 < 0.0 ? -1.0 : 0.0);
         case FuncId::Sqrt:  return sqrt(std::max(0.0, v0));
         case FuncId::Cbrt:  return cbrt(v0);
         case FuncId::Exp:   return exp(std::clamp(v0, -40.0, 40.0));
         case FuncId::Log:   return log(std::max(1e-12, v0));
         case FuncId::Log2:  return log2(std::max(1e-12, v0));
         case FuncId::Log10: return log10(std::max(1e-12, v0));
         case FuncId::Pow:   return pow(v0, v1);
         case FuncId::Floor: return floor(v0);
         case FuncId::Ceil:  return ceil(v0);
         case FuncId::Round: return round(v0);
         case FuncId::Trunc: return trunc(v0);
         case FuncId::Min:   return std::min(v0, v1);
         case FuncId::Max:   return std::max(v0, v1);
         case FuncId::Clamp: return std::clamp(v0, v1, v2);
         case FuncId::Lerp:  return v0 + (v1 - v0) * v2;
         case FuncId::Step:  return v0 <= v1 ? 1.0 : 0.0;
         case FuncId::Smoothstep:
         {
            const double denom = v1 - v0;
            const double val = std::abs(denom) > 1e-12 ? std::clamp((v2 - v0) / denom, 0.0, 1.0) : 0.0;
            return val * val * (3.0 - 2.0 * val);
         }
         case FuncId::Sinc:
         {
            const double px = 3.14159265358979323846 * v0;
            return std::abs(px) < 1e-7 ? 1.0 : sin(px) / px;
         }
         case FuncId::Mod:
            return std::abs(v1) > 1e-12 ? fmod(v0, v1) : 0.0;
         case FuncId::Tri:
         {
            const double wrap = v0 - floor(v0);
            return wrap < 0.5 ? 4.0 * wrap - 1.0 : 3.0 - 4.0 * wrap;
         }
         case FuncId::Saw:
         {
            const double wrap = v0 - floor(v0);
            return 2.0 * wrap - 1.0;
         }
         case FuncId::Sqr:
         {
            const double wrap = v0 - floor(v0);
            return wrap < 0.5 ? 1.0 : -1.0;
         }
         case FuncId::If:
            return (std::abs(v0) > 1e-9) ? v1 : v2;
         case FuncId::Unknown:
            return v0;
      }
      return v0;
   }

   struct AstNode
   {
      AstType type = AstType::Constant;
      double constVal = 0.0;
      VarId varId = VarId::X;
      TokenType op = TokenType::Plus;
      FuncId funcId = FuncId::Unknown;
      std::string funcName;
      std::vector<AstNodePtr> children;

      double Evaluate(double x, double a, double b, double c, double d, double t) const
      {
         switch (type)
         {
            case AstType::Constant:
               return constVal;

            case AstType::Variable:
               switch (varId)
               {
                  case VarId::X: return x;
                  case VarId::A: return a;
                  case VarId::B: return b;
                  case VarId::C: return c;
                  case VarId::D: return d;
                  case VarId::T: return t;
                  case VarId::Pi: return 3.14159265358979323846;
                  case VarId::E: return 2.71828182845904523536;
                  case VarId::Phi: return 1.61803398874989484820;
               }
               return 0.0;

            case AstType::UnaryOp:
            {
               if (children.empty()) return 0.0;
               const double v = children[0]->Evaluate(x, a, b, c, d, t);
               if (op == TokenType::Minus) return -v;
               if (op == TokenType::Not) return (std::abs(v) < 1e-9) ? 1.0 : 0.0;
               return v;
            }

            case AstType::BinaryOp:
            {
               if (children.size() < 2) return 0.0;
               const double left = children[0]->Evaluate(x, a, b, c, d, t);
               const double right = children[1]->Evaluate(x, a, b, c, d, t);
               switch (op)
               {
                  case TokenType::Plus:  return left + right;
                  case TokenType::Minus: return left - right;
                  case TokenType::Mul:   return left * right;
                  case TokenType::Div:   return std::abs(right) > 1e-12 ? left / right : (left >= 0.0 ? 1000.0 : -1000.0);
                  case TokenType::Mod:   return std::abs(right) > 1e-12 ? fmod(left, right) : 0.0;
                  case TokenType::Pow:   return pow(left, right);
                  case TokenType::Lt:    return left < right ? 1.0 : 0.0;
                  case TokenType::Le:    return left <= right ? 1.0 : 0.0;
                  case TokenType::Gt:    return left > right ? 1.0 : 0.0;
                  case TokenType::Ge:    return left >= right ? 1.0 : 0.0;
                  case TokenType::Eq:    return std::abs(left - right) < 1e-6 ? 1.0 : 0.0;
                  case TokenType::Ne:    return std::abs(left - right) >= 1e-6 ? 1.0 : 0.0;
                  case TokenType::And:   return (std::abs(left) > 1e-9 && std::abs(right) > 1e-9) ? 1.0 : 0.0;
                  case TokenType::Or:    return (std::abs(left) > 1e-9 || std::abs(right) > 1e-9) ? 1.0 : 0.0;
                  default: return 0.0;
               }
            }

            case AstType::FunctionCall:
            {
               const size_t n = children.size();
               if (n == 0) return 0.0;
               const double v0 = children[0]->Evaluate(x, a, b, c, d, t);
               const double v1 = n > 1 ? children[1]->Evaluate(x, a, b, c, d, t) : 0.0;
               const double v2 = n > 2 ? children[2]->Evaluate(x, a, b, c, d, t) : 0.0;
               const FuncId fid = (funcId != FuncId::Unknown) ? funcId : ResolveFuncId(funcName);
               return EvalFunc(fid, v0, v1, v2);
            }
         }
         return 0.0;
      }
   };

   // Every name AstNode::Evaluate's FunctionCall case handles.
   inline bool IsKnownFunction(const std::string& name)
   {
      return ResolveFuncId(name) != FuncId::Unknown;
   }

   class Parser
   {
   public:
      static constexpr size_t kMaxLength = 4096;
      static bool Parse(const std::string& expr, AstNodePtr& outRoot, std::string& outError)
      {
         // "1+1+1+..." parses without recursion but builds an AST as deep as it
         // is long, and Evaluate and the destructor recurse down it (B-K-040).
         if (expr.size() > kMaxLength)
         {
            outError = "formula is too long";
            outRoot = nullptr;
            return false;
         }
         Parser p(expr);
         outRoot = p.ParseExpression();
         if (!p.mError.empty())
         {
            outError = p.mError;
            outRoot = nullptr;
            return false;
         }
         if (p.mCurToken.type != TokenType::End)
         {
            outError = "unexpected extra tokens after expression";
            outRoot = nullptr;
            return false;
         }
         return true;
      }

   private:
      explicit Parser(const std::string& s) : mSrc(s)
      {
         NextToken();
      }

      void NextToken()
      {
         while (mPos < mSrc.size() && isspace((unsigned char)mSrc[mPos]))
            mPos++;

         if (mPos >= mSrc.size())
         {
            mCurToken.type = TokenType::End;
            return;
         }

         const char c = mSrc[mPos];
         if (isdigit((unsigned char)c) || c == '.')
         {
            const size_t start = mPos;
            bool dotSeen = (c == '.');
            mPos++;
            while (mPos < mSrc.size())
            {
               const char ch = mSrc[mPos];
               if (isdigit((unsigned char)ch))
               {
                  mPos++;
               }
               else if (ch == '.' && !dotSeen)
               {
                  dotSeen = true;
                  mPos++;
               }
               else
               {
                  break;
               }
            }
            mCurToken.type = TokenType::Number;
            mCurToken.numValue = atof(mSrc.substr(start, mPos - start).c_str());
            return;
         }

         if (isalpha((unsigned char)c) || c == '_')
         {
            const size_t start = mPos;
            while (mPos < mSrc.size() && (isalnum((unsigned char)mSrc[mPos]) || mSrc[mPos] == '_'))
               mPos++;
            std::string id = mSrc.substr(start, mPos - start);
            for (char& ch : id)
               ch = (char)tolower((unsigned char)ch);
            mCurToken.type = TokenType::Identifier;
            mCurToken.strValue = id;
            return;
         }

         mPos++;
         switch (c)
         {
            case '+': mCurToken.type = TokenType::Plus; return;
            case '-': mCurToken.type = TokenType::Minus; return;
            case '*': mCurToken.type = TokenType::Mul; return;
            case '/': mCurToken.type = TokenType::Div; return;
            case '%': mCurToken.type = TokenType::Mod; return;
            case '^': mCurToken.type = TokenType::Pow; return;
            case '(': mCurToken.type = TokenType::LParen; return;
            case ')': mCurToken.type = TokenType::RParen; return;
            case ',': mCurToken.type = TokenType::Comma; return;
            case '<':
               if (mPos < mSrc.size() && mSrc[mPos] == '=') { mPos++; mCurToken.type = TokenType::Le; }
               else mCurToken.type = TokenType::Lt;
               return;
            case '>':
               if (mPos < mSrc.size() && mSrc[mPos] == '=') { mPos++; mCurToken.type = TokenType::Ge; }
               else mCurToken.type = TokenType::Gt;
               return;
            case '=':
               if (mPos < mSrc.size() && mSrc[mPos] == '=') { mPos++; }
               mCurToken.type = TokenType::Eq;
               return;
            case '!':
               if (mPos < mSrc.size() && mSrc[mPos] == '=') { mPos++; mCurToken.type = TokenType::Ne; }
               else mCurToken.type = TokenType::Not;
               return;
            case '&':
               if (mPos < mSrc.size() && mSrc[mPos] == '&') { mPos++; }
               mCurToken.type = TokenType::And;
               return;
            case '|':
               if (mPos < mSrc.size() && mSrc[mPos] == '|') { mPos++; }
               mCurToken.type = TokenType::Or;
               return;
            default:
               mError = std::string("unknown character '") + c + "'";
               mCurToken.type = TokenType::End;
               return;
         }
      }

      // Both recursion points (parens and call arguments via ParseExpression,
      // prefix chains via ParseUnary) count their depth, so a pasted
      // "((((..." is a parse error and not a stack overflow (B-K-040).
      static constexpr int kMaxDepth = 200;

      struct DepthGuard
      {
         explicit DepthGuard(Parser& p) : mP(p) { mOk = ++mP.mDepth <= kMaxDepth; }
         ~DepthGuard() { --mP.mDepth; }
         Parser& mP;
         bool mOk;
      };

      AstNodePtr ParseExpression()
      {
         DepthGuard guard(*this);
         if (!guard.mOk)
         {
            if (mError.empty()) mError = "formula is nested too deeply";
            return nullptr;
         }
         return ParseOr();
      }

      AstNodePtr ParseOr()
      {
         AstNodePtr left = ParseAnd();
         while (mCurToken.type == TokenType::Or)
         {
            TokenType op = mCurToken.type;
            NextToken();
            AstNodePtr right = ParseAnd();
            auto node = std::make_shared<AstNode>();
            node->type = AstType::BinaryOp;
            node->op = op;
            node->children = { left, right };
            left = node;
         }
         return left;
      }

      AstNodePtr ParseAnd()
      {
         AstNodePtr left = ParseComparison();
         while (mCurToken.type == TokenType::And)
         {
            TokenType op = mCurToken.type;
            NextToken();
            AstNodePtr right = ParseComparison();
            auto node = std::make_shared<AstNode>();
            node->type = AstType::BinaryOp;
            node->op = op;
            node->children = { left, right };
            left = node;
         }
         return left;
      }

      AstNodePtr ParseComparison()
      {
         AstNodePtr left = ParseAddSub();
         while (mCurToken.type == TokenType::Lt || mCurToken.type == TokenType::Le ||
                mCurToken.type == TokenType::Gt || mCurToken.type == TokenType::Ge ||
                mCurToken.type == TokenType::Eq || mCurToken.type == TokenType::Ne)
         {
            TokenType op = mCurToken.type;
            NextToken();
            AstNodePtr right = ParseAddSub();
            auto node = std::make_shared<AstNode>();
            node->type = AstType::BinaryOp;
            node->op = op;
            node->children = { left, right };
            left = node;
         }
         return left;
      }

      AstNodePtr ParseAddSub()
      {
         AstNodePtr left = ParseMulDivMod();
         while (mCurToken.type == TokenType::Plus || mCurToken.type == TokenType::Minus)
         {
            TokenType op = mCurToken.type;
            NextToken();
            AstNodePtr right = ParseMulDivMod();
            auto node = std::make_shared<AstNode>();
            node->type = AstType::BinaryOp;
            node->op = op;
            node->children = { left, right };
            left = node;
         }
         return left;
      }

      AstNodePtr ParseMulDivMod()
      {
         AstNodePtr left = ParsePower();
         while (mCurToken.type == TokenType::Mul || mCurToken.type == TokenType::Div || mCurToken.type == TokenType::Mod)
         {
            TokenType op = mCurToken.type;
            NextToken();
            AstNodePtr right = ParsePower();
            auto node = std::make_shared<AstNode>();
            node->type = AstType::BinaryOp;
            node->op = op;
            node->children = { left, right };
            left = node;
         }
         return left;
      }

      AstNodePtr ParsePower()
      {
         AstNodePtr left = ParseUnary();
         if (mCurToken.type == TokenType::Pow)
         {
            NextToken();
            AstNodePtr right = ParsePower(); // right-associative
            auto node = std::make_shared<AstNode>();
            node->type = AstType::BinaryOp;
            node->op = TokenType::Pow;
            node->children = { left, right };
            return node;
         }
         return left;
      }

      AstNodePtr ParseUnary()
      {
         DepthGuard guard(*this);
         if (!guard.mOk)
         {
            if (mError.empty()) mError = "formula is nested too deeply";
            return nullptr;
         }
         if (mCurToken.type == TokenType::Minus || mCurToken.type == TokenType::Plus || mCurToken.type == TokenType::Not)
         {
            TokenType op = mCurToken.type;
            NextToken();
            AstNodePtr operand = ParseUnary();
            if (op == TokenType::Plus) return operand;
            auto node = std::make_shared<AstNode>();
            node->type = AstType::UnaryOp;
            node->op = op;
            node->children = { operand };
            return node;
         }
         return ParsePrimary();
      }

      AstNodePtr ParsePrimary()
      {
         if (mCurToken.type == TokenType::Number)
         {
            auto node = std::make_shared<AstNode>();
            node->type = AstType::Constant;
            node->constVal = mCurToken.numValue;
            NextToken();
            return node;
         }

         if (mCurToken.type == TokenType::LParen)
         {
            NextToken();
            AstNodePtr expr = ParseExpression();
            if (mCurToken.type != TokenType::RParen)
            {
               if (mError.empty()) mError = "expected ')'";
               return nullptr;
            }
            NextToken();
            return expr;
         }

         if (mCurToken.type == TokenType::Identifier)
         {
            std::string id = mCurToken.strValue;
            NextToken();

            // Check if it's a function call (followed by '(')
            if (mCurToken.type == TokenType::LParen)
            {
               if (!IsKnownFunction(id))
               {
                  if (mError.empty()) mError = "unknown function '" + id + "'";
                  return nullptr;
               }
               NextToken();
               auto node = std::make_shared<AstNode>();
               node->type = AstType::FunctionCall;
               node->funcId = ResolveFuncId(id);
               node->funcName = id;
               if (mCurToken.type != TokenType::RParen)
               {
                  while (true)
                  {
                     AstNodePtr arg = ParseExpression();
                     if (!arg) return nullptr;
                     node->children.push_back(arg);
                     if (mCurToken.type == TokenType::Comma)
                     {
                        NextToken();
                     }
                     else
                     {
                        break;
                     }
                  }
               }
               if (mCurToken.type != TokenType::RParen)
               {
                  if (mError.empty()) mError = "expected ')' in function call";
                  return nullptr;
               }
               NextToken();
               return node;
            }

            // Variables and Constants
            auto node = std::make_shared<AstNode>();
            node->type = AstType::Variable;
            if (id == "x" || id == "phase") node->varId = VarId::X;
            else if (id == "a" || id == "k1") node->varId = VarId::A;
            else if (id == "b" || id == "k2") node->varId = VarId::B;
            else if (id == "c" || id == "k3") node->varId = VarId::C;
            else if (id == "d" || id == "k4") node->varId = VarId::D;
            else if (id == "t" || id == "time") node->varId = VarId::T;
            else if (id == "pi") node->varId = VarId::Pi;
            else if (id == "e") node->varId = VarId::E;
            else if (id == "phi") node->varId = VarId::Phi;
            else
            {
               if (mError.empty()) mError = "unknown variable '" + id + "'";
               return nullptr;
            }
            return node;
         }

         if (mError.empty())
            mError = "syntax error, unexpected token";
         return nullptr;
      }

      std::string mSrc;
      size_t mPos = 0;
      Token mCurToken;
      std::string mError;
      int mDepth = 0;
   };

   // -------------------------------------------------------------------------
   // Flat RPN bytecode compiler with x-invariant constant folding
   // -------------------------------------------------------------------------
   struct CompiledAst
   {
      enum class Op : uint8_t
      {
         PushConst,
         PushX,
         Neg,
         Not,
         Add,
         Sub,
         Mul,
         Div,
         Mod,
         Pow,
         Lt,
         Le,
         Gt,
         Ge,
         Eq,
         Ne,
         And,
         Or,
         Func1,
         Func2,
         Func3
      };

      struct Inst
      {
         Op op = Op::PushConst;
         FuncId fid = FuncId::Unknown;
         double imm = 0.0;
      };

      std::vector<Inst> code;

      static bool DependsOnX(const AstNode& n)
      {
         if (n.type == AstType::Variable)
            return n.varId == VarId::X;
         for (const auto& ch : n.children)
            if (ch && DependsOnX(*ch))
               return true;
         return false;
      }

      void Emit(const AstNode& n, double a, double b, double c, double d, double t)
      {
         if (!DependsOnX(n))
         {
            code.push_back({ Op::PushConst, FuncId::Unknown, n.Evaluate(0.0, a, b, c, d, t) });
            return;
         }
         switch (n.type)
         {
            case AstType::Constant:
               code.push_back({ Op::PushConst, FuncId::Unknown, n.constVal });
               return;
            case AstType::Variable:
               code.push_back({ Op::PushX, FuncId::Unknown, 0.0 });
               return;
            case AstType::UnaryOp:
               if (n.children.empty() || !n.children[0])
               {
                  code.push_back({ Op::PushConst, FuncId::Unknown, 0.0 });
                  return;
               }
               Emit(*n.children[0], a, b, c, d, t);
               if (n.op == TokenType::Minus) code.push_back({ Op::Neg, FuncId::Unknown, 0.0 });
               else if (n.op == TokenType::Not) code.push_back({ Op::Not, FuncId::Unknown, 0.0 });
               return;
            case AstType::BinaryOp:
               if (n.children.size() < 2 || !n.children[0] || !n.children[1])
               {
                  code.push_back({ Op::PushConst, FuncId::Unknown, 0.0 });
                  return;
               }
               Emit(*n.children[0], a, b, c, d, t);
               Emit(*n.children[1], a, b, c, d, t);
               switch (n.op)
               {
                  case TokenType::Plus:  code.push_back({ Op::Add, FuncId::Unknown, 0.0 }); break;
                  case TokenType::Minus: code.push_back({ Op::Sub, FuncId::Unknown, 0.0 }); break;
                  case TokenType::Mul:   code.push_back({ Op::Mul, FuncId::Unknown, 0.0 }); break;
                  case TokenType::Div:   code.push_back({ Op::Div, FuncId::Unknown, 0.0 }); break;
                  case TokenType::Mod:   code.push_back({ Op::Mod, FuncId::Unknown, 0.0 }); break;
                  case TokenType::Pow:   code.push_back({ Op::Pow, FuncId::Unknown, 0.0 }); break;
                  case TokenType::Lt:    code.push_back({ Op::Lt,  FuncId::Unknown, 0.0 }); break;
                  case TokenType::Le:    code.push_back({ Op::Le,  FuncId::Unknown, 0.0 }); break;
                  case TokenType::Gt:    code.push_back({ Op::Gt,  FuncId::Unknown, 0.0 }); break;
                  case TokenType::Ge:    code.push_back({ Op::Ge,  FuncId::Unknown, 0.0 }); break;
                  case TokenType::Eq:    code.push_back({ Op::Eq,  FuncId::Unknown, 0.0 }); break;
                  case TokenType::Ne:    code.push_back({ Op::Ne,  FuncId::Unknown, 0.0 }); break;
                  case TokenType::And:   code.push_back({ Op::And, FuncId::Unknown, 0.0 }); break;
                  case TokenType::Or:    code.push_back({ Op::Or,  FuncId::Unknown, 0.0 }); break;
                  default:               code.push_back({ Op::PushConst, FuncId::Unknown, 0.0 }); break;
               }
               return;
            case AstType::FunctionCall:
            {
               const size_t nc = n.children.size();
               if (nc == 0)
               {
                  code.push_back({ Op::PushConst, FuncId::Unknown, 0.0 });
                  return;
               }
               const size_t arity = std::min<size_t>(nc, 3);
               for (size_t i = 0; i < arity; i++)
                  Emit(*n.children[i], a, b, c, d, t);
               const FuncId fid = (n.funcId != FuncId::Unknown) ? n.funcId : ResolveFuncId(n.funcName);
               const Op fop = (arity == 1) ? Op::Func1 : (arity == 2 ? Op::Func2 : Op::Func3);
               code.push_back({ fop, fid, 0.0 });
               return;
            }
         }
      }

      inline double Eval(double x, double* stack) const
      {
         int sp = 0;
         const Inst* ip = code.data();
         const size_t n = code.size();
         for (size_t i = 0; i < n; i++)
         {
            const Inst& ins = ip[i];
            switch (ins.op)
            {
               case Op::PushConst: stack[sp++] = ins.imm; break;
               case Op::PushX:     stack[sp++] = x; break;
               case Op::Neg:       stack[sp - 1] = -stack[sp - 1]; break;
               case Op::Not:       stack[sp - 1] = (std::abs(stack[sp - 1]) < 1e-9) ? 1.0 : 0.0; break;
               case Op::Add:       sp--; stack[sp - 1] += stack[sp]; break;
               case Op::Sub:       sp--; stack[sp - 1] -= stack[sp]; break;
               case Op::Mul:       sp--; stack[sp - 1] *= stack[sp]; break;
               case Op::Div:
               {
                  sp--;
                  const double r = stack[sp];
                  const double l = stack[sp - 1];
                  stack[sp - 1] = std::abs(r) > 1e-12 ? l / r : (l >= 0.0 ? 1000.0 : -1000.0);
                  break;
               }
               case Op::Mod:
               {
                  sp--;
                  const double r = stack[sp];
                  stack[sp - 1] = std::abs(r) > 1e-12 ? fmod(stack[sp - 1], r) : 0.0;
                  break;
               }
               case Op::Pow:       sp--; stack[sp - 1] = pow(stack[sp - 1], stack[sp]); break;
               case Op::Lt:        sp--; stack[sp - 1] = stack[sp - 1] < stack[sp] ? 1.0 : 0.0; break;
               case Op::Le:        sp--; stack[sp - 1] = stack[sp - 1] <= stack[sp] ? 1.0 : 0.0; break;
               case Op::Gt:        sp--; stack[sp - 1] = stack[sp - 1] > stack[sp] ? 1.0 : 0.0; break;
               case Op::Ge:        sp--; stack[sp - 1] = stack[sp - 1] >= stack[sp] ? 1.0 : 0.0; break;
               case Op::Eq:        sp--; stack[sp - 1] = std::abs(stack[sp - 1] - stack[sp]) < 1e-6 ? 1.0 : 0.0; break;
               case Op::Ne:        sp--; stack[sp - 1] = std::abs(stack[sp - 1] - stack[sp]) >= 1e-6 ? 1.0 : 0.0; break;
               case Op::And:       sp--; stack[sp - 1] = (std::abs(stack[sp - 1]) > 1e-9 && std::abs(stack[sp]) > 1e-9) ? 1.0 : 0.0; break;
               case Op::Or:        sp--; stack[sp - 1] = (std::abs(stack[sp - 1]) > 1e-9 || std::abs(stack[sp]) > 1e-9) ? 1.0 : 0.0; break;
               case Op::Func1:
                  stack[sp - 1] = EvalFunc(ins.fid, stack[sp - 1], 0.0, 0.0);
                  break;
               case Op::Func2:
                  sp--;
                  stack[sp - 1] = EvalFunc(ins.fid, stack[sp - 1], stack[sp], 0.0);
                  break;
               case Op::Func3:
                  sp -= 2;
                  stack[sp - 1] = EvalFunc(ins.fid, stack[sp - 1], stack[sp], stack[sp + 1]);
                  break;
            }
         }
         return sp > 0 ? stack[sp - 1] : 0.0;
      }
   };

   // -------------------------------------------------------------------------
   // Fast Cooley-Tukey Radix-2 FFT Engine for N = 1024 (kept for API compat)
   // -------------------------------------------------------------------------
   struct Radix2FFT
   {
      static constexpr int N = 1024;
      float cosTable[N / 2];
      float sinTable[N / 2];
      float cos1[N];
      float sin1[N];
      uint16_t bitRev[N];

      Radix2FFT()
      {
         for (int i = 0; i < N / 2; i++)
         {
            const double angle = -2.0 * 3.14159265358979323846 * (double)i / (double)N;
            cosTable[i] = (float)cos(angle);
            sinTable[i] = (float)sin(angle);
         }
         for (int i = 0; i < N; i++)
         {
            const double angle = 2.0 * 3.14159265358979323846 * (double)i / (double)N;
            cos1[i] = (float)cos(angle);
            sin1[i] = (float)sin(angle);
            int rev = 0;
            int temp = i;
            for (int j = 0; j < 10; j++)
            {
               rev = (rev << 1) | (temp & 1);
               temp >>= 1;
            }
            bitRev[i] = (uint16_t)rev;
         }
      }

      static const Radix2FFT& Instance()
      {
         static Radix2FFT sInstance;
         return sInstance;
      }

      void Forward(float* re, float* im) const
      {
         for (int i = 0; i < N; i++)
         {
            const int j = bitRev[i];
            if (i < j)
            {
               std::swap(re[i], re[j]);
               std::swap(im[i], im[j]);
            }
         }
         for (int len = 2; len <= N; len <<= 1)
         {
            const int half = len >> 1;
            const int step = N / len;
            for (int i = 0; i < N; i += len)
            {
               for (int k = 0; k < half; k++)
               {
                  const int twiddleIdx = k * step;
                  const float uRe = re[i + k];
                  const float uIm = im[i + k];
                  const float vRe = re[i + k + half] * cosTable[twiddleIdx] - im[i + k + half] * sinTable[twiddleIdx];
                  const float vIm = re[i + k + half] * sinTable[twiddleIdx] + im[i + k + half] * cosTable[twiddleIdx];
                  re[i + k] = uRe + vRe;
                  im[i + k] = uIm + vIm;
                  re[i + k + half] = uRe - vRe;
                  im[i + k + half] = uIm - vIm;
               }
            }
         }
      }

      void Inverse(float* re, float* im) const
      {
         for (int i = 0; i < N; i++)
            im[i] = -im[i];
         Forward(re, im);
         const float invN = 1.0f / (float)N;
         for (int i = 0; i < N; i++)
         {
            re[i] *= invN;
            im[i] = -im[i] * invN;
         }
      }
   };

   // -------------------------------------------------------------------------
   // Build 10-level Anti-Aliased Wavetable from AST Function
   // -------------------------------------------------------------------------
   inline void BuildBankFromAst(EquationBank& bank, const AstNode& ast,
                                int domainMode, float a, float b, float c, float d, float t)
   {
      const int ceilings[kMipLevels] = { 512, 256, 128, 64, 32, 16, 8, 4, 2, 1 };
      const auto& tables = Radix2FFT::Instance();
      thread_local PortableFft::RealFft sRealFft;
      if (sRealFft.MaxSize() < kFrameSize)
         sRealFft.Prepare(10); // 1 << 10 == 1024

      alignas(16) float re[kFrameSize];
      alignas(16) float specRe[kMaxHarmonics];
      alignas(16) float specIm[kMaxHarmonics];
      alignas(16) float mipRe[kMaxHarmonics];
      alignas(16) float mipIm[kMaxHarmonics];

      // 1. Compile AST to flat RPN bytecode with x-invariant constant folding
      CompiledAst prog;
      prog.code.reserve(64);
      prog.Emit(ast, (double)a, (double)b, (double)c, (double)d, (double)t);
      double evalStackFixed[512];
      std::vector<double> evalStackDyn;
      double* evalStack = evalStackFixed;
      if (prog.code.size() > 512)
      {
         evalStackDyn.resize(prog.code.size() + 4);
         evalStack = evalStackDyn.data();
      }

      // Sample raw 1024 points over cycle
      double mean = 0.0;
      const double piVal = 3.14159265358979323846;
      const double invN = 1.0 / (double)kFrameSize;
      double xScale = invN;
      double xOffset = 0.0;
      if (domainMode == kDomainNegPiToPi)
      {
         xScale = 2.0 * piVal * invN;
         xOffset = -piVal;
      }
      else if (domainMode == kDomainNegOneToOne)
      {
         xScale = 2.0 * invN;
         xOffset = -1.0;
      }

      for (int i = 0; i < kFrameSize; i++)
      {
         const double evalX = (double)i * xScale + xOffset;
         double val = prog.Eval(evalX, evalStack);
         if (std::isnan(val) || std::isinf(val))
            val = 0.0;
         val = std::clamp(val, -100.0, 100.0);

         re[i] = (float)val;
         mean += val;
      }

      // Remove DC bias
      mean *= invN;
      float maxAmp = 0.0f;
      for (int i = 0; i < kFrameSize; i++)
      {
         re[i] -= (float)mean;
         maxAmp = std::max(maxAmp, std::abs(re[i]));
      }

      // Peak normalize if above 1.0
      if (maxAmp > 1.0f)
      {
         const float normFactor = 1.0f / maxAmp;
         for (int i = 0; i < kFrameSize; i++)
            re[i] *= normFactor;
      }
      else if (maxAmp < 1e-4f)
      {
         // Pure silence/zero: fill gentle fallback sine
         std::memcpy(re, tables.sin1, sizeof(re));
      }

      // Save for UI preview and Mip 0 (ceiling = 512 keeps all harmonics -> exact copy)
      std::memcpy(bank.previewCurve.data(), re, sizeof(re));
      std::memcpy(bank.data.data(), re, sizeof(re));

      // 2. Forward half-size SIMD real FFT (outputs x2-scaled split spectrum)
      sRealFft.Forward(re, 10, specRe, specIm);

      // 3. Synthesize Mips 1..8 via half-size SIMD real IFFTs (0.5 / N cancels x2 * N)
      const float invScale = 0.5f / (float)kFrameSize;
      for (int L = 1; L <= 8; L++)
      {
         const int ceiling = ceilings[L];
         std::memset(mipRe, 0, sizeof(mipRe));
         std::memset(mipIm, 0, sizeof(mipIm));
         mipRe[0] = specRe[0];
         // Nyquist (mipIm[0]) is zeroed because ceiling < 512
         std::memcpy(mipRe + 1, specRe + 1, (size_t)ceiling * sizeof(float));
         std::memcpy(mipIm + 1, specIm + 1, (size_t)ceiling * sizeof(float));

         float* dst = bank.data.data() + L * kFrameSize;
         sRealFft.Inverse(mipRe, mipIm, 10, dst);
         for (int i = 0; i < kFrameSize; i++)
            dst[i] *= invScale;
      }

      // 4. Mip 9 (ceiling = 1): direct 1st-harmonic synthesis (zero FFT needed)
      //    specRe[0] = 2*DC, specRe[1] = 2*Re(X[1]), specIm[1] = 2*Im(X[1]).
      {
         const float dc = specRe[0] * invScale;
         const float c1 = specRe[1] * (1.0f / (float)kFrameSize);
         const float s1 = -specIm[1] * (1.0f / (float)kFrameSize);
         float* dst = bank.data.data() + 9 * kFrameSize;
         for (int i = 0; i < kFrameSize; i++)
            dst[i] = dc + c1 * tables.cos1[i] + s1 * tables.sin1[i];
      }
   }
}
