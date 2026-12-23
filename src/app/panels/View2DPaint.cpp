// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"
#include "core/GlContext.h"

namespace app::v2d
{
// ---- paint tools -------------------------------------------------------

// Pencil Auto Erase: the pixel under the stroke's start is the foreground colour, to the 8-bit level.

bool PencilOnForeground(const float k[3], const float fg[3])
{
   for (int c = 0; c < 3; c++)
      if (std::lround(k[c] * 255.0f) != std::lround(fg[c] * 255.0f))
         return false;
   return true;
}

// The brush and eraser settings kept between runs: "<b|e> <field> <values>" lines in the app's support folder.

bool MixerState3(const float* a, const float* b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }

std::string BrushFile() { return AppPaths::AppSupportDir() + "/2dview-brushes.txt"; }

std::string BrushText()
{
   std::ostringstream o;
   auto put = [&](char who, BrushEngine::Brush& b)
   {
      BrushFields(b, [&](const char* n, float* v, int c)
      {
         o << who << " " << n;
         for (int k = 0; k < c; k++)
            o << " " << v[k];
         o << "\n";
      });
   };
   put('b', sBrush);
   put('e', sEraser);
   return o.str();
}

void LoadBrushes()
{
   std::ifstream in(AppPaths::FsPath(BrushFile()));
   std::string line;
   while (std::getline(in, line))
   {
      std::istringstream s(line);
      char who = 0;
      std::string name;
      if (!(s >> who >> name))
         continue;
      std::vector<float> vals;
      for (float v; s >> v;)
         vals.push_back(v);
      BrushFields(who == 'e' ? sEraser : sBrush, [&](const char* n, float* v, int c)
      {
         if (name == n && (int)vals.size() >= c)
            std::copy(vals.begin(), vals.begin() + c, v);
      });
   }
   sEraser.mode = BrushEngine::kErase;
}

// Writes the settings when they changed, at most once a second.

void SaveBrushesIfChanged()
{
   static std::string last;
   static double at = -10.0;
   if (std::getenv("INFINITE_VIEW2DTEST") != nullptr || ImGui::GetTime() - at < tok::motion_s_save_settle)
      return;
   at = ImGui::GetTime();
   const std::string now = BrushText();
   if (last.empty())
   {
      last = now;   // the first look: what was loaded
      return;
   }
   if (now == last)
      return;
   last = now;
   std::error_code ec;
   std::filesystem::create_directories(AppPaths::AppSupportDir(), ec);
   std::ofstream(AppPaths::FsPath(BrushFile())) << now;
}

std::string UserPresetFile() { return AppPaths::AppSupportDir() + "/2dview-brush-presets.txt"; }

std::string UserPresetText()
{
   std::ostringstream o;
   for (UserPreset& u : sUserPresets)
   {
      o << "preset " << (u.erase ? 'e' : 'b') << " " << u.name << "\n";
      o << "captures " << (int)u.capSize << " " << (int)u.capTool << " " << (int)u.capColour << "\n";
      if (u.capColour)
         o << "colour " << u.brush.color[0] << " " << u.brush.color[1] << " " << u.brush.color[2] << "\n";   // the captured foreground
      std::vector<uint8_t> mask;
      int side = 0;
      if (u.brush.sampledTip > 0 && BrushEngine::SampledTipPixels(u.brush.sampledTip, mask, side))
         o << "tip " << side << " " << Base64::Encode(mask.data(), mask.size()) << "\n";   // Define Brush Preset's picture
      BrushFields(u.brush, [&](const char* n, float* v, int c)
      {
         o << n;
         for (int k = 0; k < c; k++)
            o << " " << v[k];
         o << "\n";
      });
   }
   return o.str();
}

void ParseUserPresets(const std::string& text)
{
   sUserPresets.clear();
   std::istringstream in(text);
   std::string line;
   while (std::getline(in, line))
   {
      std::istringstream ls(line);
      std::string field;
      if (!(ls >> field))
         continue;
      if (field == "preset")
      {
         char who = 0;
         ls >> who;
         std::string name;
         std::getline(ls >> std::ws, name);
         if (name.empty())
            continue;
         UserPreset u;
         u.name = name;
         u.erase = who == 'e';
         u.brush = u.erase ? sEraser : sBrush;
         u.brush.sampledTip = 0;
         sUserPresets.push_back(u);
         continue;
      }
      if (sUserPresets.empty())
         continue;
      // "tip <side> <base64>" is Define Brush Preset's picture; "tip <n>" (one number) is the brush's tip shape,
      // read with the other fields below. Both lines share the name, so only the two-token form is the picture.
      std::string rest;
      std::getline(ls, rest);
      std::istringstream ps(rest);
      int side = 0;
      std::string b64;
      if (field == "tip" && ps >> side >> b64)
      {
         std::vector<uint8_t> mask;
         if (side > 0 && Base64::Decode(b64, mask) && mask.size() == (size_t)side * side)
         {
            // Back to a picture AddSampledTip reads: black, the mask as alpha.
            std::vector<uint8_t> rgba((size_t)side * side * 4, 0);
            for (size_t i = 0; i < mask.size(); i++)
               rgba[i * 4 + 3] = mask[i];
            sUserPresets.back().brush.sampledTip = BrushEngine::AddSampledTip(rgba, side, side);
         }
         continue;
      }
      std::vector<float> vals;
      std::istringstream vs(rest);
      for (float v; vs >> v;)
         vals.push_back(v);
      if (field == "captures" && vals.size() >= (size_t)params::view2d::capture_fields)
      {
         UserPreset& u = sUserPresets.back();
         u.capSize = vals[0] > tok::view2d_v_limit;
         u.capTool = vals[1] > tok::view2d_v_limit;
         u.capColour = vals[2] > tok::view2d_v_limit;
         continue;
      }
      if (field == "colour" && vals.size() >= (size_t)params::view2d::colour_fields)
      {
         std::copy(vals.begin(), vals.begin() + params::view2d::colour_fields, sUserPresets.back().brush.color);
         continue;
      }
      BrushFields(sUserPresets.back().brush, [&](const char* n, float* v, int c)
      {
         if (field == n && (int)vals.size() >= c)
            std::copy(vals.begin(), vals.begin() + c, v);
      });
   }
   for (UserPreset& u : sUserPresets)
      if (u.erase)
         u.brush.mode = BrushEngine::kErase;
}

void LoadUserPresets()
{
   if (sUserLoaded)
      return;
   sUserLoaded = true;
   if (std::getenv("INFINITE_VIEW2DTEST") != nullptr)
      return;   // the self-test keeps the user's presets untouched
   std::ifstream in(AppPaths::FsPath(UserPresetFile()));
   std::ostringstream all;
   all << in.rdbuf();
   ParseUserPresets(all.str());
}

void SaveUserPresets()
{
   if (std::getenv("INFINITE_VIEW2DTEST") != nullptr)
      return;
   std::error_code ec;
   std::filesystem::create_directories(AppPaths::AppSupportDir(), ec);
   std::ofstream(AppPaths::FsPath(UserPresetFile())) << UserPresetText();
}

// Save appends at the end; Update overwrites the picked one in place; Delete removes it.

int SaveUserPreset(const BrushEngine::Brush& b, bool erase)
{
   LoadUserPresets();
   int n = 1;
   for (const UserPreset& u : sUserPresets)
      n += u.erase == erase ? 1 : 0;
   UserPreset u { std::string(erase ? "Eraser " : "Brush ") + std::to_string(n), b, erase };
   u.capSize = sSaveCapSize;
   u.capTool = sSaveCapTool;
   u.capColour = sSaveCapColour;
   if (u.capColour)
      std::copy(sFg, sFg + 3, u.brush.color);
   sUserPresets.push_back(u);
   SaveUserPresets();
   return (int)sUserPresets.size() - 1;
}

// Rename a saved preset (PhotoCraft brush.presets.rename): no name another preset has, built-in or saved, ignoring case;

// a case-only rename of itself is fine. False leaves it as it was.

bool RenameUserPreset(int i, std::string name)
{
   LoadUserPresets();
   const auto ws = [](char c) { return c == ' ' || c == '\t'; };
   while (!name.empty() && ws(name.back()))
      name.pop_back();
   while (!name.empty() && ws(name.front()))
      name.erase(name.begin());
   if (i < 0 || i >= (int)sUserPresets.size() || name.empty())
      return false;
   const auto same = [&](const std::string& a) {
      return a.size() == name.size() && std::equal(a.begin(), a.end(), name.begin(), [](char x, char y) {
         return std::tolower((unsigned char)x) == std::tolower((unsigned char)y); });
   };
   for (const BrushEngine::Preset& bp : BrushEngine::Presets())
      if (same(bp.name))
         return false;
   for (int j = 0; j < (int)sUserPresets.size(); j++)
      if (j != i && same(sUserPresets[(size_t)j].name))
         return false;
   sUserPresets[(size_t)i].name = name;
   SaveUserPresets();
   return true;
}

int RenamePreset(int user, const BrushEngine::Brush& b, bool erase, const std::string& name)
{
   const bool copy = user < 0;
   if (copy)
      user = SaveUserPreset(b, erase);
   if (RenameUserPreset(user, name))
      return user;
   if (copy)
   {
      sUserPresets.erase(sUserPresets.begin() + user);
      SaveUserPresets();
   }
   return -1;
}

void PresetRenameDialog()
{
   if (sPresetRename.open)
   {
      ImGui::OpenPopup("##v2dpresetrename");
      sPresetRename.open = false;
   }
   if (!MenuParts::BeginPopup("##v2dpresetrename"))
      return;
   static char sBuf[sizeof sRenameBuf] = {};
   static bool sTaken = false;
   if (ImGui::IsWindowAppearing())
   {
      std::snprintf(sBuf, sizeof sBuf, "%s", sPresetRename.name.c_str());
      sTaken = false;
      UiInteract::FocusHere();
   }
   ImGui::TextUnformatted(T("Rename Preset"));
   const bool enter = FieldWell::InputText("##v2dpresetname", sBuf, sizeof sBuf, ImGuiInputTextFlags_EnterReturnsTrue);
   if (sTaken)
      ImGui::TextDisabled("%s", T("Another preset has that name"));
   const bool ok = ActionButton::Draw(T("OK"), ImVec2(0.0f, 0.0f), ActionButton::Kind::Plain);
   if (ok || enter)
   {
      const int got = RenamePreset(sPresetRename.user, sPresetRename.brush, sPresetRename.erase, sBuf);
      sTaken = got < 0;
      if (got >= 0)
      {
         (sPresetRename.erase ? sUserPickErase : sUserPick) = got;
         ImGui::CloseCurrentPopup();
      }
   }
   MenuParts::EndPopup();
}

// A saved preset onto the tool: what it did not capture stays the tool's own; a captured colour becomes the foreground.

void PickUserPreset(int i, BrushEngine::Brush& b)
{
   const UserPreset& u = sUserPresets[(size_t)i];
   const BrushEngine::Brush was = b;
   b = BrushEngine::WithProtectedTexture(u.brush, b);
   if (!u.capSize)
      b.size = was.size;
   if (!u.capTool)
   {
      b.mode = was.mode;
      b.opacity = was.opacity;
      b.flow = was.flow;
      b.pressureSize = was.pressureSize;
      b.pressureOpacity = was.pressureOpacity;
   }
   if (u.capColour)
      std::copy(u.brush.color, u.brush.color + 3, sFg);
}

// Previous / next brush (Photoshop's , and .): walks the tool's presets, built-in then saved, and wraps.

void StepPreset(int dir)
{
   if (sTool != kBrush && sTool != kEraser)
      return;
   LoadUserPresets();
   const bool erase = sTool == kEraser;
   const auto& presets = BrushEngine::Presets();
   std::vector<int> walk;   // >= 0 built-in index, < 0 saved index as -(i + 1)
   for (int i = 0; i < (int)presets.size(); i++)
      if ((presets[i].brush.mode == BrushEngine::kErase) == erase)
         walk.push_back(i);
   for (int i = 0; i < (int)sUserPresets.size(); i++)
      if (sUserPresets[i].erase == erase)
         walk.push_back(-(i + 1));
   if (walk.empty())
      return;
   int& preset = erase ? sEraserPreset : sBrushPreset;
   int& user = erase ? sUserPickErase : sUserPick;
   const int now = user >= 0 ? -(user + 1) : preset;
   auto at = std::find(walk.begin(), walk.end(), now);
   const int k = at == walk.end() ? 0 : (int)(at - walk.begin());
   const int next = walk[(size_t)((k + dir + (int)walk.size()) % (int)walk.size())];
   BrushEngine::Brush& b = erase ? sEraser : sBrush;
   const float keepSize = b.size;
   if (next >= 0)
   {
      preset = next;
      user = -1;
      b = BrushEngine::WithProtectedTexture(presets[(size_t)next].brush, b);
      b.size = keepSize;   // Photoshop keeps the size when stepping brushes
   }
   else
   {
      user = -next - 1;
      preset = -1;
      PickUserPreset(user, b);
   }
   if (erase)
      b.mode = BrushEngine::kErase;
}

std::vector<PatternTile>& Patterns()
{
   if (sPatterns.empty())
      for (int i = 0; i < (int)Scene2DNode::PatternNames().size(); i++)
      {
         PatternTile t;
         t.name = Scene2DNode::PatternNames()[(size_t)i];
         Scene2DNode::BuiltinPattern(i, t.rgba, t.w, t.h);
         t.key = ++sPatternKeys;
         sPatterns.push_back(std::move(t));
      }
   return sPatterns;
}

// Define Pattern: the picture inside the selection's bounds (the whole canvas with none) becomes a pattern.

bool DefinePattern(Scene2DNode* doc)
{
   const int W = doc->Doc().w, H = doc->Doc().h;
   int x0 = 0, y0 = 0, x1 = W, y1 = H;
   float lo[2], hi[2];
   if (doc->HasSelection() && doc->SelectionBounds(lo, hi))
   {
      x0 = std::max(0, (int)std::floor(lo[0]));
      y0 = std::max(0, (int)std::floor(lo[1]));
      x1 = std::min(W, (int)std::ceil(hi[0]));
      y1 = std::min(H, (int)std::ceil(hi[1]));
   }
   if (x1 <= x0 || y1 <= y0)
      return false;
   static int frame = 1 << 26;
   PatternTile t;
   float k = 1.0f;
   if (!doc->AgentLook(0, x0, y0, x1, y1, Scene2DNode::kAgentLookMax, ++frame, t.rgba, t.w, t.h, k))
      return false;
   Patterns();
   t.name = std::string(T("Pattern")) + " " + std::to_string(sPatterns.size() + 1);
   t.key = ++sPatternKeys;
   sPatterns.push_back(std::move(t));
   sPatternPick = (int)sPatterns.size() - 1;
   return true;
}

// Edit > Define Brush Preset: the selection (or the whole picture) becomes a brush tip, saved as a preset and picked.

// Dark, opaque pixels paint most, as Photoshop's; the brush takes the sample's size and 25% spacing.

bool DefineBrushPreset(Scene2DNode* doc)
{
   const int W = doc->Doc().w, H = doc->Doc().h;
   int x0 = 0, y0 = 0, x1 = W, y1 = H;
   float lo[2], hi[2];
   if (doc->HasSelection() && doc->SelectionBounds(lo, hi))
   {
      x0 = std::max(0, (int)std::floor(lo[0]));
      y0 = std::max(0, (int)std::floor(lo[1]));
      x1 = std::min(W, (int)std::ceil(hi[0]));
      y1 = std::min(H, (int)std::ceil(hi[1]));
   }
   if (x1 <= x0 || y1 <= y0)
      return false;
   static int frame = (1 << 26) + (1 << 24);
   std::vector<uint8_t> img;
   int w = 0, h = 0;
   float k = 1.0f;
   if (!doc->AgentLook(0, x0, y0, x1, y1, params::view2d::kTipSampleMax, ++frame, img, w, h, k))
      return false;
   const int tip = BrushEngine::AddSampledTip(img, w, h);
   if (tip <= 0)
      return false;
   BrushEngine::Brush b = sBrush;
   b.sampledTip = tip;
   b.size = std::clamp((float)std::max(x1 - x0, y1 - y0), 1.0f, params::view2d::kTipSizeMax);
   b.spacing = params::view2d::kTipSpacing;
   b.angle = 0.0f;
   b.roundness = 1.0f;
   b.mode = BrushEngine::kNormal;
   sBrush = b;
   sUserPick = SaveUserPreset(b, false);
   return true;
}

void UsePattern(Scene2DNode* doc)
{
   std::vector<PatternTile>& pats = Patterns();
   sPatternPick = std::clamp(sPatternPick, 0, (int)pats.size() - 1);
   const PatternTile& t = pats[(size_t)sPatternPick];
   doc->SetPattern(t.rgba, t.w, t.h, t.key);
}

void InitBrushes()
{
   if (sBrushInit)
      return;
   sBrushInit = true;
   const auto& presets = BrushEngine::Presets();
   for (int i = 0; i < (int)presets.size(); i++)
   {
      // A full-strength round, as every paint app opens with (Photoshop: round, 100% flow). The soft airbrush's 8% flow
      // made a first stroke look like nothing happened.
      if (sBrushPreset < 0 && std::strcmp(presets[i].name, "Hard round") == 0)
         sBrushPreset = i;
      if (sEraserPreset < 0 && std::strcmp(presets[i].name, "Eraser hard") == 0)   // 100% as Photoshop's; soft half-erased
         sEraserPreset = i;
   }
   if (sBrushPreset >= 0)
      sBrush = presets[sBrushPreset].brush;
   if (sEraserPreset >= 0)
      sEraser = presets[sEraserPreset].brush;
   sEraser.mode = BrushEngine::kErase;
   if (std::getenv("INFINITE_VIEW2DTEST") == nullptr)
      LoadBrushes();
}

// stb_image is built with STBI_NO_STDIO: read the file, then decode from memory (RGBA; free with stbi_image_free).

unsigned char* LoadPngFile(const std::string& path, int* w, int* h, int* c)
{
   std::ifstream in(AppPaths::FsPath(path), std::ios::binary);
   const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
   return bytes.empty() ? nullptr : stbi_load_from_memory((const unsigned char*)bytes.data(), (int)bytes.size(), w, h, c, 4);
}

// Hands the paint engine the source document's pixels when the source lies in another document; false when that

// document or its layer is gone (the stroke is refused).

bool CloneExternal(Scene2DNode* doc, bool sampleAll)
{
   doc->SetCloneExternal({}, 0, 0);
   if (sCloneDocUid == 0 || sCloneDocUid == sDocUid)
      return true;
   GraphNode* g = FindNodeByUid(sCloneDocUid);
   Scene2DNode* src = g != nullptr ? dynamic_cast<Scene2DNode*>(g->node.get()) : nullptr;
   if (src == nullptr)
      return false;
   std::vector<int> set;
   if (sampleAll)
   {
      for (const Layer& l : src->Layers())
         if (l.parent == 0)
            set.push_back(l.id);
   }
   else if (src->FindLayer(sCloneLayer) != nullptr)
      set.push_back(sCloneLayer);
   std::vector<uint8_t> px;
   if (set.empty() || !src->RenderSet(set, 0, px))
      return false;
   doc->SetCloneExternal(px, src->Doc().w, src->Doc().h);
   return true;
}

BrushEngine::Brush& ToolBrush()
{
   if (RetouchTool(sTool))
   {
      switch (sTool)
      {
      case kClone: sRetouch.mode = BrushEngine::kClone; break;
      case kHeal: sRetouch.mode = BrushEngine::kHeal; break;
      case kBlur: sRetouch.mode = BrushEngine::kBlur; break;
      case kSharpen: sRetouch.mode = BrushEngine::kSharpen; break;
      case kDodge: sRetouch.mode = BrushEngine::kDodge; break;
      case kBurn: sRetouch.mode = BrushEngine::kBurn; break;
      case kSponge: sRetouch.mode = BrushEngine::kSpongeMode; break;
      case kMedian: sRetouch.mode = BrushEngine::kMedian; break;
      case kUndoBrush: sRetouch.mode = BrushEngine::kUndo; break;
      case kPatternStamp: sRetouch.mode = BrushEngine::kPatternStamp; break;
      case kColourReplace: sRetouch.mode = BrushEngine::kColourReplace; break;
      case kBgErase: sRetouch.mode = BrushEngine::kBgErase; break;
      case kRedEye: sRetouch.mode = BrushEngine::kRedEye; break;
      default: sRetouch.mode = BrushEngine::kInpaint; break;
      }
      return sRetouch;
   }
   if (sTool == kMixer)
      return sMixer;
   if (sTool == kSelBrush)
      return sSelBrush;
   return sTool == kEraser ? sEraser : sBrush;
}

float PenNow(Scene2DNode* doc)
{
   const Platform::PenSample s = Platform::PenNowSample(CurrentGlWindow());
   if (doc != nullptr)
      doc->SetPaintMeta(s.tiltX, s.tiltY, s.rotation, s.timestamp > 0.0 ? s.timestamp : ImGui::GetTime());
   return s.pressure < 0.0f ? 1.0f : std::max(0.02f, s.pressure);
}

int SelOpFor(const ImGuiIO& io)
{
   if (io.KeyShift && io.KeyAlt)
      return Scene2DNode::kSelIntersect;
   if (io.KeyShift)
      return Scene2DNode::kSelAdd;
   if (io.KeyAlt)
      return Scene2DNode::kSelSub;
   return sSelOp;
}

// What a paint tool paints on: 2 the quick mask, 1 the active layer's pixel

// mask, 0 a paint layer (one is made above the active layer when it is not).

// Returns the layer id, 0 when nothing can be painted.

// Applies the waiting Remove strokes as one job and one undo step named "Remove Tool"; when nothing changes (an

// empty layer, a hole the selection hides) there is no step. The active layer stays active, so each new

// "Remove Tool Edits" layer lands right above it.

void RunRemove(Scene2DNode* doc)
{
   std::vector<Scene2DNode::RemoveStroke> strokes;
   strokes.swap(sRemoveQueue);
   Layer* a = Active(doc);
   if (strokes.empty() || a == nullptr || a->kind != Kind::Paint)
      return;
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint("Remove Tool");
   if (doc->Remove(a->id, strokes, sAllLayers, sRemoveNewLayer, sRemoveAi) == 0)
   {
      RollbackUndoTo(undo0);
      return;
   }
   Touch();
}

// A mask (pixel or filter) is what the brush and the edit commands act on.

bool MaskEditing() { return sEditMask || sEditFxMask; }

bool MaskTargeted(const Layer* a)
{
   return a != nullptr && ((sEditMask && a->HasPixelMask()) || (sEditFxMask && a->HasFilterMask()));
}

int PaintTarget(Scene2DNode* doc, int& target, bool make)
{
   if (doc->quickMask)
   {
      target = 2;
      return -1;
   }
   Layer* a = Active(doc);
   if (sEditMask && a != nullptr && a->HasPixelMask())
   {
      target = 1;
      return a->id;
   }
   if (sEditFxMask && a != nullptr && a->HasFilterMask())
   {
      target = 3;
      return a->id;
   }
   target = 0;
   if (a != nullptr && a->kind == Kind::Paint)
      return a->id;
   if (!make)
      return 0;
   // Directly above the active layer, in its group; a group active: at the top inside it (tool-layer-matrix.md).
   int above = a != nullptr ? a->id : 0;
   if (a != nullptr && a->kind == Kind::Group)
   {
      const std::vector<int> kids = doc->ChildrenOf(a->id);
      above = kids.empty() ? 0 : kids.back();
      if (kids.empty())
      {
         const int gid = a->id;
         const int id = doc->AddPaintLayer(gid);
         if (Layer* n = doc->FindLayer(id))
            n->parent = gid;
         doc->Commit();
         SelectOnly(id);
         return id;
      }
   }
   const int id = doc->AddPaintLayer(above);
   SelectOnly(id);
   return id;
}

// The active layer takes no paint: hidden (Photoshop refuses too) or its pixels locked. Nothing is made, no undo step.

bool PaintRefused(Scene2DNode* doc)
{
   if (doc->quickMask)
      return false;
   const Layer* a = Active(doc);
   if (a == nullptr || (a->kind != Kind::Paint && !MaskTargeted(a)))
      return false;
   return !doc->Shown(*a) || (!MaskEditing() && (LockOf(doc, *a) & (Scene2DNode::kLockPixels | Scene2DNode::kLockAll)) != 0);
}

// The sibling just under a layer (0: it is the lowest at its level), for Merge Down.

int LayerUnder(Scene2DNode* doc, int id)
{
   const Layer* l = doc != nullptr ? doc->FindLayer(id) : nullptr;
   if (l == nullptr)
      return 0;
   int under = 0;
   for (int c : doc->ChildrenOf(l->parent))
   {
      if (c == id)
         return under;
      under = c;
   }
   return 0;
}

// Apply to Layer Below (Photoshop's Image > Adjustments on pixels): the adjustment layer's settings baked into the

// paint layer under it, inside the selection when there is one, and the adjustment layer removed; one undo step.

bool ApplyAdjustmentBelow(Scene2DNode* doc, int adjId)
{
   const Layer* a = doc != nullptr ? doc->FindLayer(adjId) : nullptr;
   const int under = LayerUnder(doc, adjId);
   const Layer* u = doc != nullptr ? doc->FindLayer(under) : nullptr;
   if (a == nullptr || a->kind != Kind::Adjust || u == nullptr || u->kind != Kind::Paint)
      return false;
   const Layer settings = *a;
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint("Apply adjustment");
   std::string err;
   if (!doc->ApplyAdjustment(under, settings, &err))
   {
      RollbackUndoTo(undo0);
      return false;
   }
   doc->RemoveLayer(adjId);
   doc->Commit();
   sSel.assign(1, under);
   Touch();
   return true;
}

// Image > Adjustments > Match Color: the paint layer's colours moved to another document's picture (null = its own

// statistics, which with no options is a no-op); one undo step, rolled back when the match is refused.

bool MatchColorFrom(Scene2DNode* doc, int layerId, Scene2DNode* src, float fade, bool neutralize)
{
   if (doc == nullptr)
      return false;
   std::vector<uint8_t> px;
   int w = 0, h = 0;
   if (src != nullptr && (!src->ReadOutput(px, w, h) || px.empty()))
      return false;
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint("Match Color");
   std::string err;
   if (!doc->MatchColor(layerId, src != nullptr ? px.data() : nullptr, (size_t)w * h, 100.0f, 100.0f, fade, neutralize, &err))
   {
      RollbackUndoTo(undo0);
      return false;
   }
   Touch();
   return true;
}

void RasterizeLayer(Scene2DNode* doc, int id)
{
   const Layer* l = doc->FindLayer(id);
   if (l == nullptr || (l->kind != Kind::Text && l->kind != Kind::Vector))
      return;
   PushUndoCheckpoint("Rasterize layer");
   if (sTextEdit == id)
      sTextEdit = 0;
   doc->RasterizeLayer(id);
   Touch();
}

// An image / node layer under a pixel tool or a pixel cut: made into pixels in place (as Affinity does), one undo step.

bool EnsurePixels(Scene2DNode* doc)
{
   const Layer* a = Active(doc);
   if (a == nullptr || a->kind != Kind::Node || a->HasSkin())
      return false;
   static int sRasterFrame = 1 << 20;
   PushUndoCheckpoint("Rasterize layer");
   const int nid = doc->RasterizeNodeLayer(a->id, ++sRasterFrame);
   if (nid == 0)
      return false;
   SelectOnly(nid);
   Touch();
   return true;
}

// A preset's look, painted once: one S stroke on a small clear surface, shown beside its name in the

// preset list (Photoshop's and Procreate's stroke thumbnails). Materials keep their colour; the rest paint in

// the text colour so they read on the menu.

unsigned BrushThumb(int i)
{
   constexpr int kW = tok::view2d_w, kH = tok::view2d_brush_thumb_h;
   static std::map<int, GLUtil::Fbo> thumbs;
   const auto& presets = BrushEngine::Presets();
   if (i < 0 || i >= (int)presets.size())
      return 0;
   auto it = thumbs.find(i);
   if (it != thumbs.end())
      return it->second.tex;
   GLUtil::Fbo& f = thumbs[i];
   if (!GLUtil::EnsureFbo(f, kW, kH, GL_RGBA8, "BrushThumb"))
      return 0;
   GLint prevFbo = 0, vp[4];
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glGetIntegerv(GL_VIEWPORT, vp);
   glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
   glViewport(0, 0, kW, kH);
   glClearColor(0, 0, 0, 0);
   glClear(GL_COLOR_BUFFER_BIT);
   glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
   glViewport(vp[0], vp[1], vp[2], vp[3]);
   BrushEngine::Brush b = presets[i].brush;
   if (BrushEngine::DirectMode(b.mode) || BrushEngine::RetouchMode(b.mode) || b.mode == BrushEngine::kErase || b.mode == BrushEngine::kClearMode)
      return f.tex;   // these move or remove what is there: nothing to show on a clear surface
   if (presets[i].group == nullptr || std::strcmp(presets[i].group, "Material") != 0)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      b.color[0] = t.x;
      b.color[1] = t.y;
      b.color[2] = t.z;
   }
   b.size = std::clamp(b.size, tok::view2d_brush_thumb_lo, (float)kH * tok::view2d_brush_thumb_ratio);
   b.stabiliser = 0;
   b.smoothing = 0.0f;
   b.colorTex = b.tipTex = b.grainTex = 0;
   BrushEngine::Stroke st;
   const float pad = b.size * 0.5f + tok::space_0_5;
   auto at = [&](float u, float& x, float& y) {
      x = pad + u * ((float)kW - tok::view2d_brush_thumb_scale * pad);
      y = (float)kH * 0.5f + std::sin(u * tok::view2d_sin_t) * ((float)kH * 0.5f - pad);
   };
   float x = 0, y = 0;
   at(0.0f, x, y);
   st.Begin(f, b, x, y, 0.3f);   // ui-audit-ok: model (preview stroke pen pressure (model value))
   for (int k = 1; k <= 48; k++)
   {
      const float u = (float)k / 48.0f;
      at(u, x, y);
      st.MoveTo(x, y, 0.3f + 0.7f * std::sin(u * 3.14159265f));
   }
   int dirty[4];
   st.End(f, dirty);
   return f.tex;
}

// After a pixel tool met a text or vector layer: one chip at the top of the canvas, gone after a few seconds.

void DrawRasterAsk(Scene2DNode* doc)
{
   if (sRasterAsk == 0)
      return;
   const Layer* l = doc->FindLayer(sRasterAsk);
   if (l == nullptr || (l->kind != Kind::Text && l->kind != Kind::Vector) || ImGui::GetTime() - sRasterAskAt > tok::motion_s_ask_hold)
   {
      sRasterAsk = 0;
      return;
   }
   const ImVec2 keep = ImGui::GetCursorScreenPos();
   ImGui::SetCursorScreenPos(ImVec2(sViewMn.x + tok::space_3, sViewMn.y + tok::space_3));
   const bool hit = TextChip(L("Rasterize?##v2drasterask"), true, T("Turn this layer into pixels so the tool can work on it"));
   sRasterAskMn = ImGui::GetItemRectMin();
   sRasterAskMx = ImGui::GetItemRectMax();
   if (hit)
   {
      RasterizeLayer(doc, sRasterAsk);
      sRasterAsk = 0;
   }
   ImGui::SetCursorScreenPos(keep);
}

// Shift+F5: what to fill with and how strongly; one click on a row fills (the selection, else the layer).

void DrawFillDialog(Scene2DNode* doc)
{
   if (sFillAsk)
   {
      sFillAsk = false;
      ImGui::SetNextWindowPos(ImGui::GetMousePos(), ImGuiCond_Appearing);
      ImGui::OpenPopup("##v2dfilldlg");
   }
   if (!MenuParts::BeginPopup("##v2dfilldlg"))
      return;
   float pct = sFillOpacity * tok::view2d_pct_ratio;
   ImGui::SetNextItemWidth(tok::view2d_field_w);
   if (FieldWell::Slider("##v2dfillop", &pct, params::view2d::pct_lo, params::view2d::pct_hi, "%.0f%%"))
      sFillOpacity = std::clamp(pct / tok::view2d_fill_dialog_ratio, tok::view2d_fill_opacity_lo, 1.0f);
   static const char* kWith[5] = { "Foreground", "Background", "Black", "White", "50% Grey" };
   for (int i = 0; i < 5; i++)
      if (MenuParts::Item(T(kWith[i])))
      {
         sFillWith = i;
         ClearOrFill(doc, i + 1, sFillOpacity);
      }
   const Layer* fa = Active(doc);
   if (MenuParts::Item(T("History"), nullptr, false, fa != nullptr && fa->kind == Kind::Paint))
      FillFromHistory(doc, sFillOpacity);
   MenuParts::EndPopup();
}

// Fill > History: the active paint layer, inside the selection, goes back to the History source.

bool FillFromHistory(Scene2DNode* doc, float opacity)
{
   const Layer* a = Active(doc);
   if (a == nullptr || a->kind != Kind::Paint || doc->quickMask || PaintRefused(doc))
      return false;
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint("Fill from History");
   const bool ok = doc->FillFromHistory(a->id, opacity);
   if (!ok)
      RollbackUndoTo(undo0);
   Touch();
   return ok;
}

uint64_t UidOf(const Scene2DNode* doc)
{
   for (const GraphNode& gn : gNodes)
      if (gn.node.get() == doc)
         return gn.uid;
   return 0;
}

// The eye of one layer, as a step or not as History Options say. label: the step's name when it is one.

void SetLayerVisible(Scene2DNode* doc, Layer* l, bool on, const char* label)
{
   if (l == nullptr || l->visible == on)
      return;
   const uint64_t uid = UidOf(doc);
   if (gHistoryOptions.visibilityUndoable)
   {
      if (label != nullptr)
         PushUndoCheckpoint(label);
      sUnrecordedVis[uid].erase(l->id);
   }
   else
   {
      sUnrecordedVis[uid][l->id] = on;
      gPatchDirty = true;   // the document changed, History did not
   }
   l->visible = on;
   doc->Commit();
}

// The name a document's first snapshot takes: its patch file, as Photoshop names it after the file.

std::string DocName()
{
   return gPatchPath.empty() ? std::string(T("Untitled")) : std::filesystem::path(gPatchPath).stem().string();
}

// History Options > Automatically Create First Snapshot: once, when the document is first shown.

void EnsureFirstSnapshot(Scene2DNode* doc)
{
   if (doc == nullptr || doc->FirstSnapshotDone())
      return;
   doc->MarkFirstSnapshotDone();
   if (gHistoryOptions.firstSnapshot)
      doc->SetHistorySource(doc->AddSnapshot(DocName()));   // the History Brush starts from the opened document
}

// Go To a snapshot: one undoable step, none when the document already is the snapshot.

bool GoToSnapshot(Scene2DNode* doc, int i)
{
   if (i < 0 || i >= (int)doc->Snapshots().size())
      return false;
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint("Go to snapshot");
   const std::string was = doc->DocText();
   const bool ok = doc->RestoreSnapshot(i);
   if (!ok || doc->DocText() == was)
      RollbackUndoTo(undo0);
   else
      sUnrecordedVis.erase(UidOf(doc));   // the snapshot's own eyes now; Undo brings the hidden ones back
   Touch();
   return ok;
}

// New Snapshot: straight away, or through the name dialog. True when it was added at once.

bool BeginNewSnapshot(Scene2DNode* doc, bool alt)
{
   if (gHistoryOptions.newSnapshotDialog != alt)   // Alt flips it, as Photoshop's Alt-click on the button does
   {
      sSnapName = std::string(T("Snapshot")) + " " + std::to_string(doc->Snapshots().size() + 1);
      sSnapNameOpen = true;
      return false;
   }
   doc->AddSnapshot("");
   return true;
}

// History snapshots (Photoshop's History panel top): the document at a moment, for this session.

void SnapshotsMenu(Scene2DNode* doc)
{
   if (!MenuParts::SubMenu(T("Snapshots")))
      return;
   if (MenuParts::Item(T("New Snapshot")))
      BeginNewSnapshot(doc, !MenuParts::Agent().on && ImGui::GetIO().KeyAlt);
   static int sSnapFrame = 1 << 30;
   if (MenuParts::Item(T("New Snapshot of Merged Layers")))
      doc->AddSnapshotFrom("", Scene2DNode::SnapFrom::Merged, 0, ++sSnapFrame);
   const Layer* sa = Active(doc);
   if (MenuParts::Item(T("New Snapshot of Current Layer"), nullptr, false, sa != nullptr))
      doc->AddSnapshotFrom("", Scene2DNode::SnapFrom::Layer, sa->id, ++sSnapFrame);
   const auto& snaps = doc->Snapshots();
   if (!snaps.empty())
      MenuParts::Separator();
   int go = -1, src = -2, del = -1;
   for (int i = 0; i < (int)snaps.size(); i++)
   {
      MenuParts::PushID(i);
      if (MenuParts::SubMenu(snaps[(size_t)i].name.c_str()))
      {
         if (MenuParts::Item(T("Go To")))
            go = i;
         if (MenuParts::Item(T("History Source"), nullptr, doc->HistorySource() == i))
            src = doc->HistorySource() == i ? -1 : i;
         if (MenuParts::Item(T("Delete")))
            del = i;
         MenuParts::EndMenu();
      }
      MenuParts::PopID();
   }
   MenuParts::EndMenu();
   if (go >= 0)
      GoToSnapshot(doc, go);
   if (src >= -1)
      doc->SetHistorySource(src);
   if (del >= 0)
      doc->DeleteSnapshot(del);
}

// A layer style dropped on a layer row: one history step when it moves or copies, none when it is refused.

bool TransferFx(Scene2DNode* doc, int from, int to, int effect, bool copy)
{
   if (!doc->CanTransferEffects(from, to, effect, copy))
      return false;
   PushUndoCheckpoint(copy ? "Copy layer style" : "Move layer style");
   doc->TransferEffects(from, to, effect, copy);
   Touch();
   return true;
}

int GroupFromLayers(Scene2DNode* doc, const Scene2DNode::GroupOptions& o)
{
   if (sSel.empty() || !doc->CanGroup(sSel))
      return 0;   // past the nesting cap: refused with no history step
   PushUndoCheckpoint("Group from Layers");
   const int g = doc->GroupLayersWith(sSel, o);
   if (g != 0)
      SelectOnly(g);
   Touch();
   return g;
}

void GroupOptionsDialog(Scene2DNode* doc)
{
   if (sGroupAsk)
   {
      ImGui::OpenPopup("##v2dgroupopts");
      sGroupAsk = false;
   }
   if (!MenuParts::BeginPopup("##v2dgroupopts"))
      return;
   static char sBuf[sizeof sRenameBuf] = {};
   if (ImGui::IsWindowAppearing())
   {
      std::snprintf(sBuf, sizeof sBuf, "%s", sGroupOpts.name.c_str());
      UiInteract::FocusHere();
   }
   ImGui::TextUnformatted(T("Group from Layers"));
   const bool enter = FieldWell::InputText("##v2dgroupname", sBuf, sizeof sBuf, ImGuiInputTextFlags_EnterReturnsTrue);
   ComboRow(T("Color"), &sGroupOpts.label, { T("None"), T("Red"), T("Orange"), T("Yellow"), T("Green"), T("Blue"), T("Violet"), T("Grey") });
   int mode = sGroupOpts.blend == Scene2DNode::kPassThrough ? 0 : 1;
   if (ComboRow(T("Mode"), &mode, { T("Pass Through"), T("Normal") }))
      sGroupOpts.blend = mode == 0 ? Scene2DNode::kPassThrough : 0;
   float pct = sGroupOpts.opacity * tok::view2d_pct_ratio;
   ImGui::SetNextItemWidth(tok::view2d_field_w);
   if (FieldWell::Slider("##v2dgroupop", &pct, params::view2d::pct_lo, params::view2d::pct_hi, "%.0f%%"))
      sGroupOpts.opacity = std::clamp(pct / tok::view2d_pct_ratio, 0.0f, 1.0f);
   const bool ok = ActionButton::Draw(T("OK"), ImVec2(0.0f, 0.0f), ActionButton::Kind::Plain);
   if ((ok || enter) && doc != nullptr)
   {
      sGroupOpts.name = sBuf;
      GroupFromLayers(doc, sGroupOpts);
      ImGui::CloseCurrentPopup();
   }
   MenuParts::EndPopup();
}

void SnapshotNameDialog(Scene2DNode* doc)
{
   if (sSnapNameOpen)
   {
      ImGui::OpenPopup("##v2dsnapname");
      sSnapNameOpen = false;
   }
   if (!MenuParts::BeginPopup("##v2dsnapname"))
      return;
   static char sBuf[sizeof sRenameBuf] = {};
   if (ImGui::IsWindowAppearing())
   {
      std::snprintf(sBuf, sizeof sBuf, "%s", sSnapName.c_str());
      UiInteract::FocusHere();
   }
   ImGui::TextUnformatted(T("New Snapshot"));
   const bool enter = FieldWell::InputText("##v2dsnapnamefield", sBuf, sizeof sBuf, ImGuiInputTextFlags_EnterReturnsTrue);
   MenuParts::Check(T("Replace existing"), &sSnapReplace);
   const bool ok = ActionButton::Draw(T("Save"), ImVec2(0.0f, 0.0f), ActionButton::Kind::Plain);
   if ((ok || enter) && doc != nullptr)
   {
      doc->AddSnapshot(sBuf, sSnapReplace);
      ImGui::CloseCurrentPopup();
   }
   MenuParts::EndPopup();
}

// Selections kept with the document under a name.

void SelectionMenu(Scene2DNode* doc)
{
   if (!MenuParts::SubMenu(T("Selection")))
      return;
   if (MenuParts::Item(T("Reselect"), nullptr, false, !doc->HasSelection()))
   {
      SelStep("Reselect");
      doc->Reselect();
   }
   if (MenuParts::Item(T("Transform Selection..."), nullptr, false, doc->HasSelection())) OpenTransformSelection();
   if (MenuParts::Item(T("Edit in Quick Mask Mode"), Keymap::Text(Keymap::Act::V2QuickMask), doc->quickMask)) ToggleQuickMask(doc);
   if (MenuParts::Item(T("Deselect Layers"), nullptr, false, !sSel.empty())) sSel.clear();
   if (MenuParts::Item(T("Find Layers"), nullptr, sLayerFindOn))
   {
      sLayerFindOn = !sLayerFindOn;
      sLayerFind[0] = 0;
      sTab = 0;
      sSideOpen = true;
   }
   if (MenuParts::Item(T("Isolate Layers"), nullptr, !sIsolated.empty(), !sSel.empty() || !sIsolated.empty()))
   {
      sIsolated = sIsolated.empty() ? sSel : std::vector<int>();
      sTab = 0;
      sSideOpen = true;
   }
   MenuParts::Separator();
   if (MenuParts::Item(T("Save Selection"), nullptr, false, doc->HasSelection()))
   {
      const std::vector<std::string> have = doc->SavedSelections();
      std::string name;
      for (int n = 1; name.empty(); n++)
      {
         const std::string c = std::string(T("Selection")) + " " + std::to_string(n);
         if (std::find(have.begin(), have.end(), c) == have.end())
            name = c;
      }
      PushUndoCheckpoint("Save selection");
      doc->SaveSelection(name);
      Touch();
   }
   for (const std::string& name : doc->SavedSelections())
      if (MenuParts::SubMenu(name.c_str()))
      {
         static const char* kHow[4] = { "Load", "Add", "Subtract", "Intersect" };
         for (int op = 0; op < 4; op++)
            if (MenuParts::Item(T(kHow[op])))
            {
               SelStep("Load selection");
               doc->LoadSelection(name, op);
            }
         if (MenuParts::Item(T("Delete")))
         {
            PushUndoCheckpoint("Delete saved selection");
            doc->DeleteSavedSelection(name);
            Touch();
         }
         MenuParts::EndMenu();
      }
   MenuParts::EndMenu();
}

// Paths kept with the document (Photoshop's Paths panel): the Work Path from the selection or a vector layer,

// saved under a name, turned back into a selection, filled or stroked on a paint layer, or made a shape layer.

std::string FreePathName(Scene2DNode* doc)
{
   for (int n = 1;; n++)
   {
      const std::string c = std::string(T("Path")) + " " + std::to_string(n);
      if (doc->FindPath(c) == nullptr)
         return c;
   }
}

void PathsMenu(Scene2DNode* doc)
{
   if (!MenuParts::SubMenu(T("Paths")))
      return;
   Layer* a = Active(doc);
   if (MenuParts::Item(T("Make Work Path"), nullptr, false, doc->HasSelection()))
   {
      PushUndoCheckpoint("Make work path");
      doc->MakeWorkPathFromSelection();
      Touch();
   }
   if (MenuParts::Item(T("Work Path from Layer"), nullptr, false, a != nullptr && a->kind == Kind::Vector))
   {
      PushUndoCheckpoint("Make work path");
      doc->MakeWorkPathFromLayer(a->id);
      Touch();
   }
   if (MenuParts::Item(T("Type in Shape"), nullptr, false, a != nullptr && a->kind == Kind::Vector))
   {
      PushUndoCheckpoint("Type on path");
      int err = 0;
      const int tid = doc->AddTypeInShape(a->id, T("Type in a shape"), a->id, &err);
      if (tid > 0)
         SelectOnly(tid);
      Touch();
   }
   if (MenuParts::Item(T("Work Path from Text"), nullptr, false, a != nullptr && a->kind == Kind::Text))
   {
      PushUndoCheckpoint("Make work path");
      doc->MakeWorkPathFromText(a->id);
      Touch();
   }
   std::vector<std::string> names;
   for (const Scene2DNode::DocPath& p : doc->Paths())
      names.push_back(p.name);
   if (!names.empty())
      MenuParts::Separator();
   const bool paint = a != nullptr && a->kind == Kind::Paint;
   for (const std::string& name : names)
   {
      const bool work = name == Scene2DNode::kWorkPath;
      const bool clip = doc->ClippingPath() == name;
      if (!MenuParts::SubMenu(name.c_str()))
         continue;
      static const char* kHow[4] = { "Make Selection", "Add to Selection", "Subtract from Selection", "Intersect with Selection" };
      for (int op = 0; op < 4; op++)
         if (MenuParts::Item(T(kHow[op])))
         {
            SelStep("Make selection");
            doc->PathToSelection(name, op, 0.0f, true);
         }
      MenuParts::Separator();
      if (MenuParts::Item(T("Fill Path"), nullptr, false, paint))
      {
         PushUndoCheckpoint("Fill path");
         doc->FillPath(name, a->id, sFg, sFillOpacity, 0.0f);
         Touch();
      }
      for (int sim = 0; sim < 2; sim++)
         if (MenuParts::Item(T(sim ? "Stroke Path (Simulate Pressure)" : "Stroke Path"), nullptr, false, paint && !doc->Painting()))
         {
            BrushEngine::Brush b = ToolBrush();
            std::copy(sFg, sFg + 3, b.color);
            PushUndoCheckpoint("Stroke path");
            doc->StrokePath(name, a->id, b, sim != 0);
            Touch();
         }
      for (int inside = 0; inside < 2; inside++)
         if (MenuParts::Item(T(inside ? "Type in Path" : "Type on Path")))
         {
            PushUndoCheckpoint("Type on path");
            int err = 0;
            const int tid = doc->AddTypeOnPath(name, T("Type on a path"), inside != 0, a != nullptr ? a->id : 0, &err);
            if (tid > 0)
               SelectOnly(tid);
            Touch();
         }
      if (a != nullptr && a->kind == Kind::Text &&
          MenuParts::Item(T("Attach Text"), nullptr, false, doc->FindPath(name) != nullptr))
      {
         PushUndoCheckpoint("Type on path");
         doc->AttachTextToPath(a->id, name, false);
         Touch();
      }
      if (MenuParts::Item(T("Convert to Shape")))
      {
         const float col[4] = { sFg[0], sFg[1], sFg[2], 1.0f };
         PushUndoCheckpoint("Convert path to shape");
         const int vid = doc->PathToShapeLayer(name, a != nullptr ? a->id : 0, col);
         if (vid > 0)
            SelectOnly(vid);
         Touch();
      }
      MenuParts::Separator();
      if (work && MenuParts::Item(T("Save Path")))
      {
         PushUndoCheckpoint("Save path");
         doc->RenamePath(name, FreePathName(doc));
         Touch();
      }
      if (!work && MenuParts::Item(T("Clipping Path"), nullptr, clip))
      {
         PushUndoCheckpoint("Clipping path");
         doc->SetClippingPath(clip ? std::string() : name);
         Touch();
      }
      if (MenuParts::Item(T("Delete Path")))
      {
         PushUndoCheckpoint("Delete path");
         doc->DeletePath(name);
         Touch();
      }
      MenuParts::EndMenu();
   }
   MenuParts::EndMenu();
}

// A live layer's pixels as a new paint layer right above it, the original hidden and kept (Adobe: rasterise a duplicate).

int RasterCopy(Scene2DNode* doc, int id)
{
   const Layer* l = doc->FindLayer(id);
   if (l == nullptr)
      return 0;
   const Kind kind = l->kind;
   const std::string name = l->name;
   const int dup = doc->Duplicate(id);
   int nid = 0;
   if (dup > 0 && kind == Kind::Node)
   {
      static int sCopyFrame = 1 << 23;
      nid = doc->RasterizeNodeLayer(dup, ++sCopyFrame);
      if (nid == 0)
         doc->RemoveLayer(dup);
   }
   else if (dup > 0)
   {
      nid = doc->RasterizeLayer(dup) ? dup : 0;
      if (nid == 0)
         doc->RemoveLayer(dup);
   }
   if (nid == 0)
      return 0;
   if (Layer* o = doc->FindLayer(id))
      o->visible = false;
   if (Layer* n = doc->FindLayer(nid))
   {
      n->lock = 0;
      n->name = (name.empty() ? std::string(T("Layer")) : name) + " " + T("pixels");
   }
   doc->Commit();
   SelectOnly(nid);
   Touch();
   return nid;
}

// A pixel tool on a live layer works on a pixel copy above it (the original hidden, kept).

void LivePixelCopy(Scene2DNode* doc)
{
   const Layer* a = Active(doc);
   if (a != nullptr && (a->kind == Kind::Text || a->kind == Kind::Vector || (a->kind == Kind::Node && !a->HasSkin())))
   {
      PushUndoCheckpoint("Rasterise a copy");
      RasterCopy(doc, a->id);
   }
}

// The Eraser on a layer with locked transparency cannot take alpha away: it paints the background colour

// (Photoshop; PhotoCraft erase_locked). The Background Eraser still erases.

BrushEngine::Brush EraseLocked(Scene2DNode* doc, int id, int target, BrushEngine::Brush b)
{
   // Every layer stroke passes here first: the History Brush's Art style applies to its strokes only.
   Scene2DNode::ArtOptions art = sArt;
   art.on = sArt.on && sTool == kUndoBrush;
   doc->SetArtHistory(art);
   const Layer* l = doc->FindLayer(id);
   if (target == 0 && sTool == kEraser && sEraseHistory && b.mode == BrushEngine::kErase && l != nullptr && l->kind == Kind::Paint)
   {
      b.mode = BrushEngine::kUndo;
      return b;
   }
   if (target == 0 && sTool == kEraser && b.mode == BrushEngine::kErase && l != nullptr &&
       (b.lockAlpha || (LockOf(doc, *l) & Scene2DNode::kLockAlpha) != 0))
   {
      b.mode = BrushEngine::kNormal;
      std::copy(sBg, sBg + 3, b.color);
   }
   return b;
}

// Patch release. Destination mode: the selection goes with the patch (PhotoCraft #12119); Source mode keeps it.

bool PatchApply(Scene2DNode* doc, int id, float dx, float dy)
{
   if (!doc->PatchSelection(id, dx, dy, sPatchSrc, sPatchClear))
      return false;
   if (sPatchSrc)
      doc->ShiftSelection(dx, dy);
   return true;
}

Scene2DNode::CamParams CamParamsNow(float dx, float dy)
{
   Scene2DNode::CamParams p;
   p.dx = dx;
   p.dy = dy;
   p.extend = sCamExtend;
   p.structure = (int)std::lround(std::clamp(sCamStructure, params::view2d::cam_structure_lo, params::view2d::cam_structure_hi));
   p.color = (int)std::lround(std::clamp(sCamColor, params::view2d::cam_color_lo, params::view2d::cam_color_hi));
   p.sampleAll = sCamAll;
   return p;
}

// A content-aware move (or the Patch tool's content-aware mend) on the layer or mask being painted, one undo step

// with the selection; refused with the reason as a notice and no step.

bool CamApply(Scene2DNode* doc, Scene2DNode::CamParams p)
{
   int target = 0;
   const int id = PaintTarget(doc, target, false);
   std::string err = "Content-aware move works on a pixel layer or a mask";
   if (id > 0 && target != 2)
   {
      p.target = target;
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint(p.patch ? "Patch selection" : p.extend ? "Content-Aware Extend" : "Content-Aware Move");
      if (doc->ContentAwareMove(id, p, &err))
      {
         Touch();
         return true;
      }
      RollbackUndoTo(undo0);
   }
   Notices::Post(Notices::Level::Warning, "view2d.camove", T("Can't move the selection"), T(err.c_str()));
   return false;
}

void CamDropPreview()
{
   if (sCam.tex != 0)
      glDeleteTextures(1, &sCam.tex);
   sCam = CamPending();
}

// The held drop let go: applied (ok) or dropped.

void CamEnd(bool ok)
{
   Scene2DNode* doc = sCam.doc;
   const Scene2DNode::CamParams p = sCam.p;
   CamDropPreview();
   if (ok && doc != nullptr)
      CamApply(doc, p);
}

// The held drop's preview: a coarse solve as soon as the settings change, the exact one once they rest.

void CamPreviewTick(Scene2DNode* doc)
{
   if (sCam.doc != doc)
      return;
   const Scene2DNode::CamParams& p = sCam.p;
   const Scene2DNode::CamParams& o = sCam.shown;
   const double now = ImGui::GetTime();
   const bool changed = !sCam.haveShown || p.dx != o.dx || p.dy != o.dy || p.extend != o.extend || p.structure != o.structure ||
                        p.color != o.color || p.scaleX != o.scaleX || p.scaleY != o.scaleY || p.rotate != o.rotate;
   if (changed)
   {
      sCam.shown = p;
      sCam.haveShown = true;
      sCam.changedAt = now;
      sCam.exact = false;
   }
   else if (sCam.exact || now - sCam.changedAt < tok::motion_s_history_step)
      return;
   int target = 0;
   const int id = PaintTarget(doc, target, false);
   if (id <= 0 || target == 2)
      return;
   Scene2DNode::CamParams q = p;
   q.target = target;
   std::vector<uint8_t> rgba;
   int w = 0, h = 0;
   float r[4];
   if (!doc->ContentAwarePreview(id, q, changed ? params::view2d::cam_preview_px : 0, rgba, w, h, r))
   {
      if (sCam.tex != 0)
         glDeleteTextures(1, &sCam.tex);
      sCam.tex = 0;
      sCam.exact = true;
      return;
   }
   sCam.exact = !changed;
   if (sCam.tex == 0)
      glGenTextures(1, &sCam.tex);
   glBindTexture(GL_TEXTURE_2D, sCam.tex);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
   glBindTexture(GL_TEXTURE_2D, 0);
   sCam.tw = w;
   sCam.th = h;
   std::copy(r, r + 4, sCam.r);
}

void BeginStroke(Scene2DNode* doc, ImVec2 at, bool line)
{
   // Healing with no Alt-click source yet mends from around the stroke (spot healing); the clone stamp still
   // needs its source.
   const bool spotHeal = sTool == kHeal && !sHaveCloneSrc;
   const bool cloning = (sTool == kClone || sTool == kHeal) && !spotHeal;
   if (sTool == kClone && !sHaveCloneSrc)
   {
      sCloneAsk = ImGui::GetTime();
      return;   // Alt-click sets the source first
   }
   // A 3D object under the brush takes the paint on its surface (by UV) instead of a flat layer.
   if (Layer* a = Active(doc); a != nullptr && sSurfacePaint && !MaskEditing() && (sTool == kBrush || sTool == kEraser) &&
                               doc->CanSurfacePaint(a->id))
   {
      Scene2DNode::SurfacePoint sp;
      if (doc->SurfaceAt(a->id, at.x, at.y, sp))
      {
         PushUndoCheckpoint(sTool == kEraser ? "Erase surface" : "Paint surface");
         BrushEngine::Brush b = ToolBrush();
         std::copy(sFg, sFg + 3, b.color);
         if (doc->BeginSurfacePaint(a->id, b, at.x, at.y, PenNow(), 512 << sSkinSide))
         {
            sOp = Op();
            sOp.kind = 7;
            sOp.docStart = at;
            sSurfaceStroke = true;
            return;
         }
      }
   }
   if (sTool == kInpaint && !doc->quickMask && !MaskEditing())
   {
      // Remove: the stroke is kept as points; the fill runs on release (or on Apply when strokes wait).
      Scene2DNode::RemoveStroke st;
      st.size = ToolBrush().size;
      st.Add(at.x, at.y);
      sRemoveQueue.push_back(st);
      sOp = Op();
      sOp.kind = 30;
      sOp.docStart = at;
      return;
   }
   if (sTool == kSelBrush && sSelBrushEdges && !doc->quickMask)
   {
      // Quick Select: each dab is the brush disc grown to the edges round it (Alt takes away).
      Layer* al = Active(doc);
      SelStep("Quick Selection");
      if (!doc->QuickSelectBegin(sAllLayers, al != nullptr ? al->id : 0))
         return;
      doc->QuickSelectDab(at.x, at.y, sSelBrush.size * 0.5f, ImGui::GetIO().KeyAlt != sSelBrushSub);
      sQuickLast = at;
      sOp = Op();
      sOp.kind = 29;
      sOp.docStart = at;
      Touch();
      return;
   }
   if (sTool == kSelBrush)
   {
      // The selection brush paints the selection itself: white adds, Alt takes away.
      SelStep("Selection brush");
      BrushEngine::Brush b = sSelBrush;
      b.mode = ImGui::GetIO().KeyAlt != sSelBrushSub ? BrushEngine::kErase : BrushEngine::kNormal;
      b.color[0] = b.color[1] = b.color[2] = 1.0f;
      if (!sSelBrushSoft)
         b.hardness = 1.0f;
      if (!doc->BeginPaint(-1, 2, b, at.x, at.y, PenNow(doc)))
         return;
      sOp = Op();
      sOp.kind = 7;
      sOp.docStart = at;
      return;
   }
   if (PaintRefused(doc))
      return;
   const bool painter = sTool == kBrush || sTool == kMixer;
   // The eraser and the retouch tools need pixels. On a text, vector or other layer nothing is made and no
   // undo step is left; the canvas offers to rasterize instead.
   // On a live layer (node, text, vector) nothing is flattened (tool-layer-matrix.md): the eraser hides through the
   // layer's mask, the clone stamp paints a new layer above from the layers below, and the tools that rework pixels
   // get a rasterised copy above with the original hidden.
   bool cloneAbove = false;
   if (!painter && !doc->quickMask)
   {
      Layer* a = Active(doc);
      if (a != nullptr && a->kind == Kind::Group && !MaskEditing())
      {
         std::vector<int> targets;
         for (const Layer& l : doc->Layers())
            if (l.kind == Kind::Paint && doc->IsInside(l.id, a->id) && doc->Shown(l) &&
                (LockOf(doc, l) & (Scene2DNode::kLockPixels | Scene2DNode::kLockAll)) == 0)
               targets.push_back(l.id);
         if (targets.empty())
         {
            sGroupPickAsk = ImGui::GetTime();
            return;
         }
         PushUndoCheckpoint(sTool == kEraser ? "Erase" : "Retouch");
         BrushEngine::Brush b = ToolBrush();
         if (spotHeal)
            b.mode = BrushEngine::kInpaint;
         if (sTool == kColourReplace || sTool == kBgErase)
         {
            float k[3] = { 0, 0, 0 };
            if (doc->Pick(at.x, at.y, k, 1, sAllLayers ? 0 : targets[0]))
               std::copy(k, k + 3, b.key);
         }
         if (cloning)
         {
            if (!sCloneOffsetSet || !sCloneAligned)
            {
               sCloneOffset = ImVec2(sCloneSrc.x - at.x, sCloneSrc.y - at.y);
               sCloneAnchor = at;
               sCloneOffsetSet = true;
            }
            b.sourceOffset[0] = sCloneOffset.x;
            b.sourceOffset[1] = sCloneOffset.y;
            b.sourceAnchor[0] = sCloneAnchor.x;
            b.sourceAnchor[1] = sCloneAnchor.y;
            b.sampleAll = sCloneAll;
            if (!CloneExternal(doc, b.sampleAll))
               return;
         }
         const ImVec2 from = line && sHaveLast ? sLastPaint : at;
         const float pen = PenNow(doc);
         if (!doc->BeginPaint(targets[0], 0, EraseLocked(doc, targets[0], 0, b), from.x, from.y, pen))
         {
            if (!doc->HistoryRefusal().empty())
               Notices::Post(Notices::Level::Warning, "view2d.history", T("Can't paint from History"), doc->HistoryRefusal().c_str());
            return;
         }
         sOp = Op();
         sOp.kind = 7;
         sOp.docStart = at;
         sGroupStrokeIds.assign(targets.begin() + 1, targets.end());
         sGroupStrokePts.clear();
         if (!sGroupStrokeIds.empty())
         {
            sGroupStrokeBrush = b;
            sGroupStrokePts.push_back({ from.x, from.y, pen });
            if (line && sHaveLast)
               sGroupStrokePts.push_back({ at.x, at.y, pen });
         }
         if (line && sHaveLast)
            doc->PaintTo(at.x, at.y, pen);
         return;
      }
      const bool live = a != nullptr && (a->kind == Kind::Node || a->kind == Kind::Text || a->kind == Kind::Vector) &&
                        !(a->kind == Kind::Node && a->HasSkin());
      if (live && !MaskEditing() && sTool == kEraser)
      {
         PushUndoCheckpoint("Erase");
         if (!a->HasPixelMask())
            doc->AddPixelMask(a->id);
         BrushEngine::Brush b = ToolBrush();
         b.mode = BrushEngine::kNormal;
         b.color[0] = b.color[1] = b.color[2] = 0.0f;
         if (!doc->BeginPaint(a->id, 1, b, at.x, at.y, PenNow(doc)))
            return;
         sOp = Op();
         sOp.kind = 7;
         sOp.docStart = at;
         return;
      }
      if (live && !MaskEditing() && sTool == kClone)
         cloneAbove = true;
      else if (live && !MaskEditing())
      {
         PushUndoCheckpoint("Rasterise a copy");
         RasterCopy(doc, a->id);
      }
      a = Active(doc);
      if (!cloneAbove && (a == nullptr || (a->kind != Kind::Paint && !MaskTargeted(a))))
         return;
   }
   PushUndoCheckpoint(sTool == kEraser ? "Erase" : RetouchTool(sTool) ? "Retouch" : "Paint");
   int target = 0;
   const int id = PaintTarget(doc, target, painter || cloneAbove);
   if (id == 0)
      return;
   BrushEngine::Brush b = ToolBrush();
   if (spotHeal)
      b.mode = BrushEngine::kInpaint;
   if (sTool == kColourReplace || sTool == kBgErase)
   {
      // The colour under the first dab is the one replaced (or erased).
      float k[3] = { 0, 0, 0 };
      if (doc->Pick(at.x, at.y, k, 1, sAllLayers ? 0 : id))
         std::copy(k, k + 3, b.key);
   }
   if (target == 0 && sTool == kBrush)
      if (Layer* L = doc->FindLayer(id))
      {
         const bool empty = std::all_of(L->tiles.begin(), L->tiles.end(), [](const std::string& k) { return k == "-"; });
         // A relief preset makes its layer a relief (a new one above when this one already holds flat paint).
         if (b.relief >= 0 && !L->relief)
         {
            if (!empty)
            {
               const int nid = doc->AddPaintLayer(id);
               SelectOnly(nid);
               L = doc->FindLayer(nid);
            }
            L->relief = true;
            L->reliefMat = b.relief;
            if (L->name.empty())
               L->name = T("Relief");
            doc->Commit();
            Touch();
         }
         // Marbling floats on a bath: an empty layer fills with the background colour first.
         if (BrushEngine::MarbleMode(b.mode) && empty)
         {
            doc->Bucket(L->id, at.x, at.y, sBg, 1.0f, 255, false, false);
            if (L->name.empty())
               L->name = T("Marbling");
         }
         if (L->id != id)
         {
            const int nid = L->id;
            std::copy(sFg, sFg + 3, b.color);
            if (sBrushHue != 0.0f)
               HueTurn(b.color, sBrushHue);
            const ImVec2 from = line && sHaveLast ? sLastPaint : at;
            if (!doc->BeginPaint(nid, 0, b, from.x, from.y, PenNow(doc)))
               return;
            sOp = Op();
            sOp.kind = 7;
            sOp.docStart = at;
            return;
         }
      }
   if (cloning)
   {
      // Aligned: the first stroke after Alt-click fixes the offset; later strokes keep it.
      if (!sCloneOffsetSet || !sCloneAligned)
      {
         sCloneOffset = ImVec2(sCloneSrc.x - at.x, sCloneSrc.y - at.y);
         sCloneAnchor = at;
         sCloneOffsetSet = true;
      }
      b.sourceOffset[0] = sCloneOffset.x;
      b.sourceOffset[1] = sCloneOffset.y;
      b.sourceAnchor[0] = sCloneAnchor.x;
      b.sourceAnchor[1] = sCloneAnchor.y;
      b.sampleAll = sCloneAll || cloneAbove;   // a new layer above has nothing of its own to clone
      if (!CloneExternal(doc, b.sampleAll))
         return;
   }
   // Blur, Sharpen and Smudge with All layers (Photoshop's Sample All Layers): they read the whole picture.
   if (b.mode == BrushEngine::kBlur || b.mode == BrushEngine::kSharpen || b.mode == BrushEngine::kSmudge)
      b.sampleAll = sAllLayers;
   std::copy(sFg, sFg + 3, b.color);
   if (sTool == kBrush && sBrushHue != 0.0f)
      HueTurn(b.color, sBrushHue);
   // Pencil Auto Erase: a stroke that starts on the foreground colour paints the background colour.
   if (sTool == kBrush && b.pencil && b.autoErase && target == 0)
   {
      const ImVec2 o = line && sHaveLast ? sLastPaint : at;
      float k[3] = { 0, 0, 0 };
      if (doc->Pick(o.x, o.y, k, 1, id) && PencilOnForeground(k, sFg))
         std::copy(sBg, sBg + 3, b.color);
   }
   if (sTool == kPatternStamp)
      UsePattern(doc);
   b = EraseLocked(doc, id, target, b);
   const ImVec2 from = line && sHaveLast ? sLastPaint : at;
   if (!doc->BeginPaint(id, target, b, from.x, from.y, PenNow(doc)))
   {
      if (!doc->HistoryRefusal().empty())
         Notices::Post(Notices::Level::Warning, "view2d.history", T("Can't paint from History"), doc->HistoryRefusal().c_str());
      return;
   }
   if (painter && !BrushEngine::LiquifyMode(b.mode))
      NoteColourUsed(sFg);
   sOp = Op();
   sOp.kind = 7;
   sOp.docStart = at;
   sOp.snapOk = sShapeSnap && (sTool == kBrush || sTool == kEraser) && target != 2 && !cloning && !(line && sHaveLast);
   sOp.path = { at.x, at.y };
   if (line && sHaveLast)
      doc->PaintTo(at.x, at.y, PenNow(doc));
}

// Shape Snap (Procreate's QuickShape): the stroke held still at its end is redrawn as the line, arc, ellipse,

// rectangle, triangle, polygon or star it looks like; held on, it becomes the exact one (circle, square, 15°).

bool SnapNow(Scene2DNode* doc, bool exact)
{
   Scene2DNode::Shape s;
   if (Scene2DNode::SnapStroke(sOp.path, exact, s) == Scene2DNode::kSnapNone)
      return false;
   std::vector<std::vector<float>> lines;
   Scene2DNode::Outline(s, lines);
   if (lines.empty())
      return false;
   std::vector<float> xy = lines[0];   // RepaintStroke refuses under two points
   if (s.type != Scene2DNode::Shape::kLine && (s.closed || s.type != Scene2DNode::Shape::kPath))
   {
      xy.push_back(xy[0]);
      xy.push_back(xy[1]);
   }
   if (!doc->RepaintStroke(xy))
      return false;
   Touch();
   return true;
}

void ShapeSnapTrack(Scene2DNode* doc)
{
   if (!sOp.snapOk)
      return;
   const size_t n = sOp.path.size();
   const float moved = std::hypot(sMouseDoc.x - sOp.path[n - 2], sMouseDoc.y - sOp.path[n - 1]) * sZoom;
   if (moved >= tok::drag_threshold_fine)
   {
      // Moving again after a snap keeps the shape (the stroke is done); before one, the point is recorded.
      if (sOp.snapStage == 0)
      {
         sOp.path.push_back(sMouseDoc.x);
         sOp.path.push_back(sMouseDoc.y);
      }
      sOp.still = 0.0f;
      return;
   }
   sOp.still += ImGui::GetIO().DeltaTime;
   if (sOp.snapStage == 0 && sOp.still >= tok::motion_s_snap_hold)
      sOp.snapStage = SnapNow(doc, false) ? 1 : -1;
   else if (sOp.snapStage == 1 && sOp.still >= tok::motion_s_snap_hold + tok::motion_s_snap_hold)
      sOp.snapStage = SnapNow(doc, true) ? 2 : 1;
}

void EndStroke(Scene2DNode* doc)
{
   sSurfaceStroke = false;
   if (doc->Painting())
      doc->EndPaint();
   if (!sGroupStrokeIds.empty() && !sGroupStrokePts.empty())
   {
      for (int gid : sGroupStrokeIds)
      {
         if (doc->BeginPaint(gid, 0, EraseLocked(doc, gid, 0, sGroupStrokeBrush), sGroupStrokePts[0].x, sGroupStrokePts[0].y, sGroupStrokePts[0].p))
         {
            for (size_t i = 1; i < sGroupStrokePts.size(); ++i)
               doc->PaintTo(sGroupStrokePts[i].x, sGroupStrokePts[i].y, sGroupStrokePts[i].p);
            doc->EndPaint();
         }
      }
   }
   sGroupStrokeIds.clear();
   sGroupStrokePts.clear();
   sLastPaint = sMouseDoc;
   sHaveLast = true;
}

bool BucketNow(Scene2DNode* doc, int id, ImVec2 at, bool sampleAll)
{
   if (!sFillPattern)
      return doc->Bucket(id, at.x, at.y, sFg, 1.0f, sTolerance, sContiguous, sampleAll);
   UsePattern(doc);
   return doc->BucketPattern(id, at.x, at.y, 1.0f, sTolerance, sContiguous, sampleAll, 1.0f);
}

void FillAt(Scene2DNode* doc, ImVec2 at)
{
   if (PaintRefused(doc))
      return;
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint("Fill");
   // The matrix: on a shape the bucket sets its fill, on text its colour (the live layer stays live).
   if (Layer* a = Active(doc); a != nullptr && !doc->quickMask && !MaskEditing())
   {
      if (a->kind == Kind::Text)
      {
         std::copy(sFg, sFg + 3, a->textC);
         a->textC[3] = 1.0f;
         doc->Commit();
         Touch();
         NoteColourUsed(sFg);
         return;
      }
      if (a->kind == Kind::Vector)
      {
         float bx = 0, by = 0;
         doc->DocToBox(*a, at.x, at.y, bx, by);
         for (int i = (int)a->shapes.size() - 1; i >= 0; i--)
         {
            float lo[2], hi[2];
            if (Scene2DNode::ShapeBounds(a->shapes[i], lo, hi) && bx >= lo[0] && bx <= hi[0] && by >= lo[1] && by <= hi[1] &&
                (a->shapes[i].type == Scene2DNode::Shape::kSvg || Scene2DNode::ShapeHit(a->shapes[i], bx, by, 0.0f)))
            {
               Scene2DNode::Shape& sh = a->shapes[i];
               sh.fillOn = true;
               sh.fillType = 0;
               std::copy(sFg, sFg + 3, sh.fillC);
               sh.fillC[3] = 1.0f;
               doc->Commit();
               Touch();
               NoteColourUsed(sFg);
               return;
            }
         }
         // Between the items: the region their lines close round the click becomes a filled path (Live Paint).
         const float col[4] = { sFg[0], sFg[1], sFg[2], 1.0f };
         if (doc->VectorFill(a->id, at.x, at.y, sVecFillGap, col))
         {
            Touch();
            NoteColourUsed(sFg);
            return;
         }
      }
   }
   // A node, text or vector layer (or none) has no pixels to flood: the region is found in the picture and
   // filled on a new paint layer above (Affinity's Source: current and below). Nothing landed, no layer.
   const Layer* was = Active(doc);
   const bool fresh = !doc->quickMask && !MaskTargeted(was) &&
                      (was == nullptr || was->kind != Kind::Paint);
   const int wasId = was != nullptr ? was->id : 0;   // the layer list may move when a layer is added
   int target = 0;
   const int id = PaintTarget(doc, target, true);
   if (fresh && id > 0 && target == 0)
   {
      if (BucketNow(doc, id, at, true))
         NoteColourUsed(sFg);
      else
      {
         doc->RemoveLayer(id);
         SelectOnly(wasId);
         RollbackUndoTo(undo0);   // nothing landed: no step
      }
      Touch();
      return;
   }
   bool landed = false;
   if (target == 2)
   {
      // Quick mask: the bucket fills the mask, the foreground's lightness as the amount (black masks, white selects).
      landed = doc->BucketSelection(at.x, at.y, 1.0f - (sFg[0] + sFg[1] + sFg[2]) / 3.0f < 0.5f ? 1.0f : 0.0f, sTolerance, sContiguous);
      Touch();
   }
   else if (id > 0 && target == 0)
      landed = BucketNow(doc, id, at, sAllLayers);
   if (!landed)
   {
      RollbackUndoTo(undo0);   // off the layer, or hidden by the selection: no step
      return;
   }
   NoteColourUsed(sFg);
}

void GradientTo(Scene2DNode* doc, ImVec2 a, ImVec2 b)
{
   if (PaintRefused(doc))
      return;
   PushUndoCheckpoint("Gradient");
   int target = 0;
   const int id = PaintTarget(doc, target, true);
   const float* c0 = sGradReverse ? sBg : sFg;
   const float* c1 = sGradReverse ? sFg : sBg;
   const float ca[4] = { c0[0], c0[1], c0[2], 1.0f }, cb[4] = { c1[0], c1[1], c1[2], 1.0f };
   if (target == 2)
   {
      doc->GradientSelection(a.x, a.y, b.x, b.y, (c0[0] + c0[1] + c0[2]) / 3.0f, (c1[0] + c1[1] + c1[2]) / 3.0f, sFillKind);
      Touch();
   }
   else if (id > 0 && target == 0)
      doc->Gradient(id, a.x, a.y, b.x, b.y, ca, cb, sFillKind, sGradOpacity, sGradExtend, sGradDither, sGradMethod);
}

void ClosePoly(Scene2DNode* doc)
{
   if (sPoly.size() >= tok::view2d_close_poly_limit)
   {
      SelStep("Lasso");
      doc->SelectPolygon(sPoly, sPolyOp, sFeather, true);
      TargetSelection(doc);
   }
   sPoly.clear();
}

bool SameColour(const float* a, const float* b)
{
   return std::fabs(a[0] - b[0]) < 0.002f && std::fabs(a[1] - b[1]) < 0.002f && std::fabs(a[2] - b[2]) < 0.002f;
}

void NoteColourUsed(const float* c)
{
   sRecentCols.erase(std::remove_if(sRecentCols.begin(), sRecentCols.end(), [&](const Rgb& r) { return SameColour(r.c, c); }),
                     sRecentCols.end());
   sRecentCols.insert(sRecentCols.begin(), Rgb{ { c[0], c[1], c[2] } });
   if (sRecentCols.size() > tok::view2d_note_colour_used_limit)
      sRecentCols.resize(10);
}

std::vector<Rgb> Swatches()
{
   std::vector<Rgb> out;
   size_t at = 0;
   while (at + tok::view2d_swatches_gap <= gView2DSwatches.size())
   {
      unsigned v = 0;
      if (std::sscanf(gView2DSwatches.c_str() + at, "%6x", &v) == 1)
         out.push_back(Rgb{ { ((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f } });
      at += 7;
   }
   return out;
}

void SetSwatches(const std::vector<Rgb>& list)
{
   std::string s;
   char hex[8];
   for (const Rgb& r : list)
   {
      auto byte = [](float f) { return (unsigned)std::lround(std::clamp(f, 0.0f, 1.0f) * 255.0f); };
      std::snprintf(hex, sizeof(hex), "%s%s%s", UiFmt::Hex2(byte(r.c[0])).c, UiFmt::Hex2(byte(r.c[1])).c, UiFmt::Hex2(byte(r.c[2])).c);
      s += (s.empty() ? "" : ",") + std::string(hex);
   }
   gView2DSwatches = s;
}

// A row of colour chips; a click returns its index, a right click its index in `removed`.

int SwatchStrip(const char* id, const std::vector<Rgb>& list, bool addChip, int* removed)
{
   const float sq = tok::view2d_sq, gap = tok::space_0_75;
   ImDrawList* dl = ImGui::GetWindowDrawList();
   int picked = -1;
   ImGui::PushID(id);
   const int n = (int)list.size() + (addChip ? 1 : 0);
   for (int i = 0; i < n; i++)
   {
      if (i > 0 && i % 10 != 0)
         FormParts::Inline(0.0f, gap);
      ImGui::PushID(i);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      UiInteract::Hit("##chip", ImVec2(sq, sq));
      if (i < (int)list.size())
      {
         const float* c = list[i].c;
         ColourChip::Swatch(dl, p, sq, c, ImGui::IsItemHovered());
         if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
            picked = i;
         if (removed != nullptr && MenuParts::ContextClicked())
            *removed = i;
      }
      else
      {
         const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
         const ImVec2 c(p.x + sq * 0.5f, p.y + sq * 0.5f);
         // ui-content-begin: 2D canvas: the user's colours
         dl->AddLine(ImVec2(c.x - tok::space_1, c.y), ImVec2(c.x + tok::space_1, c.y), ink, tok::view2d_swatch_strip_stroke);
         dl->AddLine(ImVec2(c.x, c.y - tok::space_1), ImVec2(c.x, c.y + tok::space_1), ink, tok::view2d_swatch_strip_stroke);
         // ui-content-end
         if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
            picked = i;
         ColourChip::Swatch(dl, p, sq, nullptr, ImGui::IsItemHovered());
      }
      ImGui::PopID();
   }
   ImGui::PopID();
   return picked;
}

void SwapColours()
{
   for (int i = 0; i < 3; i++)
      std::swap(sFg[i], sBg[i]);
}

void DefaultColours()
{
   sFg[0] = sFg[1] = sFg[2] = 0.0f;
   sBg[0] = sBg[1] = sBg[2] = 1.0f;
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

// The pointer follows the tool, as in every image editor: an I-beam for text, a crosshair with the tool's

// badge for tools that act on a point, the arrow for the selection tools.

void DrawToolCursor(ImDrawList* dl, ImVec2 mouse)
{
   if (sTool == kText)
   {
      ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
      return;
   }
   if (sTool == kMove || sTool == kNode || sTool == kHand)
      return;
   const char* g = ToolGlyph(sTool);
   if (g == nullptr)
      return;
   ImGui::SetMouseCursor(ImGuiMouseCursor_None);
   for (int pass = 0; pass < 2; pass++)
   {
      const ImU32 col = pass == 0 ? tok::U32(tok::canvas_shade, tok::view2d_tool_cursor_alpha_sm) : tok::U32(tok::canvas_ink);
      const float th = pass == 0 ? 3.0f : 1.0f;
      dl->AddLine(ImVec2(mouse.x - tok::space_2, mouse.y), ImVec2(mouse.x - tok::space_0_5, mouse.y), col, th);
      dl->AddLine(ImVec2(mouse.x + tok::space_0_5, mouse.y), ImVec2(mouse.x + tok::space_2, mouse.y), col, th);
      dl->AddLine(ImVec2(mouse.x, mouse.y - tok::space_2), ImVec2(mouse.x, mouse.y - tok::space_0_5), col, th);
      dl->AddLine(ImVec2(mouse.x, mouse.y + tok::space_0_5), ImVec2(mouse.x, mouse.y + tok::space_2), col, th);
   }
   const ImVec2 badge(mouse.x + tok::view2d_tool_cursor_gap, mouse.y + tok::view2d_tool_cursor_gap);
   for (int dx = -1; dx <= 1; dx++)
      for (int dy = -1; dy <= 1; dy++)
         if (dx != 0 || dy != 0)
            glyph::Draw(dl, ImVec2(badge.x + dx, badge.y + dy), tok::icon_control, tok::U32(tok::canvas_shade, tok::view2d_tool_cursor_alpha_lg), g);
   glyph::Draw(dl, badge, tok::icon_control, tok::U32(tok::canvas_ink), g);
}

   // ui-content-end

void NotePenSample(ImVec2 at)
{
   const float ms = (float)(ImGui::GetTime() * 1000.0);
   if (sPenN > 0 && at.x == sPen[1][0] && at.y == sPen[1][1])
      return;
   std::copy(sPen[1], sPen[1] + 3, sPen[0]);
   sPen[1][0] = at.x;
   sPen[1][1] = at.y;
   sPen[1][2] = ms;
   sPenN = std::min(sPenN + 1, 2);
}

void DrawPredicted(Scene2DNode* doc, ImDrawList* dl)
{
   const BrushEngine::Brush& b = sBrush;
   float to[2];
   if (sPenN < 2 || b.stabiliser > 0 || b.smoothing > 0.0f
       || !BrushEngine::Stroke::Predict(sPen[0], sPen[1], 8.0f, std::max(tok::view2d_predicted_min, b.size * tok::view2d_predicted_ratio), to))   // ui-audit-ok: model value (prediction lookahead samples / handle index modulo / visible items)
      return;
   const ImVec2 a = ToScreen(doc, sPen[1][0], sPen[1][1]), c = ToScreen(doc, to[0], to[1]);
   const float w = std::max(1.0f, b.size * sZoom);
   const ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(sFg[0], sFg[1], sFg[2], tok::view2d_predicted_y * b.opacity));
   dl->PushClipRect(sViewMn, sViewMx, true);
   // ui-content-begin: 2D canvas: the predicted stroke
   dl->AddLine(a, c, col, w);
   dl->AddCircleFilled(c, w * 0.5f, col);
   // ui-content-end
   dl->PopClipRect();
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

void DrawBrushCursor(ImDrawList* dl, ImVec2 mouse)
{
   const BrushEngine::Brush& b = ToolBrush();
   const float r = b.size * 0.5f * sZoom;
   ImGui::SetMouseCursor(ImGuiMouseCursor_None);
   auto ring = [&](float rr, float alpha)
   {
      dl->AddCircle(mouse, rr, IM_COL32(0, 0, 0, (int)(tok::view2d_brush_cursor_ratio * alpha)), tok::view2d_brush_cursor_segments, tok::view2d_brush_cursor_stroke);
      dl->AddCircle(mouse, rr, tok::U32(tok::view2d_ring_shade, (int)(tok::view2d_brush_cursor_shade * alpha)), tok::view2d_brush_cursor_segments, 1.0f);
   };
   if (r < tok::view2d_brush_cursor_limit)
   {
      dl->AddLine(ImVec2(mouse.x - tok::space_1_5, mouse.y), ImVec2(mouse.x + tok::space_1_5, mouse.y), tok::U32(tok::canvas_shade, tok::view2d_line_alpha_md), tok::view2d_brush_cursor_stroke);
      dl->AddLine(ImVec2(mouse.x, mouse.y - tok::space_1_5), ImVec2(mouse.x, mouse.y + tok::space_1_5), tok::U32(tok::canvas_shade, tok::view2d_line_alpha_md), tok::view2d_brush_cursor_stroke);
      dl->AddLine(ImVec2(mouse.x - tok::space_1_5, mouse.y), ImVec2(mouse.x + tok::space_1_5, mouse.y), tok::U32(tok::canvas_ink));
      dl->AddLine(ImVec2(mouse.x, mouse.y - tok::space_1_5), ImVec2(mouse.x, mouse.y + tok::space_1_5), tok::U32(tok::canvas_ink));
      return;
   }
   ring(r, 1.0f);
   if (!b.pencil && b.hardness < 0.95f && r * b.hardness > 3.0f)
      ring(r * b.hardness, 0.45f);
}

   // ui-content-end

// Quick mask is part of the document, so switching it is an undo step.

void ToggleQuickMask(Scene2DNode* doc)
{
   PushUndoCheckpoint("Quick mask");
   doc->quickMask = !doc->quickMask;
   doc->Commit();
   Touch();
}

void ToggleMaskView(Scene2DNode* doc)
{
   if (Layer* a = Active(doc); a != nullptr && a->HasPixelMask())
      sMaskView = sMaskView == a->id ? 0 : a->id;
}

int MaskViewLayer(Scene2DNode* doc)
{
   const Layer* al = sMaskView != 0 ? Active(doc) : nullptr;
   if (al == nullptr || al->id != sMaskView || !al->HasPixelMask())
      sMaskView = 0;
   return sMaskView;
}

// Keys for the pixel tools. Returns true when it used the key.

void HandlePixelKeys(Scene2DNode* doc, bool cmd, bool shift)
{
   using Keymap::Act;
   const bool alt = ImGui::GetIO().KeyAlt;
   auto on = [&](Act a) { return Keymap::PressedWith(a, cmd, shift, alt); };
   auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
   auto rep = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
   if (on(Act::V2QuickMask)) ToggleQuickMask(doc);
   if (on(Act::V2SwapColours)) SwapColours();
   if (on(Act::V2DefaultColours)) DefaultColours();
   if (!cmd)
   {
      if (BrushTool(sTool))
      {
         BrushEngine::Brush& b = ToolBrush();
         if (!shift && rep(ImGuiKey_LeftBracket)) b.size = std::max(1.0f, b.size * tok::view2d_pixel_keys_ratio - 1.0f);
         if (!shift && rep(ImGuiKey_RightBracket)) b.size = std::min(tok::view2d_pixel_keys_max_lg, b.size * tok::view2d_pixel_keys_max_sm + 1.0f);
         if (shift && rep(ImGuiKey_LeftBracket)) b.hardness = std::max(0.0f, b.hardness - 0.25f);
         if (shift && rep(ImGuiKey_RightBracket)) b.hardness = std::min(1.0f, b.hardness + 0.25f);
         static const ImGuiKey kDigits[10] = { ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4, ImGuiKey_5,
                                               ImGuiKey_6, ImGuiKey_7, ImGuiKey_8, ImGuiKey_9, ImGuiKey_0 };
         for (int i = 0; i < 10; i++)
            if (key(kDigits[i]))
               b.opacity = (i + 1) / tok::view2d_opacity_ratio;
      }
   }
   if (on(Act::V2Deselect) && doc->HasSelection())
   {
      SelStep("Deselect");
      doc->Deselect();
   }
   // Backslash: the active layer's pixel mask as a red overlay over the picture, and back.
   if (on(Act::V2MaskView))
      ToggleMaskView(doc);
   // Invert with the mask targeted inverts the mask (Photoshop's Image > Adjustments > Invert on a mask).
   if (on(Act::V2InvertMask) && sEditMask)
      if (Layer* a = Active(doc); a != nullptr && a->HasPixelMask())
         sPending.what = Pending::InvertMask;
   if (on(Act::V2InvertSelection))
   {
      SelStep("Invert selection");
      doc->InvertSelection();
   }
   if (sTool == kLasso && !sPoly.empty())
   {
      if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)) ClosePoly(doc);
      if (key(ImGuiKey_Escape)) sPoly.clear();
   }
}
} // namespace app::v2d
