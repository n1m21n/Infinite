// See NodePreviewStage.h. Nodes are named by their picture's file stem (the node's name with '_' for the rest).
#include "app/panels/NodePreviewStage.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <stb_image_write.h>

#include "app/AppShared.h"
#include "platform/AppPaths.h"

namespace app
{
   namespace
   {
      namespace fs = std::filesystem;

      constexpr int kRate = 44100;   // sample rate of the sample sound
      constexpr float kTau = 6.2831853f;

      // ------------------------------------------------------------------ sample sound, phrase, model

      void Put(std::ofstream& f, uint32_t v, int bytes, bool bigEndian = false)
      {
         for (int i = 0; i < bytes; i++)
            f.put((char)((v >> (8 * (bigEndian ? bytes - 1 - i : i))) & 0xff));
      }

      // Eight plucked notes, so a waveform display has visible hits and decays.
      void WriteSound(const std::string& path)
      {
         const float notes[] = { 220.0f, 261.6f, 329.6f, 440.0f, 392.0f, 329.6f, 293.7f, 220.0f };
         const int each = kRate / 4;
         std::ofstream f(AppPaths::FsPath(path), std::ios::binary);
         const uint32_t data = (uint32_t)(each * 8 * 2);
         f.write("RIFF", 4); Put(f, 36 + data, 4); f.write("WAVEfmt ", 8); Put(f, 16, 4); Put(f, 1, 2); Put(f, 1, 2);
         Put(f, kRate, 4); Put(f, kRate * 2, 4); Put(f, 2, 2); Put(f, 16, 2); f.write("data", 4); Put(f, data, 4);
         for (int n = 0; n < 8; n++)
            for (int i = 0; i < each; i++)
            {
               const float t = (float)i / (float)kRate, env = std::exp(-t * 14.0f) * std::min(1.0f, t * 400.0f);
               const float s = env * (0.65f * std::sin(kTau * notes[n] * t) + 0.25f * std::sin(kTau * notes[n] * 2.0f * t));
               Put(f, (uint32_t)(uint16_t)(int16_t)(s * 28000.0f), 2);
            }
      }

      void WritePhrase(const std::string& path)
      {
         std::string track;
         const int notes[] = { 60, 64, 67, 72, 71, 67, 65, 69, 72, 69, 67, 64, 62, 65, 67, 60 };
         for (int n : notes)
         {
            const unsigned char on[] = { 0x00, 0x90, (unsigned char)n, 0x64 }, off[] = { 0x60, 0x80, (unsigned char)n, 0x00 };
            track.append((const char*)on, 4);
            track.append((const char*)off, 4);
         }
         const unsigned char end[] = { 0x00, 0xff, 0x2f, 0x00 };
         track.append((const char*)end, 4);
         std::ofstream f(AppPaths::FsPath(path), std::ios::binary);
         f.write("MThd", 4); Put(f, 6, 4, true); Put(f, 0, 2, true); Put(f, 1, 2, true); Put(f, 96, 2, true);
         f.write("MTrk", 4); Put(f, (uint32_t)track.size(), 4, true); f.write(track.data(), (std::streamsize)track.size());
      }

      // A trefoil knot.
      void WriteModel(const std::string& path)
      {
         constexpr int kAlong = 160, kRound = 16;
         std::ofstream f(AppPaths::FsPath(path));
         auto at = [](float t, float* p)
         {
            p[0] = (std::sin(t) + 2.0f * std::sin(2.0f * t)) * 0.3f;
            p[1] = (std::cos(t) - 2.0f * std::cos(2.0f * t)) * 0.3f;
            p[2] = -std::sin(3.0f * t) * 0.3f;
         };
         for (int i = 0; i < kAlong; i++)
         {
            const float t = kTau * (float)i / (float)kAlong;
            float p[3], q[3];
            at(t, p);
            at(t + 0.01f, q);
            float d[3] = { q[0] - p[0], q[1] - p[1], q[2] - p[2] };
            const float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (float& v : d)
               v /= dl;
            float u[3] = { d[1], -d[0], 0.0f };
            const float ul = std::max(1e-4f, std::sqrt(u[0] * u[0] + u[1] * u[1]));
            u[0] /= ul;
            u[1] /= ul;
            const float w[3] = { d[1] * u[2] - d[2] * u[1], d[2] * u[0] - d[0] * u[2], d[0] * u[1] - d[1] * u[0] };
            for (int j = 0; j < kRound; j++)
            {
               const float a = kTau * (float)j / (float)kRound;
               float n[3];
               for (int k = 0; k < 3; k++)
                  n[k] = std::cos(a) * u[k] + std::sin(a) * w[k];
               f << "v " << p[0] + 0.14f * n[0] << ' ' << p[1] + 0.14f * n[1] << ' ' << p[2] + 0.14f * n[2] << "\n";
               f << "vn " << n[0] << ' ' << n[1] << ' ' << n[2] << "\n";
            }
         }
         for (int i = 0; i < kAlong; i++)
            for (int j = 0; j < kRound; j++)
            {
               const int a = i * kRound + j + 1, b = ((i + 1) % kAlong) * kRound + j + 1;
               const int c = ((i + 1) % kAlong) * kRound + (j + 1) % kRound + 1, e = i * kRound + (j + 1) % kRound + 1;
               f << "f " << a << "//" << a << ' ' << e << "//" << e << ' ' << c << "//" << c << ' ' << b << "//" << b << "\n";
            }
      }

      // ------------------------------------------------------------------ staging

      std::string Samples(const std::string& dir) { return dir + "/samples"; }

      bool In(const std::string& stem, std::initializer_list<const char*> list)
      {
         for (const char* s : list)
            if (stem == s)
               return true;
         return false;
      }

      void Set(INode* node, const char* name, const char* value)
      {
         std::vector<std::pair<std::string, std::string>> raw;
         Patch::SaveParams(node, raw);
         for (const auto& kv : raw)
         {
            const size_t sp = kv.first.find(' ');
            if (sp != std::string::npos && kv.first.compare(sp + 1, std::string::npos, name) == 0)
            {
               Patch::LoadParams(node, { { kv.first, value } });
               return;
            }
         }
      }

      // Colour and a three-quarter turn, so a shape reads as a shape.
      void Dress(INode* node, const char* colour = "0.96 0.55 0.28")
      {
         Set(node, "color", colour);
         Set(node, "rotX", "24");
         Set(node, "rotY", "36");
      }

      // Knobs turned where the resting value changes nothing you can see.
      struct Knob
      {
         const char* stem;
         const char* param;
         const char* value;
      };
      const Knob kKnobs[] = {
         { "Quantizer", "div", "3" },
         { "Glide", "glideMs", "120" },
         { "Gate", "holdMs", "250" },
         { "Humanizer", "timingMs", "18" }, { "Humanizer", "velocityPct", "35" },
         { "Note_Transpose", "semitones", "7" },
         { "exposure", "uExposure", "1.1" },
         { "color_adjustments", "uSaturation", "1.9" }, { "color_adjustments", "uContrast", "0.5" },
         { "transform", "uRotation", "18" }, { "transform", "uScale", "0.75" },
         { "fragment", "uDistance", "16" },
         { "convolve", "uSpread", "5" },
         { "Fit", "matchInput", "0" }, { "Fit", "width", "768" }, { "Fit", "height", "432" },
         { "Walker", "speed", "0" },
         { "Plane", "rotX", "62" }, { "Plane", "rotY", "0" }, { "Disc", "rotX", "-60" }, { "Disc", "rotY", "0" },
         { "Text_3D", "rotX", "0" }, { "Text_3D", "rotY", "0" },
         { "Delete", "selectionOnly", "1" },
         { "Forest", "count", "14" }, { "Forest", "size", "2.2" }, { "Forest", "area", "5" }, { "Forest", "detail", "0.35" },
         { "Twist", "amount", "1.4" },
         { "Array", "radial", "1" }, { "Array", "radius", "1.1" }, { "Array", "count", "6" },
         { "Audio_Displacement", "strength", "1.0" }, { "Audio_Displacement", "mode", "2" }, { "Displacement", "strength", "0.35" },
         { "Audio_Color_Ramp", "minBrightness", "0.75" }, { "Audio_Color_Ramp", "gain", "3" },
         { "Volume", "density", "0.9" }, { "Volume", "noiseAmount", "1" }, { "Volume", "color", "0.95 0.95 1" },
         { "Delaunay_Mesh", "rotX", "0" }, { "Delaunay_Mesh", "rotY", "180" },
         { "Mesh_to_Points", "pointSize", "0.06" }, { "Mesh_to_Points", "emission", "0.9" }, { "Mesh_to_Edges", "emission", "0.9" }, { "Mesh_to_Faces", "emission", "0.9" }, { "Mesh_to_Edges", "pointSize", "0.04" }, { "Mesh_to_Faces", "pointSize", "0.07" },
         { "L_System", "radius", "0.06" }, { "L_System", "length", "0.18" }, { "L_System", "color", "0.45 0.78 0.35" },
         { "Point_Trails", "width", "0.012" }, { "Point_Trails", "headColor", "0.96 0.55 0.28" },
         { "Explode", "amount", "0.25" },
         { "Transform", "rotY", "35" }, { "Transform", "rotZ", "20" }, { "Transform", "scaleX", "1.35" },
      };

      // What is plugged into a shading node so its ball is not one flat colour.
      struct Feed
      {
         const char* stem;
         const char* input;
         const char* from;
      };
      const Feed kFeeds[] = {
         { "Shade_Combine", "x", "Shade Noise" }, { "Shade_Combine", "y", "Shade Voronoi" },
         { "Shade_Curves", "colour", "Shade Image" },
         { "Shade_Vector_Math", "a", "Shade Coord" }, { "Shade_Vector_Math", "b", "Shade Noise" },
         { "Shade_Map_Range", "value", "Shade Noise" },
         { "Shade_Separate", "vector", "Shade Coord" },
         { "Shade_Math", "a", "Shade Noise" }, { "Shade_Math", "b", "Shade Voronoi" },
         { "Shade_Mix", "a", "Shade Image" }, { "Shade_Mix", "b", "Shade Voronoi" },
         { "Shade_Ramp", "factor", "Shade Noise" },
         { "Shade_Brick", "vector", "Shade Coord" },
      };

      class Stager
      {
      public:
         Stager(const std::string& dir, std::vector<int>& made) : mDir(dir), mMade(made) {}

         int Spawn(const char* type, const char* category)
         {
            GraphNode* gn = SpawnNode(type, category, -8000.0f, -8000.0f + (float)mMade.size() * 500.0f);
            if (gn == nullptr)
               return -1;
            mMade.push_back(gn->index);
            return gn->index;
         }

         void Wire(int from, int to, int slot)
         {
            std::string ignored;
            if (from >= 0 && to >= 0 && slot >= 0)
               ConnectNodes(from, 0, to, slot, ignored);
         }

         int Slot(int index, const char* label)
         {
            GraphNode* gn = FindNodeByIndex(index);
            if (gn == nullptr)
               return -1;
            for (int slot = 0; slot < InputCountFor(*gn); slot++)
               if (const char* l = gn->node->InputLabel(slot); l != nullptr && strcmp(l, label) == 0)
                  return slot;
            return -1;
         }

         int Picture(const char* file)
         {
            const int index = Spawn("Image Source", "Source");
            if (GraphNode* gn = FindNodeByIndex(index))
               if (auto* image = dynamic_cast<ImageSourceNode*>(gn->node.get()))
                  image->Load(Samples(mDir) + "/" + file);
            return index;
         }

         // A picture that moves, for what only shows movement.
         int Moving()
         {
            const int index = Spawn("Noise", "Source");
            if (GraphNode* gn = FindNodeByIndex(index))
               Set(gn->node.get(), "speed", "2.5");
            return index;
         }

         // The node itself through a Render 3D, for what the small square cannot show (points, edges, fine branches).
         int RenderOf(int source)
         {
            const int render = Spawn("Render 3D", "3D");
            Wire(source, render, 0);
            Frame(render);
            return render;
         }

         void Frame(int render)
         {
            if (GraphNode* gn = FindNodeByIndex(render))
               Set(gn->node.get(), "camDistance", "2.4");
         }

         void Far(INode* render) { Set(render, "camDistance", "3.6"); }
         void Big(INode* dots)
         {
            Set(dots, "pointSize", "0.07");
            Set(dots, "emission", "0.9");
         }

         // A node that only listens gets nothing unless its sound is also being played.
         void Play()
         {
            if (mSynth >= 0)
               Wire(mSynth, Spawn("Audio Out", "Utility"), 0);
         }

         // A render of a knot, for nodes whose own square stays empty.
         int KnotRender()
         {
            const int knot = Dressed(Spawn("Torus Knot", "3D")), render = Spawn("Render 3D", "3D");
            Wire(knot, render, 0);
            Frame(render);
            return render;
         }

         // One shared node per kind of source.
         int Shared(int& cache, const char* type, const char* category)
         {
            if (cache < 0)
               cache = Spawn(type, category);
            return cache;
         }

         int Dressed(int index)
         {
            if (GraphNode* gn = FindNodeByIndex(index))
               Dress(gn->node.get());
            return index;
         }

         int Geometry(const std::string& stem, int slot)
         {
            if (stem == "Point_Trails")
               return Spawn("Particle System", "3D");
            if (stem == "Forest")
               return Spawn("Terrain", "3D");
            if (stem == "Mesh_to_Edges")
               return Dressed(Shared(mCube, "Cube", "3D"));
            if (stem == "Mesh_to_Points")
               return Dressed(Shared(mSphere, "Icosphere", "3D"));
            if (stem == "Delete")   // something selected, so that something is left
            {
               const int select = Spawn("Select", "3D");
               Wire(Dressed(Shared(mSphere, "Icosphere", "3D")), select, 0);
               return select;
            }
            if (stem == "Voronoi_Cells")
               return Spawn("Distribute Points in Grid", "3D");
            if (In(stem, { "Curve_Ops", "Revolve", "Sweep", "Path" }))
               return Dressed(Shared(mCurve, "Curve", "3D"));
            if (In(stem, { "Delaunay_Mesh", "Voronoi_Cells", "Point_Trails", "Points_to_Vertices", "Proximity_Lines" }))
            {
               if (mPoints < 0)
               {
                  mPoints = Spawn("Distribute Points on Faces", "3D");
                  Wire(Dressed(Shared(mSphere, "Icosphere", "3D")), mPoints, 0);
               }
               return mPoints;
            }
            if (In(stem, { "Union", "Difference", "Intersect", "Join_Geometry", "Group_3D", "Switcher_3D" }))
            {
               if (slot == 0)
                  return Dressed(Shared(mCube, "Cube", "3D"));
               if (slot == 1)
               {
                  if (mBall < 0)
                  {
                     mBall = Spawn("Sphere", "3D");
                     if (GraphNode* ball = FindNodeByIndex(mBall))
                     {
                        Dress(ball->node.get(), "0.30 0.72 0.96");
                        Set(ball->node.get(), "posX", "0.55");
                        Set(ball->node.get(), "posY", "0.45");
                     }
                  }
                  return mBall;
               }
               return -1;
            }
            if (In(stem, { "Bevel", "Inset", "Extrude", "Subdivide", "Edit_Mesh", "Solidify", "Screw", "UV_Project", "Smooth", "Select" }))
               return Dressed(Shared(mCube, "Cube", "3D"));
            if (In(stem, { "Explode", "Wireframe", "Decimate", "Triangulate", "Displacement", "Audio_Displacement", "Merge_by_Distance", "Normals", "Distribute_Points_on_Faces",
                           "Instance_on_Points" }))
               return Dressed(Shared(mSphere, "Icosphere", "3D"));
            return Dressed(Shared(mKnot, "Torus Knot", "3D"));
         }

         void Inputs(const std::string& stem, int index)
         {
            GraphNode* first = FindNodeByIndex(index);
            const int inputs = first != nullptr ? InputCountFor(*first) : 0;
            const bool threeD = first != nullptr && first->category == "3D";
            const bool cutOut = In(stem, { "alpha_invert", "show_alpha", "premultiply", "dropshadow", "outerglow", "opacity", "set_alpha",
                                           "alpha_levels", "Remove_Background" });
            for (int slot = 0; slot < inputs; slot++)
            {
               GraphNode* target = FindNodeByIndex(index);
               if (target == nullptr)
                  return;
               const char* label = target->node->InputLabel(slot);
               if (AudioCable* audio = target->node->AudioInputSlot(slot))
               {
                  if (!audio->IsConnected() && slot == 0)
                     Wire(Shared(mSynth, "Wavetable", "Synths"), index, slot);
               }
               else if (NoteCable* note = target->node->NoteInputSlot(slot))
               {
                  if (!note->IsConnected() && slot == 0)
                     Wire(Shared(mNotes, "Note Sequencer", "Notes"), index, slot);
               }
               else if (IGeometrySource** geo = target->node->GeometryInputSlot(slot))
               {
                  // Colliders, winds and profiles beyond the first are left open unless the node needs them.
                  if (*geo == nullptr && (slot == 0 || label == nullptr || strncmp(label, "geo", 3) == 0 || strcmp(label, "shape") == 0 || strcmp(label, "path") == 0))
                     Wire(Geometry(stem, slot), index, slot);
               }
               else if (IModulator** mod = target->node->ModulatorInputSlot(slot))
               {
                  if (*mod == nullptr && slot == 0)
                     Wire(Shared(mEnvelope, "LFO", "Modulators"), index, slot);
               }
               else if (ImageCable* image = CableFor(*target, slot))
               {
                  // A 3D primitive's own texture is optional and only hides its shape.
                  const bool shaped = stem == "Displacement";   // its texture is what moves the surface
                  if (image->IsConnected() || (threeD && !shaped && label != nullptr && strcmp(label, "texture") == 0) || (label != nullptr && strcmp(label, "mask") == 0))
                     continue;
                  if (shaped)
                     Wire(Spawn("Noise", "Source"), index, slot);
                  else if (stem == "Optical_Flow")
                     Wire(Moving(), index, slot);
                  else if (stem == "chroma_key")
                     Wire(Picture("cutout-green.jpg"), index, slot);
                  else if (cutOut && slot == 0)
                     Wire(Picture("cutout.png"), index, slot);
                  else if (slot == 0)
                     Wire(Picture("art.jpg"), index, slot);
                  else if (slot == 1)
                     Wire(Picture("art-2.jpg"), index, slot);
               }
            }
         }

         // A shading node draws nothing itself: put it on a ball and show the render.
         int Shade(const std::string& stem, int index)
         {
            GraphNode* gn = FindNodeByIndex(index);
            auto* shade = gn != nullptr ? dynamic_cast<ShadeNode*>(gn->node.get()) : nullptr;
            if (shade == nullptr)
               return -1;
            if (stem == "Shade_Image")
               Wire(Picture("art.jpg"), index, Slot(index, "image"));
            const bool colour = shade->IsColour();
            for (const Feed& f : kFeeds)
               if (stem == f.stem)
               {
                  const int from = Spawn(f.from, "Shader");
                  if (strcmp(f.from, "Shade Image") == 0)
                     Wire(Picture("art.jpg"), from, Slot(from, "image"));
                  Wire(from, index, Slot(index, f.input));
               }
            int tail = index;
            const bool direct = In(stem, { "Shade_Bump", "Shade_Normal_Map", "Shade_Map_Range", "Shade_Separate", "Shade_Fresnel", "Shade_Layer_Weight", "Shade_Math" });
            if (In(stem, { "Shade_Coord", "Shade_Mapping", "Shade_Geometry" }) || (!colour && !direct))
            {
               tail = Spawn("Shade Checker", "Shader");
               Wire(index, tail, Slot(tail, "vector"));
            }
            const int material = Spawn("Material", "3D");
            const int ball = Spawn("Sphere", "3D");
            const int render = Spawn("Render 3D", "3D");
            Wire(ball, material, 0);
            Wire(tail, material, Slot(material, "field"));
            Wire(material, render, 0);
            Frame(render);
            return render;
         }

         void Load(const std::string& stem, INode* node)
         {
            const std::string sound = Samples(mDir) + "/pluck.wav";
            if (auto* n = dynamic_cast<ImageSourceNode*>(node))
               n->Load(Samples(mDir) + "/art.jpg");
            if (auto* n = dynamic_cast<SlideshowNode*>(node))
               n->LoadFolder(Samples(mDir));
            if (auto* n = dynamic_cast<ModelSourceNode*>(node))
               n->Load(Samples(mDir) + "/knot.obj");
            if (auto* n = dynamic_cast<SamplerNode*>(node))
               n->LoadFile(sound);
            if (auto* n = dynamic_cast<GranularNode*>(node))
               n->LoadFile(sound);
            if (auto* n = dynamic_cast<GrainMolderNode*>(node))
               n->LoadFile(sound);
            if (auto* n = dynamic_cast<MolderNode*>(node))
               n->LoadFile(sound);
            if (auto* n = dynamic_cast<PaulStretchNode*>(node))
               n->LoadFile(sound);
            if (auto* n = dynamic_cast<SlicerNode*>(node))
               n->LoadFile(sound);
            if (auto* n = dynamic_cast<PartialsNode*>(node))
               n->LoadFile(0, sound);
            if (auto* n = dynamic_cast<DrumSequencerNode*>(node))
               for (int lane = 0; lane < DrumSequencerNode::kNumLanes; lane++)
                  n->LoadFileToLane(lane, sound);
            if (dynamic_cast<IGeometrySource*>(node) != nullptr && node->GeometryInputSlot(0) == nullptr)
               Dress(node);
            if (auto* n = dynamic_cast<AudioFileNode*>(node))
               n->Open(sound);
            if (auto* n = dynamic_cast<MpcNode*>(node))
               for (int pad = 0; pad < 8; pad++)
                  n->LoadPad(pad, sound);
            if (stem == "Delaunay_Mesh")
               Dress(node);
            if (auto* n = dynamic_cast<MidiFileNode*>(node))
               n->LoadFile(Samples(mDir) + "/phrase.mid");
            for (const Knob& k : kKnobs)
               if (stem == k.stem)
                  Set(node, k.param, k.value);
         }

      private:
         const std::string& mDir;
         std::vector<int>& mMade;
         int mSynth = -1, mNotes = -1, mEnvelope = -1, mCurve = -1, mPoints = -1, mSphere = -1, mCube = -1, mBall = -1, mKnot = -1;
      };
   }

   void PreviewStageAssets(const std::string& dir)
   {
      const std::string samples = Samples(dir);
      AppPaths::EnsureDir(samples);
      // The pictures every image node is shown on: all from one piece of the owner's, website/assets/museum/21.jpg.
      for (const char* name : { "art.jpg", "art-2.jpg", "cutout.png", "cutout-green.jpg" })
      {
         std::error_code ec;
         std::filesystem::copy_file(AppPaths::FsPath(BundledResourcePath((std::string("previews/") + name).c_str())),
                                    AppPaths::FsPath(samples + "/" + name), std::filesystem::copy_options::overwrite_existing, ec);
      }
      WriteSound(samples + "/pluck.wav");
      WritePhrase(samples + "/phrase.mid");
      WriteModel(samples + "/knot.obj");
   }

   void PreviewStage(const std::string& dir, const std::string& stem, int index, std::vector<int>& made, int& standIn)
   {
      standIn = -1;
      Stager stage(dir, made);
      if (stem.rfind("Shade_", 0) == 0)
         standIn = stage.Shade(stem, index);
      else
         stage.Inputs(stem, index);
      // The node itself, not its GraphNode: staging adds nodes, which moves the graph's list.
      INode* node = nullptr;
      if (GraphNode* gn = FindNodeByIndex(index))
         node = gn->node.get();
      if (node != nullptr)
      {
         stage.Load(stem, node);
         // Heard by nobody, but a node wired to an output is certain to be processed.
         if (dynamic_cast<IAudioSource*>(node) != nullptr)
            stage.Wire(index, stage.Spawn("Audio Out", "Utility"), 0);
         else if (stem != "Audio_Out")   // a second one would number this one
            stage.Play();
      }
      if (stem == "Video")   // no sample film: show the sample picture where its frames go
         standIn = stage.Picture("art.jpg");
      if (stem == "3D_View")
         standIn = stage.KnotRender();
      if (stem == "Points_to_Vertices")   // its own vertices are too small to see: dots on a ball
      {
         const int dots = stage.Spawn("Mesh to Points", "3D");
         stage.Wire(stage.Dressed(stage.Spawn("Icosphere", "3D")), dots, 0);
         if (GraphNode* gn = FindNodeByIndex(dots))
            stage.Big(gn->node.get());
         standIn = stage.RenderOf(dots);
      }
      if (stem == "Delaunay_Mesh")   // the triangles are the point: draw their edges
      {
         const int wire = stage.Spawn("Wireframe", "3D");
         stage.Wire(index, wire, 0);
         standIn = stage.RenderOf(wire);
      }
      if (stem == "Draw")   // an empty canvas until someone paints on it
         standIn = stage.Picture("art.jpg");
      if (stem == "Scene_2D")   // an empty 2D document: show what stacks into it
         standIn = stage.Picture("art.jpg");
      if (In(stem, { "Mesh_to_Edges", "Mesh_to_Points", "Mesh_to_Faces", "Point_Trails" }))
         standIn = stage.RenderOf(index);
      if (stem == "Point_Trails")   // step back, or the tails fill the picture
         if (GraphNode* gn = FindNodeByIndex(standIn))
            stage.Far(gn->node.get());
   }
}
