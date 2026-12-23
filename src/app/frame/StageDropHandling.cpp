// Split out of main(): see docs/plans/main-split/README.md (Block C)
#include "core/Notices.h"
#include "app/ui/design/Tokens.gen.h"
#include "ColorSpace.h"
#include <algorithm>
#include <cmath>
#include "app/frame/FrameCtx.h"

namespace app
{
// Row 7.1: a glTF part's factors onto a Material (the drop and the engine test share it).
void ApplyGltfMaterial(MaterialNode* mat, const GltfImport::GltfDecodePackage& pkg)
{
   // glTF factors are linear; the Material's colour controls hold sRGB.
   for (int k = 0; k < 3; k++)
      mat->color[k] = ColorSpace::LinearToSrgb(pkg.baseColor[k]);
   mat->opacity = pkg.baseColor[3];
   mat->metallic = pkg.metallicFactor;
   mat->roughness = pkg.roughnessFactor;
   mat->specular = pkg.specular;
   const float* e = pkg.emissiveFactor;
   if (e[0] > 0.0f || e[1] > 0.0f || e[2] > 0.0f)
   {
      for (int k = 0; k < 3; k++)
         mat->emissionColor[k] = ColorSpace::LinearToSrgb(std::min(e[k], 1.0f));
      mat->emission = pkg.emissiveStrength;
   }
   // Row 7.1: the KHR_materials_* factors Material has a control for (volume has none: Beer absorption is
   // not in the engines, so thickness and attenuation stay in the record only).
   mat->ior = pkg.ior;
   mat->transmission = pkg.transmission;
   mat->clearcoat = pkg.clearcoat;
   mat->clearcoatRoughness = pkg.clearcoatRoughness;
   mat->sheen = pkg.sheen;
   for (int k = 0; k < 3; k++)
      mat->sheenColor[k] = ColorSpace::LinearToSrgb(pkg.sheenColor[k]);
   mat->sheenRoughness = pkg.sheenRoughness;
   mat->iridescence = pkg.iridescence;
   mat->iridescenceIor = pkg.iridescenceIor;
   mat->iridescenceThickness = pkg.iridescenceThickness;
   mat->anisotropy = pkg.anisotropy;
   const float turns = pkg.anisotropyRotation / 6.2831853f;
   mat->anisotropyRotation = turns - std::floor(turns);
   mat->dispersion = std::min(pkg.dispersion / 20.0f, 1.0f); // file 20/Abbe -> Material 1/Abbe
   mat->translucency = pkg.translucency;
}

void ApplyGltfUvTransform(MappingNode* mp, const GltfImport::GltfDecodePackage& tp)
{
   // KHR_texture_transform on glTF uv (v down) is uv' = offset + R(rot) S uv; on the flipped v the loader
   // stores it is Mapping's R(rot) S uv + t with t = (sin r sy + ox, 1 - cos r sy - oy).
   const float r = tp.uvRotation, sx = tp.uvScale[0], sy = tp.uvScale[1];
   mp->scaleX = sx; mp->scaleY = sy;
   mp->rotateZ = r * tok::stage_drop_handling_rotate_z_ratio;
   mp->translateX = std::sin(r) * sy + tp.uvOffset[0];
   mp->translateY = 1.0f - std::cos(r) * sy - tp.uvOffset[1];
}

// A glTF dropped anywhere: per material, a Model 3D showing that part, a
// Material with the file's factors and one Image Source per map, wired. The
// nodes stack in rows from (x, y). Returns each part's Material index. The
// caller owns the undo step.
std::vector<int> SpawnGltfParts(const std::string& path, float x, float y)
{
   std::vector<int> out;
   std::string err;
   const GltfImport::GltfDecodePackage* file = GltfImport::DecodeCached(path, err);
   const int parts = file != nullptr ? file->PartCount() : 1;
   for (int n = 0; n < parts; n++)
   {
      // SpawnNode can move gNodes: keep indices, never pointers, across spawns.
      int modelIndex = -1, materialIndex = -1;
      if (GraphNode* gn = SpawnNode("Model 3D", "3D", x, y))
      {
         modelIndex = gn->index;
         auto* model = static_cast<ModelSourceNode*>(gn->node.get());
         model->part = n;
         model->Load(path);
      }
      if (GraphNode* gn = SpawnNode("Material", "3D", x + 260.0f, y))
         materialIndex = gn->index;
      if (modelIndex == -1 || materialIndex == -1)
         break;
      std::string wireErr;
      const GltfImport::GltfDecodePackage* tp = file != nullptr ? file->Part(n) : nullptr;
      int mappingIndex = -1;
      if (tp != nullptr && tp->hasUvTransform)
         if (GraphNode* gn = SpawnNode("Mapping", "3D", x + 130.0f, y + 120.0f))
         {
            mappingIndex = gn->index;
            ApplyGltfUvTransform(static_cast<MappingNode*>(gn->node.get()), *tp);
         }
      if (mappingIndex != -1)
      {
         ConnectNodes(modelIndex, 0, mappingIndex, 0, wireErr);
         ConnectNodes(mappingIndex, 0, materialIndex, 0, wireErr);
      }
      else
         ConnectNodes(modelIndex, 0, materialIndex, 0, wireErr);
      FindNodeByIndex(modelIndex)->showParams = parts == 1;

      float rowH = tok::stage_drop_handling_row_h;
      const GltfImport::GltfDecodePackage* pkg = file != nullptr ? file->Part(n) : nullptr;
      if (pkg != nullptr)
      {
         auto* mat = static_cast<MaterialNode*>(FindNodeByIndex(materialIndex)->node.get());
         ApplyGltfMaterial(mat, *pkg);

         struct MapSlot
         {
            const GltfImport::GltfDecodedImage* img;
            int mapIndex;
            const char* slot;
         };
         const MapSlot maps[] = {
            { &pkg->albedo, kMapAlbedo, "albedo" },
            { &pkg->roughness, kMapRoughness, "roughness" },
            { &pkg->metallic, kMapMetallic, "metallic" },
            { &pkg->normalMap, kMapNormal, "normal" },
            { &pkg->occlusion, kMapAmbientOcclusion, "ao" },
            { &pkg->emissive, kMapEmission, "emission" },
            { &pkg->clearcoatMap, kMapClearcoat, "clearcoat" },
            { &pkg->sheenMap, kMapSheen, "sheen" },
            { &pkg->transmissionMap, kMapTransmission, "transmission" },
         };
         float texY = y;
         for (const MapSlot& m : maps)
         {
            if (m.img->pixels.empty())
               continue;
            if (GraphNode* texNode = SpawnNode("Image Source", "Source", x + 560.0f, texY))
            {
               const std::string slot = n == 0 ? std::string(m.slot) : std::string(m.slot) + "@" + std::to_string(n);
               static_cast<ImageSourceNode*>(texNode->node.get())
                  ->LoadFromDecoded(m.img->pixels, m.img->width, m.img->height, "gltf://" + path + "#" + slot);
               ConnectNodes(texNode->index, 0, materialIndex, 1 + m.mapIndex, wireErr);
            }
            texY += tok::stage_drop_handling_tex_y;
         }
         // glTF samples maps with REPEAT unless a sampler says otherwise; the Material's default is clamp, which
         // smears the edge texels across any uv outside 0..1 (tiled cloth, scaled uvs).
         if (texY > y)
            mat->wrapMode = 1;
         rowH = std::max(rowH, texY - y);
      }
      FindNodeByIndex(materialIndex)->showParams = parts == 1;
      out.push_back(materialIndex);
      y += rowH;
   }
   return out;
}

void DrawDropHandling(FrameCtx& fc)
{
   auto& dropInsideArrangePanel = fc.dropInsideArrangePanel;

      if (!gDroppedFiles.empty() && !dropInsideArrangePanel)
      {
         // Everything ModelIO reads. Checked before video because "usdz" and
         // "abc" would otherwise fall through to the image branch and fail.
         static const std::vector<std::string> kAudioExt = {
            "wav", "aif", "aiff", "mp3", "m4a", "aac", "caf", "flac", "ogg"
         };
         static const std::vector<std::string> kModelExt = {
            "obj", "ply", "stl", "usd", "usda", "usdc", "usdz", "abc", "stp", "step"
         };
         // glTF/GLB are handled by their own branch (below, checked before
         // kModelExt) rather than folded into it: on a fresh drop they
         // auto-spawn a whole Material + Image Source rig, not just a bare
         // Model 3D node - see GltfImport.h.
         static const std::vector<std::string> kGltfExt = { "gltf", "glb" };
         // Plugin bundles, not files - see the branch that consumes this.
         static const std::vector<std::string> kPluginBundleExt = { "component", "vst3" };
         // Field build step 17: portable device files. Its own extension
         // check must run before the "inf"/"infinite" branch below - "inf"
         // is a strict-suffix match (HasExtension splits on the last dot),
         // so "field" and "infdev" never collide with it, but must still get
         // their own branch since they aren't in kAudioExt/kModelExt/etc.
         static const std::vector<std::string> kFieldExt = { "field", "infdev" };
         // An `import` RPC names a canvas point instead of a screen point (the agent has no mouse).
         ImVec2 canvasPos = gDropAtCanvas ? gDropCanvasPos : ed::ScreenToCanvas(gDropPos);
         gDropAtCanvas = false;
         DrumSequencerNode* dropTargetDrum = FindNodeUnderCanvasPoint<DrumSequencerNode>(canvasPos);
         int dropTargetLane =
            dropTargetDrum != nullptr ? DrumSequencerLaneForCanvasPos(dropTargetDrum, canvasPos.x, canvasPos.y) : 0;
         static const std::vector<std::string> kMidiExt = { "mid", "midi" };
         bool drumTookMidi = false; // one .mid per drop becomes the Drum Sequencer's pattern; more spawn MIDI Files
         MidiFileNode* dropTargetMidi = FindNodeUnderCanvasPoint<MidiFileNode>(canvasPos);
         SamplerNode* dropTargetSampler = FindNodeUnderCanvasPoint<SamplerNode>(canvasPos);
         MpcNode* dropTargetMpc = FindNodeUnderCanvasPoint<MpcNode>(canvasPos);
         std::vector<std::string> mpcDropPaths;
         SlicerNode* dropTargetSlicer = FindNodeUnderCanvasPoint<SlicerNode>(canvasPos);
         PaulStretchNode* dropTargetPaul = FindNodeUnderCanvasPoint<PaulStretchNode>(canvasPos);
         GranularNode* dropTargetGran = FindNodeUnderCanvasPoint<GranularNode>(canvasPos);
         MolderNode* dropTargetMolder = FindNodeUnderCanvasPoint<MolderNode>(canvasPos);
         GrainMolderNode* dropTargetGrainMolder = FindNodeUnderCanvasPoint<GrainMolderNode>(canvasPos);
         PartialsNode* dropTargetPartials = FindNodeUnderCanvasPoint<PartialsNode>(canvasPos);
         int partialsSlot = 0; // the first file dropped on Partials is its sample, a second one its morph target
         AudioFileNode* dropTargetAudioFile = FindNodeUnderCanvasPoint<AudioFileNode>(canvasPos);
         AudioPluginNode* dropTargetPlugin = FindNodeUnderCanvasPoint<AudioPluginNode>(canvasPos);
         ModelSourceNode* dropTargetModel = FindNodeUnderCanvasPoint<ModelSourceNode>(canvasPos);
         VideoSourceNode* dropTargetVideo = FindNodeUnderCanvasPoint<VideoSourceNode>(canvasPos);
         VmpcNode* dropTargetVmpc = FindNodeUnderCanvasPoint<VmpcNode>(canvasPos);
         std::vector<std::string> vmpcDropPaths;
         ImageSourceNode* dropTargetImage = FindNodeUnderCanvasPoint<ImageSourceNode>(canvasPos);
         MaterialNode* dropTargetMaterial = FindNodeUnderCanvasPoint<MaterialNode>(canvasPos);
         FieldElementNode* dropTargetFieldElement = FindNodeUnderCanvasPoint<FieldElementNode>(canvasPos);
         FieldPrimitiveNode* dropTargetFieldPrimitive = FindNodeUnderCanvasPoint<FieldPrimitiveNode>(canvasPos);
         FieldPixelNode* dropTargetFieldPixel = FindNodeUnderCanvasPoint<FieldPixelNode>(canvasPos);
         SketchNode* dropTargetSketch = FindNodeUnderCanvasPoint<SketchNode>(canvasPos);
         FieldSampleNode* dropTargetFieldSample = FindNodeUnderCanvasPoint<FieldSampleNode>(canvasPos);
         FieldSynthNode* dropTargetFieldSynth = FindNodeUnderCanvasPoint<FieldSynthNode>(canvasPos);
         FieldGraphNode* dropTargetFieldGraph = FindNodeUnderCanvasPoint<FieldGraphNode>(canvasPos);
         FormulaNode* dropTargetFormula = FindNodeUnderCanvasPoint<FormulaNode>(canvasPos);
         float offset = 0.0f;
         std::vector<std::string> pendingAudioDropPaths;
         bool droppedCheckpointPushed = false;
         auto ensureDroppedCheckpoint = [&]()
         {
            if (!droppedCheckpointPushed)
            {
               PushUndoCheckpoint();
               droppedCheckpointPushed = true;
            }
         };
         for (std::string path : gDroppedFiles)
         {
            while (path.size() > 1 && (path.back() == '/' || path.back() == '\\'))
               path.pop_back();

            // Field build step 17: a dropped .field (or .infdev) hot-swaps whatever
            // matching-domain Field node sits under the drop point. Checked
            // before the "inf"/"infinite" patch-load branch below since
            // extensions are checked in order. No new node is spawned
            // when nothing matches under the cursor or the domain doesn't
            // match - same silent-no-op contract every other branch in this
            // dispatch already has for an unmatched drop.
            if (HasExtension(path, kFieldExt))
            {
               Field::DeviceFile device;
               std::string err;
               if (Field::LoadFromFieldFile(path, device, err))
               {
                   if (dropTargetFieldElement != nullptr && device.domain == "element")
                   {
                      ensureDroppedCheckpoint();
                      dropTargetFieldElement->LoadDeviceFile(device);
                      gPatchDirty = true;
                      continue;
                   }
                   if (dropTargetFieldPrimitive != nullptr && device.domain == "primitive")
                   {
                      ensureDroppedCheckpoint();
                      dropTargetFieldPrimitive->LoadDeviceFile(device);
                      gPatchDirty = true;
                      continue;
                   }
                  if (dropTargetFieldPixel != nullptr && device.domain == "pixel")
                  {
                     ensureDroppedCheckpoint();
                     dropTargetFieldPixel->LoadDeviceFile(device);
                     gPatchDirty = true;
                     continue;
                  }
                  if (dropTargetFieldSample != nullptr && device.domain == "sample")
                  {
                     ensureDroppedCheckpoint();
                     dropTargetFieldSample->LoadDeviceFile(device);
                     gPatchDirty = true;
                     continue;
                  }
                  if (dropTargetFieldSynth != nullptr && device.domain == "synth")
                  {
                     ensureDroppedCheckpoint();
                     dropTargetFieldSynth->LoadDeviceFile(device);
                     gPatchDirty = true;
                     continue;
                  }
                  if (dropTargetFieldGraph != nullptr && device.domain == "graph")
                  {
                     ensureDroppedCheckpoint();
                     dropTargetFieldGraph->LoadDeviceFile(device);
                     gPatchDirty = true;
                     continue;
                  }
                  if (dropTargetFormula != nullptr && device.domain == "formula")
                  {
                     ensureDroppedCheckpoint();
                     dropTargetFormula->LoadDeviceFile(device);
                     gPatchDirty = true;
                     continue;
                  }
               }
                  // If dropped on empty canvas, spawn a new Field node of that domain
                  GraphNode* spawned = nullptr;
                  if (device.domain == "element")
                     spawned = SpawnNode("Field Modifier", "3D", canvasPos.x + offset, canvasPos.y);
                  else if (device.domain == "pixel")
                     spawned = SpawnNode("FieldPixel", "Source", canvasPos.x + offset, canvasPos.y);
                  else if (device.domain == "sample")
                     spawned = SpawnNode("Field Effect", "AudioEffects", canvasPos.x + offset, canvasPos.y);
                  else if (device.domain == "synth")
                     spawned = SpawnNode("Field Synth", "Synths", canvasPos.x + offset, canvasPos.y);
                  else if (device.domain == "notes")
                     spawned = SpawnNode("Field Notes", "Notes", canvasPos.x + offset, canvasPos.y);
                  else if (device.domain == "graph")
                     spawned = SpawnNode("Field Graph", "Utility", canvasPos.x + offset, canvasPos.y);
                  else if (device.domain == "primitive")
                     spawned = SpawnNode("Field Primitive", "3D", canvasPos.x + offset, canvasPos.y);
                  else if (device.domain == "formula")
                     spawned = SpawnNode("Formula", "Modulators", canvasPos.x + offset, canvasPos.y);

                  if (spawned != nullptr)
                  {
                     ensureDroppedCheckpoint();
                     if (auto* fe = dynamic_cast<FieldElementNode*>(spawned->node.get()))
                        fe->LoadDeviceFile(device);
                     else if (auto* fpn = dynamic_cast<FieldPrimitiveNode*>(spawned->node.get()))
                        fpn->LoadDeviceFile(device);
                     else if (auto* fp = dynamic_cast<FieldPixelNode*>(spawned->node.get()))
                        fp->LoadDeviceFile(device);
                     else if (auto* fs = dynamic_cast<FieldSampleNode*>(spawned->node.get()))
                        fs->LoadDeviceFile(device);
                     else if (auto* fsynth = dynamic_cast<FieldSynthNode*>(spawned->node.get()))
                        fsynth->LoadDeviceFile(device);
                     else if (auto* fnotes = dynamic_cast<FieldNotesNode*>(spawned->node.get()))
                        fnotes->LoadDeviceFile(device);
                     else if (auto* fg = dynamic_cast<FieldGraphNode*>(spawned->node.get()))
                        fg->LoadDeviceFile(device);
                     else if (auto* form = dynamic_cast<FormulaNode*>(spawned->node.get()))
                        form->LoadDeviceFile(device);
                     spawned->showParams = true;
                     offset += 240.0f;
                     gPatchDirty = true;
                     continue;
                  }
               // Unreadable file or unspawnable domain: fall through silently.
               continue;
            }

            // SVG: onto an existing Sketch it replaces that node's SVG; on empty canvas it
            // spawns a Sketch that draws it (animate by id from the script).
            if (HasExtension(path, std::vector<std::string> { "svg" }))
            {
               if (gView2DOpen && gDropPos.x >= gView2DRectMin.x && gDropPos.y >= gView2DRectMin.y && gDropPos.x < gView2DRectMax.x &&
                   gDropPos.y < gView2DRectMax.y && View2DImportSvg(path))
                  continue;
               ensureDroppedCheckpoint();
               if (dropTargetSketch != nullptr)
               {
                  dropTargetSketch->LoadSvgFile(path);
                  gPatchDirty = true;
                  continue;
               }
               GraphNode* spawned = SpawnNode("Sketch", "Source", canvasPos.x + offset, canvasPos.y);
               if (spawned != nullptr)
               {
                  if (auto* sk = dynamic_cast<SketchNode*>(spawned->node.get())) sk->LoadSvgFile(path);
                  spawned->showParams = true;
                  offset += 240.0f;
                  gPatchDirty = true;
               }
               continue;
            }

            if (HasExtension(path, std::vector<std::string> { "inf", "infinite" }))
            {
               GuardUnsavedChanges([path]() { LoadPatchFrom(path); });
               gRequestFitView = true;
               continue;
            }

            if (HasExtension(path, kAudioExt))
            {
               if (dropTargetDrum != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetDrum->LoadFileToLane(dropTargetLane, path);
                  dropTargetLane = (dropTargetLane + 1) % DrumSequencerNode::kNumLanes;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetMpc != nullptr)
               {
                  mpcDropPaths.push_back(path); // loaded together below, so a multi-file drop fills successive pads
                  continue;
               }
               if (dropTargetSampler != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetSampler->LoadFile(path);
                  dropTargetSampler = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetSlicer != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetSlicer->LoadFile(path);
                  dropTargetSlicer = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetPaul != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetPaul->LoadFile(path);
                  dropTargetPaul = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetGran != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetGran->LoadFile(path);
                  dropTargetGran = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetMolder != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetMolder->LoadFile(path);
                  dropTargetMolder = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetGrainMolder != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetGrainMolder->LoadFile(path);
                  dropTargetGrainMolder = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetPartials != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetPartials->LoadFile(partialsSlot, path);
                  if (++partialsSlot >= 2)
                     dropTargetPartials = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               if (dropTargetAudioFile != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetAudioFile->Open(path);
                  dropTargetAudioFile = nullptr;
                  gPatchDirty = true;
                  continue;
               }

               pendingAudioDropPaths.push_back(path);
               continue;
            }

            GraphNode* spawned = nullptr;
            if (HasExtension(path, kMidiExt))
            {
               // On a Drum Sequencer the file becomes its pattern (GM drum notes to lanes, 1/16 grid).
               if (dropTargetDrum != nullptr && !drumTookMidi)
               {
                  ensureDroppedCheckpoint();
                  std::string err;
                  if (dropTargetDrum->ApplyMidiFile(path, err))
                     gPatchDirty = true;
                  else
                     Notices::Post(Notices::Level::Warning, "drum.midi", "Could not read that MIDI file", err);
                  drumTookMidi = true;
                  continue;
               }
               if (dropTargetMidi != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetMidi->path = path;
                  dropTargetMidi = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               spawned = SpawnNode("MIDI File", "Notes", canvasPos.x + offset, canvasPos.y);
               if (spawned != nullptr)
                  static_cast<MidiFileNode*>(spawned->node.get())->path = path;
            }
            else if (HasExtension(path, kPluginBundleExt) && !Platform::PluginModeActive()) // no hosting inside a DAW
            {
               const bool isVst3 = HasExtension(path, std::vector<std::string> { "vst3" });
#if !INFINITE_ENABLE_VST3
               if (isVst3)
               {
                  printf("VST3 support is not compiled into this build (build with "
                         "-DINFINITE_ENABLE_VST3=ON): %s\n", path.c_str());
                  continue;
               }
#endif
               std::vector<Platform::PluginDesc> found;
               const bool resolved = isVst3
                  ? (Platform::DescribeVST3Bundle(path, found) && !found.empty())
                  : (Platform::DescribeAudioUnitBundle(path, found) && !found.empty());
               if (!resolved)
               {
                  printf("dropped plugin bundle could not be resolved to a plugin: %s\n",
                         path.c_str());
                  continue;
               }
               // Prefer whatever the scanner already knows about this identity:
               // its display name came from the component registry, which is
               // better than the bundle's own Info.plist string.
               Platform::PluginDesc desc = found.front();
               if (const PluginScanner::Entry* known = gPluginScanner.FindByIdentifier(desc.identifier))
               {
                  const std::string origPath = desc.path;
                  desc = *known;
                  if (desc.path.empty() && !origPath.empty())
                     desc.path = origPath;
               }

               if (dropTargetPlugin != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetPlugin->LoadPlugin(desc);
                  dropTargetPlugin = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               spawned = SpawnNode("Plugin", "AudioEffects", canvasPos.x + offset, canvasPos.y);
               if (spawned != nullptr)
                  static_cast<AudioPluginNode*>(spawned->node.get())->LoadPlugin(desc);
            }
            else if (HasExtension(path, kGltfExt))
            {
               if (dropTargetModel != nullptr)
               {
                  // Reload in place - do NOT auto-spawn a duplicate
                  // Material/texture rig on top of whatever is already wired.
                  ensureDroppedCheckpoint();
                  dropTargetModel->Load(path);
                  dropTargetModel = nullptr;
                  gPatchDirty = true;
                  continue;
               }

               // Fresh drop: per material, Model 3D + Material + one Image
               // Source per map, already wired; several parts are joined by
               // Group 3D so the file still leaves as one geometry. One undo step.
               ensureDroppedCheckpoint();
               gSuppressUndoCheckpoints = true;
               const std::vector<int> parts = SpawnGltfParts(path, canvasPos.x + offset, canvasPos.y);
               if (parts.size() > 1)
               {
                  // Group 3D takes 8: more parts nest one Group 3D per 8 under a top one.
                  std::vector<int> level = parts;
                  float gx = canvasPos.x + offset + 900.0f;
                  while (level.size() > 1)
                  {
                     std::vector<int> next;
                     for (size_t i = 0; i < level.size(); i += 8)
                        if (GraphNode* g = SpawnNode("Group 3D", "3D", gx, canvasPos.y + 220.0f * (float)next.size()))
                        {
                           const int gi = g->index;
                           for (size_t k = i; k < std::min(level.size(), i + 8); k++)
                           {
                              std::string wireErr;
                              ConnectNodes(level[k], 0, gi, (int)(k - i), wireErr);
                           }
                           next.push_back(gi);
                        }
                     if (next.empty())
                        break;
                     level = next;
                     gx += 300.0f;
                  }
               }

               gSuppressUndoCheckpoints = false;
               gPatchDirty = true;
               offset += 240.0f;
               continue;
            }
            else if (HasExtension(path, kModelExt))
            {
               if (dropTargetModel != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetModel->Load(path);
                  dropTargetModel = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               spawned = SpawnNode("Model 3D", "3D", canvasPos.x + offset, canvasPos.y);
               if (spawned != nullptr)
                  static_cast<ModelSourceNode*>(spawned->node.get())->Load(path);
            }
            else if (HasExtension(path, kVideoExt))
            {
               if (dropTargetVmpc != nullptr)
               {
                  vmpcDropPaths.push_back(path); // loaded together below, so a multi-file drop fills successive pads
                  continue;
               }
               if (dropTargetVideo != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetVideo->Open(path);
                  dropTargetVideo = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               spawned = SpawnNode("Video", "Source", canvasPos.x + offset, canvasPos.y);
               if (spawned != nullptr)
                  static_cast<VideoSourceNode*>(spawned->node.get())->Open(path);
            }
            else
            {
               // An image on a Material cables into the free map its name points at, so a whole PBR set
               // dropped at once wires itself.
               if (const int map = dropTargetMaterial != nullptr ? MaterialMapForFile(dropTargetMaterial, path) : -1;
                   map >= 0)
               {
                  ensureDroppedCheckpoint();
                  LoadMaterialMap(dropTargetMaterial, map, path, false);
                  continue;
               }
               if (dropTargetImage != nullptr)
               {
                  ensureDroppedCheckpoint();
                  dropTargetImage->Load(path);
                  dropTargetImage = nullptr;
                  gPatchDirty = true;
                  continue;
               }
               spawned = SpawnNode("Image Source", "Source", canvasPos.x + offset, canvasPos.y);
               if (spawned != nullptr)
                  static_cast<ImageSourceNode*>(spawned->node.get())->Load(path);
            }
            if (spawned != nullptr)
               spawned->showParams = true;
            offset += 240.0f;
         }
         if (dropTargetMpc != nullptr && !mpcDropPaths.empty())
         {
            ensureDroppedCheckpoint();
            MpcDropFiles(dropTargetMpc, canvasPos.x, canvasPos.y, mpcDropPaths);
            gPatchDirty = true;
         }
         if (dropTargetVmpc != nullptr && !vmpcDropPaths.empty())
         {
            ensureDroppedCheckpoint();
            VmpcDropFiles(dropTargetVmpc, canvasPos.x, canvasPos.y, vmpcDropPaths);
            gPatchDirty = true;
         }
         if (!pendingAudioDropPaths.empty())
         {
            gAudioDropPicker.justOpened = true;
            gAudioDropPicker.canvasPos = canvasPos;
            gAudioDropPicker.screenPos = gDropPos;
            gAudioDropPicker.paths = std::move(pendingAudioDropPaths);
            // One file plays straight away (v0.6 2.2: drop = sound in one step). The list still opens,
            // now as "load into ... instead". Several files wait for the pick, as before.
            gAudioDropPicker.autoNodes.clear();
            if (gAudioDropPicker.paths.size() == 1)
               gAudioDropPicker.autoNodes = SpawnAudioDropNodes("Audio File", "Modulators", gAudioDropPicker.paths, canvasPos);
         }
         gDroppedFiles.clear();
      }}
}
