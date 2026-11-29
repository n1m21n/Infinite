#include "FieldGraphNode.h"

#include "ExprGlobals.h"
#include "field/FieldGraphReconciler.h"
#include "field/FieldLex.h"
#include "field/FieldParse.h"

#include <random>
#include <set>
#include <sstream>
#include <unordered_map>

std::string FieldGraphNode::NewUid()
{
   static std::mt19937_64 rng(std::random_device{}());
   uint64_t v = rng();
   static const char* kHex = "0123456789abcdef";
   std::string out(16, '0');
   for (int i = 15; i >= 0; i--)
   {
      out[i] = kHex[v & 0xF];
      v >>= 4;
   }
   return out;
}

const std::vector<FieldGraphNode::Preset>& FieldGraphNode::Presets()
{
   static const std::vector<Preset> kPresets = {
      { "Synth + Effects Voice",
        "seq = emit(\"Note Sequencer\", 0)\n"
        "synth = emit(\"Wavetable\", 1)\n"
        "flt = emit(\"Audio Filter\", 2)\n"
        "rev = emit(\"Reverb\", 3)\n"
        "speaker = emit(\"Audio Out\", 4)\n"
        "lfo = emit(\"LFO\", 5)\n"
        "connect(seq, 0, synth, 0)\n"
        "connect(synth, 0, flt, 0)\n"
        "connect(flt, 0, rev, 0)\n"
        "connect(rev, 0, speaker, 0)\n"
        "connect(lfo, 0, flt, 0)\n"
        "place(seq, -420, 0)\n"
        "place(lfo, -420, 220)\n"
        "place(synth, -200, 0)\n"
        "place(flt, 20, 0)\n"
        "place(rev, 240, 0)\n"
        "place(speaker, 460, 0)\n" },
      { "3D Scene Pipeline",
        "geo = emit(\"Geometry\", 0)\n"
        "xform = emit(\"Transform\", 1)\n"
        "disp = emit(\"Displacement\", 2)\n"
        "render = emit(\"Render 3D\", 3)\n"
        "connect(geo, 0, xform, 0)\n"
        "connect(xform, 0, disp, 0)\n"
        "connect(disp, 0, render, 0)\n"
        "place(geo, -360, 0)\n"
        "place(xform, -120, 0)\n"
        "place(disp, 120, 0)\n"
        "place(render, 360, 0)\n" },
      { "2D Compositing Pipeline",
        "tex = emit(\"Texture\", 0)\n"
        "noise = emit(\"Noise\", 1)\n"
        "blend = emit(\"Blend\", 2)\n"
        "flt = emit(\"Filter\", 3)\n"
        "connect(tex, 0, blend, 0)\n"
        "connect(noise, 0, blend, 1)\n"
        "connect(blend, 0, flt, 0)\n"
        "place(tex, -320, -100)\n"
        "place(noise, -320, 100)\n"
        "place(blend, -60, 0)\n"
        "place(flt, 180, 0)\n" },
      { "LFO + Wavetable Voice",
        "lfo = emit(\"LFO\", 0)\n"
        "osc = emit(\"Wavetable\", 1)\n"
        "connect(lfo, 0, osc, 0)\n"
        "place(lfo, -260, 0)\n"
        "place(osc, 80, 0)\n" },
      { "Chladni Sand Synth",
        "pixel = emit(\"Field Pixel\", 0)\n"
        "sand = emit(\"Field Modifier\", 1)\n"
        "synth = emit(\"Field Effect\", 2)\n"
        "place(pixel, -320, -180)\n"
        "place(sand, -320, 180)\n"
        "place(synth, 80, 0)\n" },
      { "Bass Ribbon Mirror Bundle",
        "audio = emit(\"Field Effect\", 0)\n"
        "geo = emit(\"Field Modifier\", 1)\n"
        "place(audio, -280, 0)\n"
        "place(geo, 80, 0)\n" },
      { "Boundary Chime Bundle",
        "sensor = emit(\"Field Modifier\", 0)\n"
        "chime = emit(\"Field Effect\", 1)\n"
        "place(sensor, -280, 0)\n"
        "place(chime, 80, 0)\n" }
   };
   return kPresets;
}

const std::vector<std::string>& FieldGraphNode::PresetNames()
{
   static std::vector<std::string> kNames;
   if (kNames.empty())
   {
      for (const auto& p : Presets())
         kNames.push_back(p.name);
   }
   return kNames;
}

void FieldGraphNode::LoadPreset(int index)
{
   const auto& presets = Presets();
   if (index >= 0 && index < (int)presets.size())
   {
      presetIndex = index;
      code = presets[index].code;
      if (Apply())
         mParamTable.ResetDeclaredToDefaults(); // a preset starts at its own declared values
   }
}

// Field build step 17 (.infdev device files) - see FieldElementNode's
// identical pair for the rationale. No nodeSettings for this domain (plan
// §2): nothing on FieldGraphNode is a plain settable field beyond `param`
// declarations and `code`.
Field::DeviceFile FieldGraphNode::ToDeviceFile() const
{
   Field::DeviceFile device;
   device.domain = "graph";
   device.code = code;
   for (const auto& p : mParamTable.Params())
   {
      if (p.isDeclared)
         device.params[p.name] = p.value;
   }
   return device;
}

void FieldGraphNode::LoadDeviceFile(const Field::DeviceFile& device)
{
   code = device.code;
   if (Apply())
      mParamTable.ResetDeclaredToDefaults(); // params the file omits start at their defaults
   for (const auto& kv : device.params)
   {
      Field::ParamEntry* p = mParamTable.Find(kv.first);
      if (p != nullptr)
         p->value = kv.second;
   }
}

bool FieldGraphNode::Apply()
{
   std::vector<Field::Token> tokens;
   Field::FieldError err;

   if (!Field::Lex(code, tokens, err))
   {
      mLastError = err.message + " at line " + std::to_string(err.span.line) + ", col " + std::to_string(err.span.col);
      mHasCompiledProgram = false;
      return false;
   }

   Field::AstNodePtr astProgram;
   if (!Field::ParseProgram(tokens, astProgram, err))
   {
      mLastError = err.message + " at line " + std::to_string(err.span.line) + ", col " + std::to_string(err.span.col);
      mHasCompiledProgram = false;
      return false;
   }

   Field::GraphIRProgram irProgram;
   if (!Field::LowerGraphProgramToIR(astProgram, irProgram, err))
   {
      mLastError = err.message + " at line " + std::to_string(err.span.line) + ", col " + std::to_string(err.span.col);
      mHasCompiledProgram = false;
      return false;
   }

   mParamTable.Reconcile(irProgram.declaredParams, mNodeIndex, mNotice);

   mLastProgram = std::move(irProgram);
   mHasCompiledProgram = true;
   mLastError.clear();
   return true;
}

bool FieldGraphNode::Regenerate(Field::IFieldGraphHost& host)
{
   if (!Apply())
      return false;

   std::map<std::string, float> params = mParamTable.ValueMap();

   Field::GraphPlan plan;
   Field::FieldError err;
   if (!Field::InterpretGraphProgram(mLastProgram, params, ExprGlobals::Values(), plan, err))
   {
      mLastError = err.message + " at line " + std::to_string(err.span.line) + ", col " + std::to_string(err.span.col);
      return false;
   }

   std::vector<Field::ReconcileAction> actions;
   Field::GraphOwnershipMap localOwnership = mOwnership;
   if (!Field::ReconcileGraphPlan(plan, localOwnership, host, actions, err))
   {
      mLastError = err.message + " at line " + std::to_string(err.span.line) + ", col " + std::to_string(err.span.col);
      return false;
   }

   // Auto-placement for anything the kernel spawned without calling place():
   // left to right by emit call-site (the part of the identity key before
   // '#', stable across regenerations - doc §5.3.1), top to bottom for
   // clones of the same call-site (e.g. a for-loop emitting N copies). Runs
   // once per key, ever - a key only appears here as Mount/Remount, so a
   // user's manual drag afterward is never fought on a later Regenerate,
   // same guarantee explicit place() already has.
   {
      std::unordered_map<std::string, int> idByKey;
      for (const auto& a : actions)
         if (a.kind == Field::ReconcileActionKind::Mount || a.kind == Field::ReconcileActionKind::Remount)
            idByKey[a.key] = a.nodeId;

      std::set<std::string> placedKeys;
      for (const auto& p : plan.places)
         placedKeys.insert(p.targetKey);

      constexpr float kAutoPlaceOriginX = 60.0f;
      constexpr float kAutoPlaceOriginY = 60.0f;
      constexpr float kAutoPlaceDX = 580.0f;      // kAudioNodeWidth (440) + margin
      constexpr float kAutoPlaceDXWide = 1080.0f; // kAudioWideWidth (960) + margin
      constexpr float kAutoPlaceDY = 260.0f;
      constexpr float kAutoPlaceDYWide = 520.0f;

      // Shared with step 16's unpack layout - see IsWideAutoPlaceType's own
      // comment (FieldGraphNode.h) for why this isn't duplicated a third time.
      auto isWide = IsWideAutoPlaceType;

      std::unordered_map<std::string, float> callSiteX;
      std::unordered_map<std::string, int> callSiteCloneCount;
      float nextX = kAutoPlaceOriginX;

      for (const auto& e : plan.emits)
      {
         if (placedKeys.count(e.key))
            continue;
         auto idIt = idByKey.find(e.key);
         if (idIt == idByKey.end())
            continue; // Update: already positioned by an earlier pass

         const std::string callSite = e.key.substr(0, e.key.find('#'));
         auto xIt = callSiteX.find(callSite);
         float x;
         if (xIt == callSiteX.end())
         {
            x = nextX;
            callSiteX[callSite] = x;
            nextX += isWide(e.typeName) ? kAutoPlaceDXWide : kAutoPlaceDX;
         }
         else
         {
            x = xIt->second;
         }

         const int cloneIndex = callSiteCloneCount[callSite]++;
         const float y = kAutoPlaceOriginY + cloneIndex * (isWide(e.typeName) ? kAutoPlaceDYWide : kAutoPlaceDY);
         host.Place(idIt->second, x, y);
      }
   }

   mOwnership = std::move(localOwnership);
   ownershipText = mOwnership.ToText();
   mLastPlan = std::move(plan);

   // §3.1: derived cache, mirrors mOwnership's values as a flat set for O(1)
   // membership tests (node-editor draw loop, inline-preview terminal
   // lookup). Rebuilt wholesale rather than patched incrementally - cheap,
   // and immune to ever drifting from the real source of truth.
   mMountedIndices.clear();
   for (const auto& entry : mOwnership.Entries())
      mMountedIndices.insert(entry.second);

   RebuildLiveForward();

   int mounted = 0, updated = 0, remounted = 0, unmounted = 0, connected = 0;
   for (const auto& a : actions)
   {
      switch (a.kind)
      {
      case Field::ReconcileActionKind::Mount: mounted++; break;
      case Field::ReconcileActionKind::Update: updated++; break;
      case Field::ReconcileActionKind::Remount: remounted++; break;
      case Field::ReconcileActionKind::Unmount: unmounted++; break;
      case Field::ReconcileActionKind::Connect: connected++; break;
      }
   }
   int droppedMod = host.DroppedModCount();
   int detachedCables = host.DetachedCableCount();
   std::ostringstream oss;
   oss << "mounted " << mounted << ", updated " << updated << ", remounted " << remounted
       << ", unmounted " << unmounted << ", " << connected << " connections";
   if (droppedMod > 0)
      oss << "; " << droppedMod << " modulation bindings dropped";
   if (detachedCables > 0)
      oss << "; detached " << detachedCables << " cables with unmounted nodes";
   mNotice = oss.str();

   mLastError.clear();
   return true;
}

void FieldGraphNode::RebuildLiveForward()
{
   // Derived-only (doc §4.2/§6) - rebuilt wholesale from mLastPlan.sets +
   // mOwnership every successful Regenerate(), never persisted.
   mLiveForward.clear();
   for (const auto& s : mLastPlan.sets)
   {
      if (s.sourceParamName.empty())
         continue;
      int idx = mOwnership.Get(s.targetKey);
      if (idx < 0)
         continue;
      mLiveForward[s.sourceParamName].push_back({ idx, s.paramName });
   }
   // Values captured before this regenerate no longer describe the current
   // program - drop them so the very next PushLiveParams call re-pushes
   // every live-forwarded param's current value at least once, rather than
   // trusting a stale "already pushed" record from before the mounted set
   // changed.
   mLastPushedValue.clear();
}

void FieldGraphNode::PushLiveParams(Field::IFieldGraphHost& host)
{
   if (mLiveForward.empty())
      return;
   for (auto& p : mParamTable.Params())
   {
      auto fwdIt = mLiveForward.find(p.name);
      if (fwdIt == mLiveForward.end())
         continue;
      auto lastIt = mLastPushedValue.find(p.name);
      if (lastIt != mLastPushedValue.end() && lastIt->second == p.value)
         continue;
      for (const auto& target : fwdIt->second)
      {
         if (!host.Alive(target.first))
            continue;
         host.SetParam(target.first, target.second, p.value);
      }
      mLastPushedValue[p.name] = p.value;
   }
}

void FieldGraphNode::AppendNotice(const std::string& extra)
{
   if (extra.empty())
      return;
   if (mNotice.empty())
      mNotice = extra;
   else
      mNotice += "; " + extra;
}

std::vector<int> FieldGraphNode::TerminalIndices() const
{
   std::vector<int> result;
   if (!mLastPlan.valid)
      return result;
   std::set<std::string> consumedKeys;
   for (const auto& c : mLastPlan.connects)
      consumedKeys.insert(c.srcKey);
   for (const auto& e : mLastPlan.emits)
   {
      if (consumedKeys.count(e.key) != 0)
         continue;
      int idx = mOwnership.Get(e.key);
      if (idx >= 0)
         result.push_back(idx);
   }
   return result;
}

void FieldGraphNode::VisitParams(ParamVisitor& v)
{
   v.Text("code", code);
   // Mint before writing: a brand-new node's first save (and its first undo snapshot)
   // would otherwise write an empty uid and differ from every later save.
   if (mUid.empty())
      mUid = NewUid();
   v.Text("uid", mUid);
   v.Bool("addTriggerInput", addTriggerInput);
   // Build step 15 §6: a patch saved before this field existed has no
   // "b encapsulated" line, so this call leaves `encapsulated` at whatever
   // it already was going in - which is why ApplyPatchData (main.cpp) sets
   // it to false immediately before calling Patch::LoadParams() for a
   // record with no such key, rather than relying on this member's own
   // compile-time default (true, for a brand-new node created via the node
   // picker, which never goes through LoadParams at all). Do not "fix" this
   // by changing this member's default - see doc trap 5.
   v.Bool("encapsulated", encapsulated);
   std::string prevOwnershipText = ownershipText;
   v.Text("ownershipText", ownershipText);
   mParamTable.VisitParams(v);

   // Loading a patch line restores ownershipText textually; keep mOwnership
   // in sync so Regenerate() reconciles against the just-loaded map rather
   // than whatever was live before the load (mirrors mState.Transplant's
   // "restore, then let the next real pass reconcile" pattern in the other
   // three Field node types).
   if (ownershipText != prevOwnershipText)
   {
      mOwnership = Field::GraphOwnershipMap::FromText(ownershipText);

      // Same derived-cache rebuild Regenerate() does after reconciling a
      // fresh plan (§3.1) - a patch load, paste, or undo/redo restores
      // ownershipText but never calls Regenerate(), so without this
      // mMountedIndices stays whatever it was on this INode instance before
      // the load (typically empty, for a freshly-constructed one) and the
      // per-frame hiddenFromCanvas sync loop in main.cpp silently has
      // nothing to iterate - a real child stays visible forever after an
      // undo back to `encapsulated == true`. Found via build step 16's
      // unpack-then-undo harness, which is the first path to require this
      // sync on a non-empty ownership map restored outside Regenerate().
      mMountedIndices.clear();
      for (const auto& entry : mOwnership.Entries())
         mMountedIndices.insert(entry.second);
   }
   if (mUid.empty())
      mUid = NewUid();
}
