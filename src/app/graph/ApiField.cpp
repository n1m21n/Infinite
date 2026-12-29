// The Field commands: check, run, measure, compare and read a kernel with no node and no patch.
// One Kernel type compiles any kind; probe, test, compare and cost all run it through the same Evaluate(), which uses
// the engine's own runtimes (the bytecode machines on the CPU, a real Field Pixel node on the GPU for pictures).
#include "app/graph/ApiRegistry.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cctype>
#include <map>
#include <memory>
#include <set>
#include "app/AppShared.h"
#include "audio/PhaseShape.h"
#include "core/GLUtil.h"
#include "core/GpuPoints.h"
#include "core/field/BackendRegister.h"
#include "core/field/ElementBackend.h"
#include "core/field/FieldBytecode.h"
#include "core/field/FieldIR.h"
#include "core/field/FieldLex.h"
#include "core/field/FieldParse.h"
#include "core/field/FieldState.h"
#include "core/field/FieldVM.h"
#include "core/field/GlslBackend.h"
#include "core/field/MslBackend.h"
#include "core/field/SampleRuntime.h"
#include "nodes/FieldElementNode.h"
#include "nodes/FieldGraphNode.h"
#include "nodes/FieldNotesNode.h"
#include "nodes/FieldPixelNode.h"
#include "nodes/FieldPrimitiveNode.h"
#include "nodes/FieldSampleNode.h"
#include "nodes/FieldSynthNode.h"
#include "nodes/SpectralFieldNode.h"

namespace app::api
{
   namespace
   {
      const char* const kKinds = "pixel|material|element|synth|effect|notes|spectral|graph|signal";

      struct Control
      {
         std::string name;
         double value = 0.0, lo = 0.0, hi = 1.0;
      };

      struct Kernel
      {
         std::string kind, code;
         Field::FieldError error;
         std::vector<Control> controls;
         json state = json::array(), pins = json::array();
         size_t stateCells = 0;
         bool moves = false;     // reads time, so it changes on its own
         int instructions = 0;
         Field::PixelIRProgram pixel;
         Field::GlslEmitResult glsl;
         Field::ElementProgram element;
         std::vector<Field::DeclaredState> elementState;
         std::vector<std::string> elementOutputs;
         Field::SampleProgram sample;
         Field::BytecodeProgram signal;
         std::unique_ptr<FieldPixelNode> node;
      };

      bool IsSample(const std::string& k) { return k == "synth" || k == "effect" || k == "notes" || k == "spectral"; }

      template <typename Ir>
      void TakeDeclared(Kernel& k, const Ir& ir)
      {
         for (const auto& p : ir.declaredParams)
            k.controls.push_back({ p.name, p.defaultValue, p.minValue, p.maxValue });
      }

      template <typename Ir>
      void TakePins(Kernel& k, const Ir& ir)
      {
         for (const auto& s : ir.declaredStates)
         {
            k.state.push_back({ { "name", s.name }, { "type", s.typeName }, { "start", s.initialValues } });
            k.stateCells += (size_t)s.lanes;
         }
         for (const auto& o : ir.declaredOutputs)
            k.pins.push_back({ { "name", o.name }, { "way", "out" } });
         for (const auto& i : ir.declaredInputs)
            k.pins.push_back({ { "name", i.name }, { "way", "in" } });
         k.moves = ir.isTimeDependent;
      }

      // The picture compiler passes a name it does not know through to the graphics card, which then refuses the whole shader.
      // Say so here instead, at the place it is written.
      bool NamesKnown(Kernel& k, const std::string& shader, const std::vector<Field::Token>& tokens)
      {
         const std::string mark = "fld_v_";
         for (const Field::Token& t : tokens)
         {
            if (t.kind != Field::TokenKind::Ident)
               continue;
            const std::string name = mark + t.text;
            bool used = false, made = false;
            for (size_t at = shader.find(name); at != std::string::npos && !made; at = shader.find(name, at + name.size()))
            {
               const size_t end = at + name.size();
               if (end < shader.size() && (std::isalnum((unsigned char)shader[end]) || shader[end] == '_'))
                  continue;
               used = true;
               made = at > 1 && shader[at - 1] == ' ' && std::isalnum((unsigned char)shader[at - 2]) &&
                      shader.compare(at >= 7 ? at - 7 : 0, 7, "return ") != 0;
            }
            if (!used || made)
               continue;
            k.error.span = t.span;
            k.error.message = "undeclared identifier '" + t.text + "'";
            k.error.hint = "for a control write: param float " + t.text + " = 0.5 [0, 1]";
            return false;
         }
         return true;
      }

      bool Compile(Kernel& k)
      {
         using namespace Field;
         if (IsSample(k.kind))
         {
            const bool ok = k.kind == "spectral" ? CompileSpectralProgram(k.code, nullptr, k.sample, k.error)
                                                 : CompileSampleProgram(k.code, nullptr, k.sample, k.error, k.kind == "notes");
            if (!ok)
               return false;
            for (const auto& p : k.sample.params)
               k.controls.push_back({ p.name, p.defaultValue, p.minValue, p.maxValue });
            for (const auto& s : k.sample.state)
               k.state.push_back({ { "name", s.name }, { "type", s.typeName }, { "start", s.initialValue } });
            for (const auto& o : k.sample.declaredOutputs)
               k.pins.push_back({ { "name", o.name }, { "way", "out" } });
            for (const auto& i : k.sample.declaredInputs)
               k.pins.push_back({ { "name", i.name }, { "way", "in" } });
            k.stateCells = k.sample.state.size();
            for (const auto& d : k.sample.delays) k.stateCells += (size_t)d.length;
            for (const auto& t : k.sample.tables) k.stateCells += (size_t)t.length;
            k.instructions = (int)k.sample.code.size();
            k.moves = true;
            return true;
         }
         std::vector<Token> tokens;
         AstNodePtr ast;
         if (!Lex(k.code, tokens, k.error))
            return false;
         if (k.kind == "signal")
         {
            IRNodePtr ir;
            if (!ParseExpression(tokens, ast, k.error) || !LowerAstToIR(ast, ir, k.error) || !EmitBytecode(ir, k.signal, k.error))
               return false;
            k.instructions = (int)k.signal.code.size();
            for (const Token& t : tokens)
               k.moves = k.moves || t.text == "t" || t.text == "frame" || t.text == "rand" || t.text == "noise" || t.text == "sh";
            return true;
         }
         if (!ParseProgram(tokens, ast, k.error))
            return false;
         if (k.kind == "graph")
         {
            GraphIRProgram ir;
            if (!LowerGraphProgramToIR(ast, ir, k.error))
               return false;
            TakeDeclared(k, ir);
            k.instructions = (int)ir.statements.size();
            return true;
         }
         if (k.kind == "element")
         {
            ElementIRProgram ir;
            if (!LowerElementProgramToIR(ast, ir, k.error) || !EmitElementBytecode(ir, k.element, k.error))
               return false;
            TakeDeclared(k, ir);
            TakePins(k, ir);
            k.elementState = ir.declaredStates;
            for (const auto& o : ir.declaredOutputs)
               k.elementOutputs.push_back(o.name);
            k.instructions = (int)k.element.loop.code.size();
            return true;
         }
         if (!LowerPixelProgramToIR(ast, k.pixel, k.error, k.kind == "material" ? PixelProgramKind::Material : PixelProgramKind::Image))
            return false;
         TakeDeclared(k, k.pixel);
         TakePins(k, k.pixel);
         k.instructions = (int)k.pixel.pixelBody.size();
         if (k.kind == "pixel")
         {
            k.glsl = EmitGlsl(k.pixel);
            if (!k.glsl.error.empty())
            {
               k.error.message = k.glsl.error;
               return false;
            }
            return NamesKnown(k, k.glsl.source, tokens);
         }
         const MaterialFnResult surface = EmitGlslMaterialFn(k.pixel, "check", {});
         if (surface.error.empty())
            return NamesKnown(k, surface.source, tokens);
         return true;
      }

      std::string LineOf(const std::string& code, int line)
      {
         size_t a = 0;
         for (int i = 1; i < line && a != std::string::npos; i++)
         {
            a = code.find('\n', a);
            a = a == std::string::npos ? a : a + 1;
         }
         return a == std::string::npos ? "" : code.substr(a, code.find('\n', a) - a);
      }

      json ErrorJson(const Kernel& k)
      {
         const int line = std::max(1, k.error.span.line), col = std::max(1, k.error.span.col);
         json e = { { "line", line }, { "column", col }, { "message", k.error.message }, { "text", LineOf(k.code, line) } };
         if (!k.error.hint.empty())
            e["hint"] = k.error.hint;
         return e;
      }

      // The kernel named in the arguments: its own code, or the code already in a node.
      bool Load(const json& p, Kernel& k, std::string& error, const char* codeKey = "code")
      {
         k.kind = p.value("kind", std::string("pixel"));
         k.code = p.value(codeKey, std::string());
         if (p.contains("node"))
         {
            const int i = ResolveNode(p["node"], error);
            GraphNode* gn = i < 0 ? nullptr : FindNodeByIndex(i);
            if (gn == nullptr)
            {
               if (error.empty()) error = "no such node";
               return false;
            }
            INode* n = gn->node.get();
            if (auto* a = dynamic_cast<FieldPixelNode*>(n)) k.kind = a->domain == 1 ? "material" : "pixel", k.code = a->code;
            else if (auto* b = dynamic_cast<FieldElementNode*>(n)) k.kind = "element", k.code = b->code;
            else if (auto* c = dynamic_cast<FieldPrimitiveNode*>(n)) k.kind = "element", k.code = c->code;
            else if (auto* d = dynamic_cast<FieldSynthNode*>(n)) k.kind = "synth", k.code = d->code;
            else if (auto* e = dynamic_cast<FieldSampleNode*>(n)) k.kind = "effect", k.code = e->code;
            else if (auto* f = dynamic_cast<FieldNotesNode*>(n)) k.kind = "notes", k.code = f->code;
            else if (auto* g = dynamic_cast<SpectralFieldNode*>(n)) k.kind = "spectral", k.code = g->code;
            else if (auto* h = dynamic_cast<FieldGraphNode*>(n)) k.kind = "graph", k.code = h->code;
            else
            {
               error = NodeTitle(*gn) + " holds no Field kernel";
               return false;
            }
         }
         if (k.code.empty())
         {
            error = std::string("give '") + codeKey + "' (the kernel text) or 'node' (a node that holds one)";
            return false;
         }
         if (!Compile(k))
         {
            const json e = ErrorJson(k);
            error = "line " + std::to_string(e["line"].get<int>()) + ", column " + std::to_string(e["column"].get<int>()) + ": " + k.error.message;
            return false;
         }
         if (p.contains("set"))
            for (const auto& [name, v] : p["set"].items())
            {
               const std::string& controlName = name;
               auto it = std::find_if(k.controls.begin(), k.controls.end(), [&](const Control& c) { return c.name == controlName; });
               if (it == k.controls.end() || !v.is_number())
               {
                  error = "no control '" + name + "' in this kernel; it has:";
                  for (const Control& c : k.controls) error += " " + c.name;
                  return false;
               }
               it->value = v.get<double>();
            }
         return true;
      }

      // ---- running -------------------------------------------------------------------------------------------------
      struct Audio
      {
         std::vector<float> out;
         int bad = 0;   // samples that were not a number, or infinite
      };

      Audio RunAudio(const Kernel& k, int samples, double sr, double hz, const std::string& input)
      {
         const Field::SampleProgram& prog = k.sample;
         std::vector<float> regs(Field::kSampleMaxRegs, 0.0f), cur(Field::kSampleMaxStateCells, 0.0f), next(Field::kSampleMaxStateCells, 0.0f);
         std::vector<float> delay(Field::kSampleMaxDelayCells, 0.0f), table(Field::kSampleMaxTableCells, 0.0f), params;
         std::vector<int> cursors(Field::kSampleMaxDelayLines, 0);
         std::vector<float> declared(Field::kSampleMaxDeclaredAudioInputs, 0.0f);
         for (size_t i = 0; i < prog.state.size() && i < cur.size(); i++)
            cur[i] = next[i] = prog.state[i].initialValue;
         for (const auto& t : prog.tables)
            std::fill_n(table.begin() + t.bufferOffset, t.length, t.initialValue);
         for (const Control& c : k.controls)
            params.push_back((float)c.value);
         uint32_t rng = 0x9E3779B9u, noise = 0x12345678u;
         Audio a;
         a.out.resize((size_t)samples);
         const double beatStep = 2.0 / sr;   // 120 BPM
         for (int i = 0; i < samples; i++)
         {
            Field::SampleRuntimeInput in;
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            in.in = input == "silence" ? 0.0f
                    : input == "impulse" ? (i == 0 ? 1.0f : 0.0f)
                    : input == "noise" ? (float)(noise / 2147483648.0 - 1.0) * 0.5f
                                       : 0.5f * (float)std::sin(6.283185307179586 * hz * i / sr);
            in.sr = (float)sr;
            in.n = (float)i;
            in.freq = in.notePitch = (float)hz;
            in.gate = 1.0f;
            in.noteOn = i == 0 ? 1.0f : 0.0f;
            in.noteVel = 0.8f;
            in.noteNum = (float)(69.0 + 12.0 * std::log2(hz / 440.0));
            in.beat = i * beatStep;
            in.beatPrev = i > 0 ? (i - 1) * beatStep : -beatStep;
            in.rng = &rng;
            in.declaredIns = declared.data();
            in.paramVals = params.data();
            in.stateCur = cur.data();
            in.stateNext = next.data();
            in.delayBuf = delay.data();
            in.delayCursors = cursors.data();
            in.tableBuf = table.data();
            float y = Field::RunSampleProgram(prog, in, regs.data());
            std::copy(next.begin(), next.end(), cur.begin());
            if (!std::isfinite(y))
            {
               a.bad++;
               y = 0.0f;
            }
            a.out[(size_t)i] = y;
         }
         return a;
      }

      std::vector<double> Numbers(const json& v)
      {
         std::vector<double> out;
         if (v.is_number())
            out.push_back(v.get<double>());
         else if (v.is_array())
            for (const json& x : v)
               out.push_back(x.is_number() ? x.get<double>() : 0.0);
         return out;
      }

      // A cloud of the asked places, as a 3D source gives it to a Field Modifier.
      class AskedPoints : public IGeometrySource
      {
      public:
         explicit AskedPoints(const json& at)
         {
            for (const json& a : at)
            {
               auto n = Numbers(a);
               n.resize(3, 0.0);
               Particle q;
               q.px = (float)n[0], q.py = (float)n[1], q.pz = (float)n[2];
               mPoints.push_back(q);
            }
         }
         ~AskedPoints() { GpuPointsGL::DestroyTarget(mTarget); }
         const Mesh& GetMesh() override { return mMesh; }
         unsigned long long MeshRevision() override { return 1; }
         Mat4 GetModelMatrix() const override { return Mat4::Identity(); }
         Material GetMaterial() const override { return Material(); }
         const std::vector<Particle>* GetPointCloud() override { return &mPoints; }
         unsigned long long PointCloudRevision() override { return 1; }
         const GpuPoints* GetGpuPoints() override
         {
            if (mUp.count == 0 && !GpuPointsGL::Upload(mTarget, mUp, mPoints, 1.0f, "field.probe points"))
               return nullptr;
            return &mUp;
         }

      private:
         Mesh mMesh;
         std::vector<Particle> mPoints;
         GpuPointsGL::Target mTarget;
         GpuPoints mUp;
      };

      // The same kernel as Field Modifier runs it on the graphics card: the real node over a cloud of the asked places.
      bool PointsOnGraphics(const Kernel& k, const json& at, const json& p, std::vector<std::vector<double>>& rows, std::vector<std::string>& names, std::string& error)
      {
         AskedPoints asked(at);
         FieldElementNode node;
         node.code = k.code;
         node.input = &asked;
         if (!node.Apply())
            return error = node.LastError(), false;
         for (auto& e : node.GetParamTable().Params())
            for (const Control& c : k.controls)
               if (c.name == e.name)
                  e.value = (float)c.value;
         static int sFrame = 1 << 27;   // its own frame ids: never one a patch node has seen
         for (int f = 0; f < std::max(1, p.value("frames", 1)); f++)
            node.CookIfNeeded(++sFrame);
         const GpuPoints* got = node.GetGpuPoints();
         if (got == nullptr)
            return error = "this kernel stays on the processor" + (node.PointGpuFallback().empty() ? std::string() : ": " + node.PointGpuFallback()), false;
         static unsigned int sFbo = 0;
         std::vector<float> pos, col;
         if (!GLUtil::ReadTexturePixels(sFbo, got->posTex, got->texW, got->texH, pos) || !GLUtil::ReadTexturePixels(sFbo, got->colorTex, got->texW, got->texH, col))
            return error = "the points could not be read back (no graphics device here?)", false;
         for (size_t i = 0; i < at.size(); i++)
            rows.push_back({ pos[4 * i], pos[4 * i + 1], pos[4 * i + 2], col[4 * i], col[4 * i + 1], col[4 * i + 2] });
         names = { "P.x", "P.y", "P.z", "Cd.r", "Cd.g", "Cd.b" };
         return true;
      }

      // One row of numbers per place asked for. What a place is depends on the kind: a time in seconds for signal and
      // sound, [u, v] or [u, v, time] for a picture, [x, y, z] for a point.
      bool Evaluate(Kernel& k, const json& at, const json& p, std::vector<std::vector<double>>& rows, std::vector<std::string>& names,
                    std::string& error)
      {
         rows.clear();
         names.clear();
         const double time = p.value("time", 0.0);
         if (k.kind == "signal")
         {
            Field::FieldVM vm;
            for (const json& a : at)
            {
               const auto n = Numbers(a);
               Field::ExecutionEnv env;
               env.t = n.empty() ? time : n[0];
               env.frame = std::floor(env.t * 60.0);
               Field::VectorResult r;
               if (!vm.ExecuteVector(k.signal, env, r, error))
                  return false;
               rows.push_back(std::vector<double>(r.v, r.v + r.lanes));
            }
            names = { "x", "y", "z", "w" };
            return true;
         }
         if (k.kind == "element" && p.value("on", std::string()) == "graphics")
            return PointsOnGraphics(k, at, p, rows, names, error);
         if (k.kind == "element")
         {
            Mesh m;
            for (const json& a : at)
            {
               auto n = Numbers(a);
               n.resize(3, 0.0);
               Vertex v{};
               v.px = (float)n[0], v.py = (float)n[1], v.pz = (float)n[2];
               const float len = std::sqrt(v.px * v.px + v.py * v.py + v.pz * v.pz);
               v.nx = len > 0 ? v.px / len : 0.0f, v.ny = len > 0 ? v.py / len : 1.0f, v.nz = len > 0 ? v.pz / len : 0.0f;
               m.vertices.push_back(v);
            }
            Field::ElementStore store;
            store.FromMesh(m, m.vertices.size());
            for (const auto& [name, type] : k.element.declaredAttribs)
               if (!store.HasAttrib(name))
                  store.DeclareAttrib(name, type);
            Field::FieldState state;
            for (const auto& s : k.elementState)
               state.DeclareCell(s.name, s.typeName, s.type, s.lanes, s.initialValues, s.domain);
            state.Allocate(Field::Domain::Element, m.vertices.size());
            std::map<std::string, float> params;
            for (const Control& c : k.controls)
               params[c.name] = (float)c.value;
            Field::ElementVM vm;
            const int frames = std::max(1, p.value("frames", 1));
            for (int f = 0; f < frames; f++)
            {
               if (f > 0)
                  store.FromMesh(m, m.vertices.size());
               Field::ExecutionEnv env;
               env.t = time + f / 60.0;
               env.frame = f;
               env.age = f;
               env.params = &params;
               env.state = &state;
               if (!vm.Execute(k.element, store, env, error))
                  return false;
            }
            names = { "P.x", "P.y", "P.z", "N.x", "N.y", "N.z", "Cd.r", "Cd.g", "Cd.b" };
            for (const auto& [name, type] : k.element.declaredAttribs)
               names.push_back(name);
            for (const std::string& o : k.elementOutputs)
               names.push_back(o);
            for (size_t i = 0; i < m.vertices.size(); i++)
            {
               std::vector<double> r = { store.Px()[i], store.Py()[i], store.Pz()[i], store.Nx()[i], store.Ny()[i],
                                         store.Nz()[i], store.Cr()[i], store.Cg()[i], store.Cb()[i] };
               for (const auto& [name, type] : k.element.declaredAttribs)
               {
                  const std::vector<float>* lane = store.GetAttribLane(name);
                  r.push_back(lane != nullptr && i < lane->size() ? (*lane)[i] : 0.0);
               }
               for (const std::string& o : k.elementOutputs)
               {
                  float v = 0.0f;
                  vm.ReadFrameVar(o, v);
                  r.push_back(v);
               }
               rows.push_back(r);
            }
            return true;
         }
         if (k.kind == "synth" || k.kind == "effect" || k.kind == "notes")
         {
            const double sr = 48000.0;
            double last = 0.0;
            for (const json& a : at)
            {
               const auto n = Numbers(a);
               last = std::max(last, n.empty() ? 0.0 : n[0]);
            }
            if (last > 20.0)
            {
               error = "sound can be read up to 20 seconds in";
               return false;
            }
            const Audio s = RunAudio(k, (int)(last * sr) + 1, sr, p.value("hz", 440.0), p.value("input", std::string("sine")));
            for (const json& a : at)
            {
               const auto n = Numbers(a);
               rows.push_back({ s.out[(size_t)(std::max(0.0, n.empty() ? 0.0 : n[0]) * sr)] });
            }
            names = { "out" };
            return true;
         }
         if (k.kind != "pixel")
         {
            error = "a " + k.kind + " kernel has no value of its own to read; put it in a node and use look or geometry_stats";
            return false;
         }
         // The GPU runs the real node; each distinct time is one picture.
         const int w = p.value("width", 256), h = p.value("height", 256);
         if (k.node == nullptr)
         {
            k.node = std::make_unique<FieldPixelNode>();
            k.node->code = k.code;
            k.node->width = (float)w;
            k.node->height = (float)h;
            if (!k.node->Apply())
            {
               error = k.node->LastError();
               return false;
            }
         }
         for (auto& e : k.node->GetParamTable().Params())
            for (const Control& c : k.controls)
               if (c.name == e.name)
                  e.value = (float)c.value;
         static uint64_t sFrame = 1ull << 40;   // its own frame ids: never one a patch node has seen
         static unsigned int sFbo = 0;
         const int frames = std::max(1, p.value("frames", 1));
         for (int f = 0; f < frames; f++)
            k.node->CookIfNeeded(++sFrame);
         std::vector<float> rgba;
         if (k.node->GetOutputTexture() == 0 ||
             !GLUtil::ReadTexturePixels(sFbo, k.node->GetOutputTexture(), k.node->GetOutputWidth(), k.node->GetOutputHeight(), rgba))
         {
            error = "the picture could not be read back (no graphics device here?)";
            return false;
         }
         const int tw = k.node->GetOutputWidth(), th = k.node->GetOutputHeight();
         for (const json& a : at)
         {
            auto n = Numbers(a);
            n.resize(2, 0.5);
            const int x = std::clamp((int)(n[0] * tw), 0, tw - 1), y = std::clamp((int)(n[1] * th), 0, th - 1);
            const float* c = rgba.data() + 4 * ((size_t)y * tw + x);
            rows.push_back({ c[0], c[1], c[2], c[3] });
         }
         names = { "r", "g", "b", "a" };
         return true;
      }

      // Places to try when the caller names none.
      json DefaultPlaces(const std::string& kind)
      {
         json at = json::array();
         if (kind == "pixel")
         {
            for (int y = 0; y < 4; y++)
               for (int x = 0; x < 4; x++)
                  at.push_back({ (x + 0.5) / 4, (y + 0.5) / 4 });
         }
         else if (kind == "element")
            at = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { -1, -1, -1 }, { 0.5, 0.5, 0.5 } };
         else
            for (int i = 0; i < 16; i++)
               at.push_back(i * (kind == "signal" ? 0.25 : 0.0371));
         return at;
      }

      json RowJson(const std::vector<double>& r) { return r.size() == 1 ? json(r[0]) : json(r); }

      // ---- the language, as data -----------------------------------------------------------------------------------
      struct Doc
      {
         const char* name;
         const char* signature;
         const char* where;      // domains, or "all"
         const char* about;
         const char* example;
      };

      const std::vector<Doc>& Docs()
      {
         static const std::vector<Doc> d = {
            { "sin", "sin(x)", "all", "Sine, x in radians", "sin(t * 6.28318)" },
            { "cos", "cos(x)", "all", "Cosine, x in radians", "cos(t)" },
            { "tan", "tan(x)", "all", "Tangent, x in radians", "tan(0.5)" },
            { "tanh", "tanh(x)", "all", "Soft limit to -1..1", "tanh(2.0 * sin(t))" },
            { "abs", "abs(x)", "all", "Distance from zero", "abs(sin(t))" },
            { "floor", "floor(x)", "all", "Round down", "floor(t)" },
            { "ceil", "ceil(x)", "all", "Round up", "ceil(t)" },
            { "round", "round(x)", "all", "Nearest whole number", "round(t)" },
            { "sign", "sign(x)", "all", "-1, 0 or 1", "sign(sin(t))" },
            { "exp", "exp(x)", "all", "e to the power x", "exp(-t)" },
            { "sqrt", "sqrt(x)", "all", "Square root; 0 below zero", "sqrt(t)" },
            { "log", "log(x)", "all", "Natural logarithm; held at log(1e-9) from there down", "log(1.0 + t)" },
            { "fract", "fract(x)", "all", "The part after the point: a 0..1 ramp", "fract(t)" },
            { "normalize", "normalize(v)", "pixel, material, element", "Same direction, length 1", "normalize(vec3(1, 2, 3))" },
            { "length", "length(v)", "pixel, material, element", "Length of a vector", "length(vec2(3, 4))" },
            { "distance", "distance(a, b)", "pixel, material, element", "Distance between two points", "distance(vec2(0, 0), vec2(3, 4))" },
            { "dot", "dot(a, b)", "pixel, material, element", "How much two vectors point the same way", "dot(vec3(1, 0, 0), vec3(0.5, 0, 0))" },
            { "cross", "cross(a, b)", "pixel, material, element", "Vector square to both", "cross(vec3(1, 0, 0), vec3(0, 1, 0))" },
            { "min", "min(a, b)", "all", "The smaller", "min(t, 1.0)" },
            { "max", "max(a, b)", "all", "The larger", "max(sin(t), 0.0)" },
            { "mod", "mod(x, m)", "all", "Remainder, with the sign of x; 0 when m is 0. Always 0..m: x - m * floor(x / m)", "mod(t, 2.0)" },
            { "fmod", "fmod(x, m)", "all", "Remainder, as mod", "fmod(t, 2.0)" },
            { "pow", "pow(x, p)", "all", "x to the power p; 0 where that has no answer", "pow(0.5, 2.0)" },
            { "step", "step(edge, x)", "all", "0 below edge, 1 from it on", "step(0.5, fract(t))" },
            { "atan2", "atan2(y, x)", "all", "Angle of a point, radians", "atan2(1.0, 1.0)" },
            { "clamp", "clamp(x, lo, hi)", "all", "Keep x inside lo..hi", "clamp(t, 0.0, 1.0)" },
            { "smoothstep", "smoothstep(a, b, x)", "all", "Smooth 0 to 1 while x goes from a to b", "smoothstep(0.0, 1.0, t)" },
            { "lerp", "lerp(a, b, k)", "all", "Blend a to b", "lerp(0.0, 10.0, 0.5)" },
            { "mix", "mix(a, b, k)", "all", "Blend a to b, as lerp", "mix(0.0, 10.0, 0.5)" },
            { "if", "if(test, a, b)", "all", "a when test is true, else b", "if(t > 1.0, 1.0, 0.0)" },
            { "vec2", "vec2(x, y)", "signal, pixel, material, element", "Two numbers as one", "vec2(1.0, 2.0)" },
            { "vec3", "vec3(x, y, z)", "signal, pixel, material, element", "Three numbers as one", "vec3(1.0, 0.5, 0.0)" },
            { "vec4", "vec4(x, y, z, w)", "signal, pixel, material, element", "Four numbers as one", "vec4(1.0, 0.5, 0.0, 1.0)" },
            { "rand", "rand(min=0, max=1, speed=1, seed=0)", "signal, pixel, material, element, notes", "Smooth random value over time; 0 to 4 arguments", "rand(0.0, 1.0, 2.0, 0.0)" },
            { "noise", "noise(min=0, max=1, speed=1, seed=0)", "signal, pixel, material, element", "Random value over time; 0 to 4 arguments. For noise over space use noise3 or fbm", "noise(0.0, 1.0, 1.0, 3.0)" },
            { "sh", "sh(min=0, max=1, speed=1, seed=0)", "signal, pixel, material, element", "Random value held, then jumping; 0 to 4 arguments", "sh(0.0, 1.0, 4.0, 0.0)" },
            { "noise3", "noise3(p)", "signal, pixel, material, element", "Noise over space, p is a vec3", "noise3(vec3(t, 0.0, 0.0))" },
            { "noise4", "noise4(p, w)", "signal, pixel, material, element", "Noise over space that also changes along w (often time)", "noise4(vec3(1.0, 2.0, 3.0), t)" },
            { "fbm", "fbm(p, octaves, gain, lacunarity)", "signal, pixel, material, element", "Layered noise: clouds, rock, terrain", "fbm(vec3(t, 0.0, 0.0), 5.0, 0.5, 2.0)" },
            { "voronoi3", "voronoi3(p)", "signal, pixel, material, element", "Cells; gives a vec3", "voronoi3(vec3(t, 0.0, 0.0))" },
            { "wave", "wave(p)", "signal, pixel, material, element", "Bands along space", "wave(vec3(t, 0.0, 0.0))" },
            { "checker", "checker(p)", "signal, pixel, material, element", "Checkerboard, 0 or 1", "checker(vec3(t, 0.0, 0.0))" },
            { "gradient", "gradient(p)", "signal, pixel, material, element", "Ramp along space", "gradient(vec3(0.5, 0.0, 0.0))" },
            { "white", "white(p)", "signal, pixel, material, element", "A different random value at every point", "white(vec3(t, 0.0, 0.0))" },
            { "brick", "brick(p, mortar)", "signal, pixel, material, element", "Brick pattern", "brick(vec3(t, 0.0, 0.0), 0.05)" },
            { "img", "img(slot, uv)", "material", "Read one of the material's pictures, raw", "" },
            { "imgc", "imgc(slot, uv)", "material", "Read one of the material's pictures as colour", "" },
            { "reduce.sum", "reduce.sum(x)", "element", "Add up x over every point", "" },
            { "reduce.mean", "reduce.mean(x)", "element", "Average x over every point", "" },
            { "reduce.min", "reduce.min(x)", "element", "Smallest x of all points", "" },
            { "reduce.max", "reduce.max(x)", "element", "Largest x of all points", "" },
            { "reduce.rms", "reduce.rms(x) or reduce.rms(in, loHz, hiHz)", "element, sound", "Level of x; with two frequencies, the level of that band of the sound", "" },
            { "delay", "delay(x, samples)", "sound", "x as it was that many samples ago; the length is fixed when compiled", "" },
            { "note", "note(pitch, velocity, length)", "notes", "Play a note", "" },
            { "tick", "tick(beats)", "notes", "1 on the one sample where that many beats have passed", "" },
            { "deg", "deg(step)", "notes", "MIDI number of a scale step in the patch's key", "" },
            { "emit", "emit(\"Node Type\", keys...)", "graph", "Add a node; gives a handle", "" },
            { "connect", "connect(src, slot, dst, slot)", "graph", "Wire two emitted nodes", "" },
            { "set", "set(node, \"param\", value)", "graph", "Set a control of an emitted node", "" },
            { "place", "place(node, x, y)", "graph", "Put an emitted node on the canvas", "" },
            { "bend", "bend(phase, amount)", "all", "Reshape a 0..1 phase by bending it", "bend(fract(t), 0.5)" },
            { "pinch", "pinch(phase, amount)", "all", "Reshape a 0..1 phase by pinching it", "pinch(fract(t), 0.5)" },
            { "mirror", "mirror(phase, amount)", "all", "Fold a 0..1 phase back on itself", "mirror(fract(t), 0.5)" },
            { "skew", "skew(phase, amount)", "all", "Move the middle of a 0..1 phase", "skew(fract(t), 0.5)" },
            { "formant", "formant(phase, ratio)", "all", "Run the wave faster inside each cycle", "formant(fract(t), 2.0)" },
            // names a kernel can read
            { "t", "t", "all", "Seconds", "t" },
            { "dt", "dt", "all", "Seconds since the last frame", "dt" },
            { "frame", "frame", "all", "Frame number", "frame" },
            { "uv", "uv", "pixel, material, element", "Where in the picture, 0..1", "" },
            { "xy", "xy", "pixel", "Where in the picture, in pixels", "" },
            { "res", "res", "pixel", "Picture size in pixels", "" },
            { "aspect", "aspect", "pixel", "Width over height", "" },
            { "col", "col", "pixel", "Colour of this pixel: read it, write it", "" },
            { "alpha", "alpha", "pixel", "Opacity of this pixel", "" },
            { "age", "age", "pixel, element", "Frames since the kernel's memory was cleared", "" },
            { "P", "P", "element, material", "Position of this point (a vec3)", "" },
            { "N", "N", "element, material", "Direction the surface faces", "" },
            { "Cd", "Cd", "element", "Colour of this point", "" },
            { "i", "i", "element", "Number of this point", "" },
            { "count", "count", "element", "How many points", "" },
            { "in", "in", "sound", "The sound coming in", "" },
            { "out", "out", "sound", "The sound going out: write it", "" },
            { "sr", "sr", "sound", "Samples per second", "" },
            { "n", "n", "sound", "Sample number", "" },
            { "freq", "freq", "synth, notes", "Pitch of the held note, Hz", "" },
            { "gate", "gate", "synth, notes", "1 while the note is held", "" },
            { "noteOn", "noteOn", "sound", "1 on the one sample a note starts", "" },
            { "notePitch", "notePitch", "sound", "Pitch of the last note, Hz", "" },
            { "noteVel", "noteVel", "sound", "How hard the last note was played, 0..1", "" },
            { "noteNum", "noteNum", "notes", "MIDI number of the last note", "" },
            { "beat", "beat", "notes", "Song position in beats", "" },
            { "bin", "bin", "spectral", "Number of this frequency band", "" },
            { "bins", "bins", "spectral", "How many bands", "" },
            { "binhz", "binhz", "spectral", "Width of a band, Hz", "" },
            { "mag", "mag", "spectral", "Loudness of this band: read it, write it", "" },
            { "phase", "phase", "spectral", "Phase of this band", "" },
         };
         return d;
      }

      json DocJson(const Doc& d, bool full)
      {
         json j = { { "name", d.name }, { "signature", d.signature }, { "domains", d.where }, { "about", d.about } };
         if (!full)
            return j;
         if (d.example[0] != 0)
         {
            Kernel k;
            k.kind = "signal";
            k.code = d.example;
            j["example"] = d.example;
            std::vector<std::vector<double>> rows;
            std::vector<std::string> names;
            std::string err;
            if (Compile(k) && Evaluate(k, json::array({ 0.25, 0.75 }), json::object(), rows, names, err))
               j["example_values"] = { { "t=0.25", RowJson(rows[0]) }, { "t=0.75", RowJson(rows[1]) } };
            return j;
         }
         static const std::map<std::string, std::string> kUse = {
            { "element", "P += N * sin(P.y * 4.0 + t) * 0.1" }, { "pixel", "col = vec3(uv.x, uv.y, 0.5);" },
            { "sound", "out = in * 0.5" }, { "notes", "if tick(1) { note(60, 0.8, 0.5) }" }, { "spectral", "mag = mag * 0.5" },
            { "graph", "a = emit(\"Noise\")\nplace(a, 0, 0)" },
         };
         for (const auto& [where, code] : kUse)
            if (std::string(d.where).find(where) != std::string::npos)
            {
               j["example"] = code;
               break;
            }
         return j;
      }

      struct Example
      {
         std::string name, code;
      };

      template <typename Node>
      void Take(std::vector<Example>& out)
      {
         for (const auto& p : Node::Presets())
            out.push_back({ p.name, p.code });
      }

      std::vector<Example> Examples(const std::string& kind)
      {
         std::vector<Example> out;
         if (kind == "pixel") Take<FieldPixelNode>(out);
         else if (kind == "element") Take<FieldElementNode>(out);
         else if (kind == "synth") Take<FieldSynthNode>(out);
         else if (kind == "effect") Take<FieldSampleNode>(out);
         else if (kind == "notes") Take<FieldNotesNode>(out);
         else if (kind == "spectral") Take<SpectralFieldNode>(out);
         else if (kind == "graph") Take<FieldGraphNode>(out);
         else if (kind == "material")
            for (const auto& p : FieldPixelNode::MaterialPresets())
               out.push_back({ p.name, p.code });
         return out;
      }

      // ---- commands ------------------------------------------------------------------------------------------------
      bool Check(const json& p, json& out, std::string& error)
      {
         Kernel k;
         std::string why;
         out["errors"] = json::array();
         if (!Load(p, k, why))
         {
            if (k.error.message.empty())
            {
               error = why;
               return false;
            }
            out["ok"] = false;
            out["errors"].push_back(ErrorJson(k));
            return true;
         }
         out["ok"] = true;
         out["kind"] = k.kind;
         out["changes_over_time"] = k.moves;
         out["pins"] = k.pins;
         out["state"] = k.state;
         return true;
      }

      // A name the kernel uses but never declares is a control the writer meant: it is listed too, with the line that
      // declares it, so a half-written kernel still answers.
      bool Controls(const json& p, json& out, std::string& error)
      {
         Kernel k;
         std::set<std::string> missing;
         json q = p;
         bool wrapped = false;
         while (!Load(q, k, error))
         {
            const std::string mark = "undeclared identifier '";
            const size_t at = k.error.message.find(mark);
            const std::string code = k.code, kind = k.kind;
            if (code.empty() || k.error.message.empty())
               return false;
            std::string next;
            if (at != std::string::npos && missing.size() < 32)
            {
               const size_t from = at + mark.size();
               const std::string name = k.error.message.substr(from, k.error.message.find('\'', from) - from);
               if (!missing.insert(name).second)
                  return false;
               next = "param float " + name + " = 0.5 [0, 1]\n" + code;
            }
            else if (!wrapped && code.find('=') == std::string::npos && (kind == "pixel" || kind == "element" || kind == "synth" || kind == "effect"))
            {
               wrapped = true;   // a bare formula: read it as the kernel's result
               next = kind == "pixel" ? "col = vec3(" + code + ");" : kind == "element" ? "P.y += " + code : "out = " + code;
            }
            else
               return false;
            q.erase("node");
            q["kind"] = kind;
            q["code"] = next;
            k = Kernel{};
            error.clear();
         }
         out["controls"] = json::array();
         for (const Control& c : k.controls)
         {
            json j = { { "name", c.name }, { "default", c.value }, { "range", { c.lo, c.hi } } };
            if (missing.count(c.name) != 0)
               j["declare_with"] = "param float " + c.name + " = 0.5 [0, 1]";
            out["controls"].push_back(j);
         }
         return true;
      }

      bool Probe(const json& p, json& out, std::string& error)
      {
         Kernel k;
         if (!Load(p, k, error))
            return false;
         const json at = p.contains("at") ? p["at"] : DefaultPlaces(k.kind);
         std::vector<std::vector<double>> rows;
         std::vector<std::string> names;
         if (!Evaluate(k, at, p, rows, names, error))
            return false;
         out["values"] = json::array();
         for (const auto& r : rows)
            out["values"].push_back(RowJson(r));
         if (!rows.empty() && rows[0].size() > 1)
            out["columns"] = std::vector<std::string>(names.begin(), names.begin() + (long)std::min(names.size(), rows[0].size()));
         if (!p.contains("at"))
            out["at"] = at;
         return true;
      }

      bool Test(const json& p, json& out, std::string& error)
      {
         Kernel k;
         if (!Load(p, k, error))
            return false;
         json at = json::array();
         for (const json& c : p["cases"])
         {
            if (!c.is_object() || !c.contains("at") || (!c.contains("is") && !c.contains("above") && !c.contains("below")))
            {
               error = "each case is {\"at\": place, \"is\": value} or has \"above\" / \"below\"";
               return false;
            }
            at.push_back(c["at"]);
         }
         std::vector<std::vector<double>> rows;
         std::vector<std::string> names;
         if (!Evaluate(k, at, p, rows, names, error))
            return false;
         const double tol = p.value("tolerance", 0.001);
         int passed = 0;
         out["failures"] = json::array();
         for (size_t i = 0; i < rows.size(); i++)
         {
            const json& c = p["cases"][i];
            const auto holds = [&](const char* key, auto&& test)
            {
               if (!c.contains(key))
                  return true;
               const auto want = Numbers(c[key]);
               for (size_t j = 0; j < want.size(); j++)
                  if (j >= rows[i].size() || !test(rows[i][j], want[j]))
                     return false;
               return !want.empty();
            };
            const bool ok = holds("is", [&](double a, double b) { return std::fabs(a - b) <= tol; }) &&
                            holds("above", [](double a, double b) { return a > b; }) && holds("below", [](double a, double b) { return a < b; });
            passed += ok;
            if (!ok)
               out["failures"].push_back({ { "case", c }, { "got", RowJson(rows[i]) } });
         }
         out["ok"] = passed == (int)rows.size();
         out["passed"] = passed;
         out["of"] = rows.size();
         return true;
      }

      bool Compare(const json& p, json& out, std::string& error)
      {
         Kernel a, b;
         if (!Load(p, a, error, "a"))
            return error = "a: " + error, false;
         if (!Load(p, b, error, "b"))
            return error = "b: " + error, false;
         const json at = p.contains("at") ? p["at"] : DefaultPlaces(a.kind);
         std::vector<std::vector<double>> ra, rb;
         std::vector<std::string> names;
         if (!Evaluate(a, at, p, ra, names, error) || !Evaluate(b, at, p, rb, names, error))
            return false;
         double worst = 0.0, sum = 0.0;
         size_t n = 0, where = 0;
         for (size_t i = 0; i < ra.size(); i++)
            for (size_t j = 0; j < std::min(ra[i].size(), rb[i].size()); j++, n++)
            {
               const double d = std::fabs(ra[i][j] - rb[i][j]);
               sum += d;
               if (d > worst)
                  worst = d, where = i;
            }
         out = { { "same", worst <= p.value("tolerance", 0.0001) }, { "largest_difference", worst }, { "average_difference", n ? sum / (double)n : 0.0 },
                 { "places", at.size() }, { "instructions", { a.instructions, b.instructions } } };
         if (worst > 0.0)
            out["worst_at"] = { { "at", at[where] }, { "a", RowJson(ra[where]) }, { "b", RowJson(rb[where]) } };
         return true;
      }

      bool CostOf(const json& p, json& out, std::string& error)
      {
         Kernel k;
         if (!Load(p, k, error))
            return false;
         using Clock = std::chrono::steady_clock;
         const auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
         out = { { "kind", k.kind }, { "instructions", k.instructions }, { "memory_cells", k.stateCells } };
         std::vector<std::vector<double>> rows;
         std::vector<std::string> names;
         if (k.kind == "synth" || k.kind == "effect" || k.kind == "notes")
         {
            const auto t0 = Clock::now();
            const Audio a = RunAudio(k, 48000, 48000.0, 440.0, "sine");
            const double cost = ms(t0);
            out["ms_per_second_of_sound"] = cost;
            out["share_of_realtime"] = cost / 1000.0;
            out["voices_that_fit_in_half_a_core"] = (int)(500.0 / std::max(cost, 0.001));
            out["bad_samples"] = a.bad;
         }
         else if (k.kind == "element")
         {
            const int points = p.value("points", 20000);
            json at = json::array();
            for (int i = 0; i < points; i++)
               at.push_back({ std::cos(i * 2.4), i * 2.0 / points - 1.0, std::sin(i * 2.4) });
            const auto t0 = Clock::now();
            if (!Evaluate(k, at, p, rows, names, error))
               return false;
            out["ms_per_cook"] = ms(t0);
            out["points"] = points;
         }
         else if (k.kind == "pixel")
         {
            json q = p;
            q["width"] = p.value("width", 1920);
            q["height"] = p.value("height", 1080);
            const json at = json::array({ { 0.5, 0.5 } });
            if (!Evaluate(k, at, q, rows, names, error))
               return false;   // first run compiles the shader
            double one = 0.0, many = 0.0;
            auto t0 = Clock::now();
            if (!Evaluate(k, at, q, rows, names, error)) return false;
            one = ms(t0);
            q["frames"] = 21;
            t0 = Clock::now();
            if (!Evaluate(k, at, q, rows, names, error)) return false;
            many = ms(t0);
            out["ms_per_frame"] = std::max(0.0, (many - one) / 20.0);
            out["size"] = { q["width"], q["height"] };
            out["branches"] = k.glsl.branchCount;
            out["texture_reads_per_pixel"] = k.glsl.offsetReadCount;
         }
         else if (k.kind == "signal")
         {
            Field::FieldVM vm;
            Field::VectorResult r;
            Field::ExecutionEnv env;
            const auto t0 = Clock::now();
            for (int i = 0; i < 20000; i++)
            {
               env.t = i / 60.0;
               vm.ExecuteVector(k.signal, env, r, error);
            }
            out["microseconds_per_read"] = ms(t0) / 20.0;
         }
         return true;
      }

      bool Compiled(const json& p, json& out, std::string& error)
      {
         Kernel k;
         if (!Load(p, k, error))
            return false;
         const std::string to = p.value("to", std::string("glsl"));
         out["kind"] = k.kind;
         if (k.kind == "pixel")
         {
            out["runs_on"] = "graphics card, once per pixel";
            out["once_per_frame"] = k.pixel.prologue.size();
            out["per_pixel"] = k.pixel.pixelBody.size();
            const std::string src = to == "msl" ? Field::EmitMsl(k.pixel).source : k.glsl.source;
            out["language"] = to == "msl" ? "msl" : "glsl";
            out["text"] = src;
         }
         else if (k.kind == "element")
         {
            out["runs_on"] = "processor, once per point";
            out["once_per_frame"] = k.element.prologue.code.size();
            out["per_point"] = k.element.loop.code.size();
            out["after_all_points"] = k.element.postLoop.code.size();
            json reads = json::array();
            for (const auto& [name, lanes] : k.element.neighbourBases)
               reads.push_back(name);
            out["reads_other_points"] = reads;
         }
         else if (IsSample(k.kind))
         {
            out["runs_on"] = k.kind == "spectral" ? "audio thread, once per band" : "audio thread, once per sample";
            out["instructions"] = k.instructions;
            out["registers"] = k.sample.numRegs;
            out["limits"] = { { "instructions", Field::kSampleMaxInstr }, { "registers", Field::kSampleMaxRegs }, { "state", Field::kSampleMaxStateCells } };
            json delays = json::array();
            for (const auto& d : k.sample.delays)
               delays.push_back(d.length);
            out["delay_lengths"] = delays;
         }
         else
         {
            out["runs_on"] = k.kind == "graph" ? "once, when the code changes" : k.kind == "material" ? "inside the 3D renderer, once per hit" : "once per frame";
            out["instructions"] = k.instructions;
         }
         return true;
      }

      bool DocsCmd(const json& p, json& out, std::string& error)
      {
         const std::string name = p.value("name", std::string()), domain = p.value("domain", std::string());
         if (!name.empty())
         {
            for (const Doc& d : Docs())
               if (name == d.name)
               {
                  out = DocJson(d, true);
                  return true;
               }
            error = "Field has no '" + name + "'; field.docs with no name lists everything";
            return false;
         }
         out["functions"] = json::array();
         for (const Doc& d : Docs())
         {
            const std::string where = d.where;
            const bool sound = domain == "synth" || domain == "effect" || domain == "notes";
            if (domain.empty() || where == "all" || where.find(domain) != std::string::npos || (sound && where.find("sound") != std::string::npos))
               out["functions"].push_back(DocJson(d, false));
         }
         out["declare"] = { { "control", "param float speed = 0.5 [0, 2]" }, { "memory", "state float level = 0" },
                            { "point value", "attrib float heat = 0" }, { "output pin", "output frame float glow = abs(sin(t))" },
                            { "loop", "for k in 0..8 { ... }" } };
         out["rule"] = "rates are worked out for you: never write one. pixel statements end with ;";
         return true;
      }

      bool ExamplesCmd(const json& p, json& out, std::string& error)
      {
         const std::string kind = p.value("kind", std::string("pixel")), name = p.value("name", std::string());
         const auto all = Examples(kind);
         out["examples"] = json::array();
         for (const Example& e : all)
         {
            if (name.empty())
               out["examples"].push_back(e.name);
            else if (e.name == name)
            {
               out = { { "name", e.name }, { "kind", kind }, { "code", e.code } };
               return true;
            }
         }
         if (!name.empty())
            error = "no " + kind + " example '" + name + "'; leave the name out to list them";
         return name.empty();
      }

      bool Hear(const json& p, json& out, std::string& error)
      {
         Kernel k;
         if (!Load(p, k, error))
            return false;
         if (k.kind != "synth" && k.kind != "effect")
         {
            error = "field.hear is for synth and effect kernels, not " + k.kind;
            return false;
         }
         const double sr = 48000.0;
         const Audio a = RunAudio(k, (int)(p.value("seconds", 1.0) * sr), sr, p.value("hz", 440.0), p.value("input", std::string("sine")));
         double peak = 0.0, sum = 0.0, dc = 0.0;
         int crossings = 0, first = -1, last = -1;
         for (size_t i = 0; i < a.out.size(); i++)
         {
            peak = std::max(peak, (double)std::fabs(a.out[i]));
            sum += (double)a.out[i] * a.out[i];
            dc += a.out[i];
            if (i > 0 && a.out[i - 1] <= 0.0f && a.out[i] > 0.0f)
            {
               crossings++;
               first = first < 0 ? (int)i : first;
               last = (int)i;
            }
         }
         const double n = std::max<double>(1.0, (double)a.out.size());
         out = { { "peak", peak }, { "rms", std::sqrt(sum / n) }, { "offset", dc / n }, { "bad_samples", a.bad },
                 { "upward_crossings_per_second", crossings > 1 ? (crossings - 1) * sr / std::max(1, last - first) : 0.0 },
                 { "verdict", a.bad > 0 ? "blows up" : peak < 1e-5 ? "silent" : peak > 1.0 ? "louder than full scale" : "fine" } };
         return true;
      }

      const std::string kWhat = "kind:" + std::string(kKinds) + "=pixel code:text {the kernel} node:node {or a node that holds one} set:object {control values} ";
   }

   void DeclareField()
   {
      const auto add = [](const char* name, const char* about, std::string args, const char* returns, const char* example, Cost cost, Run run)
      { Declare({ name, "field", about, std::move(args), returns, example, false, cost, std::move(run), {} }); };

      add("field.check", "Compile a kernel without a patch; errors with line, column and the line's text", kWhat, "ok, errors, pins, state",
          R"j({"kind":"pixel","code":"col = vec3(uv.x, uv.y, 0.5);"})j", Cost::Instant, Check);
      add("field.controls", "The controls a kernel declares, with default and range", kWhat, "controls",
          R"j({"kind":"effect","code":"param float gain = 0.5 [0, 2]\nout = in * gain"})j", Cost::Instant, Controls);
      add("field.probe", "Run a kernel and read its value at chosen places: seconds for signal and sound, [u,v] for a picture, [x,y,z] for a point",
          kWhat + "at:list {places; some are chosen if absent} time:number=0 frames:int[1,2000]=1 {frames to run first, for kernels with memory} "
                  "hz:number[1,20000]=440 {note} input:sine|noise|impulse|silence=sine width:int[1,4096]=256 height:int[1,4096]=256 "
                  "on:processor|graphics=processor {where the points of an element kernel are worked out}",
          "values, columns", R"j({"kind":"signal","code":"sin(t * 6.28318)","at":[0,0.25,0.5]})j", Cost::Cook, Probe);
      add("field.test", "Check a kernel's values against what they should be", 
          kWhat + "cases:list! {each has at, and is / above / below} tolerance:number=0.001 time:number=0 frames:int[1,2000]=1 hz:number[1,20000]=440 "
                  "input:sine|noise|impulse|silence=sine width:int[1,4096]=256 height:int[1,4096]=256",
          "ok, passed, of, failures", R"j({"kind":"signal","code":"clamp(t, 0, 1)","cases":[{"at":-1,"is":0},{"at":5,"is":1}]})j", Cost::Cook, Test);
      add("field.compare", "Run two kernels at the same places and say how far apart they are",
          "kind:" + std::string(kKinds) + "=pixel a:text! b:text! at:list tolerance:number=0.0001 time:number=0 frames:int[1,2000]=1 hz:number[1,20000]=440 "
                                          "input:sine|noise|impulse|silence=sine width:int[1,4096]=256 height:int[1,4096]=256",
          "same, largest_difference, worst_at", R"j({"kind":"signal","a":"t * t","b":"pow(t, 2)"})j", Cost::Cook, Compare);
      add("field.cost", "Measure what a kernel costs to run, on this machine", kWhat + "points:int[1,2000000]=20000 width:int[1,8192]=1920 height:int[1,8192]=1080",
          "instructions, memory, time", R"j({"kind":"effect","code":"out = tanh(in * 3.0)"})j", Cost::Render, CostOf);
      add("field.hear", "Play a sound kernel for a moment: level, offset, pitch crossings, whether it blows up",
          kWhat + "seconds:number[0.01,20]=1 hz:number[1,20000]=440 input:sine|noise|impulse|silence=sine", "peak, rms, verdict",
          R"j({"kind":"synth","code":"out = sin(n / sr * freq * 6.28318) * 0.5"})j", Cost::Cook, Hear);
      add("field.compiled", "How a kernel is compiled: where each part runs, and the shader text", kWhat + "to:glsl|msl=glsl", "runs_on, counts, text",
          R"j({"kind":"pixel","code":"col = vec3(uv.x);"})j", Cost::Instant, Compiled);
      add("field.docs", "Every built-in function and name with its signature and where it works; or one of them with an example",
          "name:text domain:pixel|material|element|synth|effect|notes|spectral|graph|signal", "functions, or signature, domains, example",
          R"j({"name":"fbm"})j", Cost::Instant, DocsCmd);
      add("field.examples", "Ready kernels: their names, or the code of one", "kind:" + std::string(kKinds) + "=pixel name:text", "examples, or code",
          R"j({"kind":"element"})j", Cost::Instant, ExamplesCmd);
   }
}
