// Undo and redo keep the nodes they do not change. A step used to rebuild
// every node from its saved settings, so undoing a moved slider also emptied
// a running simulation, stopped a loop, cut the sound and restarted every
// recording being made anywhere in the patch. Now a node that is in both the
// live graph and the state being restored is the same object before and after;
// only what the step changed is written into it, or made again.
#include "app/AppShared.h"

namespace app
{
   namespace
   {
      struct KeptNode
      {
         GraphNode gn;
         // Settings that differ from the state being restored; loaded in place.
         std::vector<std::pair<std::string, std::string>> changed;
      };
      std::map<int, KeptNode> sKept; // by the index the restored state gives the node
      std::map<int, std::map<int, NodeViewport>::node_type> sKeptViewports;

      // Nodes removed in this session whose picture, motion or half-made take
      // is not a setting, held so that undoing the removal brings back that
      // very node. They do not cook and are in no audio topology, so they cost
      // memory only, and few of them for a short time.
      struct RemovedNode
      {
         GraphNode gn;
         double removedAt = 0.0;
      };
      std::deque<RemovedNode> sRemoved;
      constexpr size_t kMaxRemoved = 12;
      constexpr double kRemovedSeconds = 300.0;

      bool HoldsLiveState(const std::string& typeName)
      {
         static const std::set<std::string> kTypes = {
            // pictures and motion that build up frame by frame
            "Feedback", "Feedback 3D", "Trails", "Point Trails", "Reaction Diffusion", "Fluid", "Time Machine",
            "Particle System", "Cloth", "Liquid", "Sand", "Smoke", "Rigid Bodies", "Walker", "FieldPixel",
            "Field Element", "Field Primitive", "Bouncing Balls",
            // recorders that may be in the middle of a take, and the Looper's own layers
            "Note Capturer", "Draw", "Macro XY", "Resynthesize", "CV Recorder", "Looper", "Sampler", "Slicer",
            "Granular", "PaulStretch", "Molder", "Grain Molder",
            // models that are still learning
            "Predictive Notes", "Predictive Rhythm", "Predictive Modulator", "Predictive Velocity",
            "Predictive Quantize", "Predictive Coloring",
         };
         return kTypes.count(typeName) != 0;
      }

      void Retire(GraphNode& gn)
      {
         gRetiredNodes.push_back({ std::move(gn.node), AudioEngine::Instance().CurrentGeneration() });
      }

      // Unplugs everything `gn` listens to. The mirror of DisconnectAllTo,
      // which unplugs everything that listens to a node.
      void ClearInputs(GraphNode& gn)
      {
         INode* node = gn.node.get();
         if (auto* render = dynamic_cast<Render3DNode*>(node))
         {
            render->camera = nullptr;
            for (int i = 0; i < Render3DNode::kLightSlots; i++)
               render->lights[i] = nullptr;
         }
         if (auto* setColor = dynamic_cast<SetColorNode*>(node))
            setColor->paletteInput = nullptr;
         for (int slot = 0; slot < kMaxGeometrySlots; slot++)
            if (IGeometrySource** field = node->GeometryInputSlot(slot))
               *field = nullptr;
         for (int slot = 0, n = node->ModulatorInputCount(); slot < n; slot++)
            if (IModulator** field = node->ModulatorInputSlot(slot))
               *field = nullptr;
         for (int slot = 0, n = InputCountFor(gn); slot < n; slot++)
            if (ImageCable* cable = CableFor(gn, slot))
               cable->Disconnect();
         for (int slot = 0; slot < kMaxAudioSlots; slot++)
            if (AudioCable* cable = node->AudioInputSlot(slot))
               cable->Disconnect();
         for (int slot = 0; slot < kMaxNoteSlots; slot++)
            if (NoteCable* cable = node->NoteInputSlot(slot))
               cable->Disconnect();
      }

      using Params = std::vector<std::pair<std::string, std::string>>;

      // Whether `node`, whose settings are `have`, can become the node that has
      // `want` without being made again; `changed` gets what to load. A changed
      // text is usually a file, code or a document that is only read when a
      // node is made, unless the node says it takes it live.
      bool CanBecome(const INode* node, const Params& have, const Params& want, Params& changed)
      {
         changed.clear();
         if (have.size() != want.size())
            return false;
         for (size_t i = 0; i < have.size(); i++)
         {
            if (have[i].first != want[i].first)
               return false;
            if (have[i].second == want[i].second)
               continue;
            if (want[i].first[0] == 's' && !node->LoadsTextInPlace())
               return false;
            changed.push_back(want[i]);
         }
         return true;
      }
   }

   // Before a step is applied: `live` is the graph as it is now (BuildPatchData),
   // `target` the state about to be restored. Moves every node the two share out
   // of gNodes, so that the rebuild that follows finds it (AdoptLiveNode).
   void SetLiveNodesAside(const Patch::Data& live, const Patch::Data& target)
   {
      ReleaseKeptNodes();
      std::unordered_map<uint64_t, const Patch::NodeRecord*> liveByUid;
      liveByUid.reserve(live.nodes.size());
      for (const Patch::NodeRecord& rec : live.nodes)
         liveByUid.emplace(rec.uid, &rec);

      std::unordered_map<uint64_t, size_t> at;
      at.reserve(gNodes.size());
      for (size_t i = 0; i < gNodes.size(); i++)
         at.emplace(gNodes[i].uid, i);

      std::set<uint64_t> wanted;
      std::vector<bool> taken(gNodes.size(), false);
      for (const Patch::NodeRecord& rec : target.nodes)
      {
         if (rec.uid == 0 || !wanted.insert(rec.uid).second || sKept.count(rec.index) != 0)
            continue;
         KeptNode kept;
         auto liveAt = at.find(rec.uid);
         if (liveAt != at.end())
         {
            GraphNode& gn = gNodes[liveAt->second];
            auto liveRec = liveByUid.find(rec.uid);
            if (taken[liveAt->second] || liveRec == liveByUid.end() || gn.index != rec.index || gn.typeName != rec.typeName ||
                !CanBecome(gn.node.get(), liveRec->second->params, rec.params, kept.changed))
               continue;
            taken[liveAt->second] = true;
            if (auto vp = gNodeViewports.extract(gn.index); !vp.empty())
               sKeptViewports.emplace(rec.index, std::move(vp));
            kept.gn = std::move(gn);
         }
         else
         {
            auto removed = std::find_if(sRemoved.begin(), sRemoved.end(),
                                        [&](const RemovedNode& r) { return r.gn.uid == rec.uid && r.gn.typeName == rec.typeName; });
            if (removed == sRemoved.end())
               continue;
            Params have;
            Patch::SaveParams(removed->gn.node.get(), have);
            if (!CanBecome(removed->gn.node.get(), have, rec.params, kept.changed))
            {
               Retire(removed->gn);
               sRemoved.erase(removed);
               continue;
            }
            kept.gn = std::move(removed->gn);
            sRemoved.erase(removed);
         }
         ClearInputs(kept.gn);
         sKept.emplace(rec.index, std::move(kept));
      }

      // What the step takes away may be brought back by the next one.
      for (size_t i = 0; i < gNodes.size(); i++)
         if (!taken[i] && wanted.count(gNodes[i].uid) == 0)
            KeepRemovedNode(gNodes[i]);
      gNodes.erase(std::remove_if(gNodes.begin(), gNodes.end(), [](const GraphNode& gn) { return gn.node == nullptr; }), gNodes.end());
      InvalidateNodeByUid();
      // Which nodes sit in a Group follows from where they are, and a step can
      // move either: read it again from the restored layout.
      gGroupMembers.clear();
   }

   // The kept node for `rec`, back in gNodes with the step's settings loaded, or null if it has to be made.
   GraphNode* AdoptLiveNode(const Patch::NodeRecord& rec)
   {
      auto it = sKept.find(rec.index);
      if (it == sKept.end())
         return nullptr;
      GraphNode gn = std::move(it->second.gn);
      const Params changed = std::move(it->second.changed);
      sKept.erase(it);

      gn.index = rec.index;
      gn.spawnX = gn.liveX = rec.x;
      gn.spawnY = gn.liveY = rec.y;
      gn.needsPosition = true;
      gn.noGroupAdoptUntilMoved = false;
      if (!changed.empty())
         Patch::LoadParams(gn.node.get(), changed);
      gNodes.push_back(std::move(gn));
      NoteNodeAppended();
      if (auto vp = sKeptViewports.find(rec.index); vp != sKeptViewports.end())
      {
         gNodeViewports.insert(std::move(vp->second));
         sKeptViewports.erase(vp);
      }
      return &gNodes.back();
   }

   // After the rebuild: nothing should be left, and what is must not outlive it.
   void ReleaseKeptNodes()
   {
      for (auto& [index, kept] : sKept)
         Retire(kept.gn);
      sKept.clear();
      for (auto& [index, vp] : sKeptViewports)
         gRetiredViewports.push_back(std::move(vp));
      sKeptViewports.clear();
   }

   // Takes ownership of a node leaving the graph if undoing that should bring
   // back this very one. False leaves `gn` alone, for the caller to retire.
   bool KeepRemovedNode(GraphNode& gn)
   {
      if (gn.uid == 0 || !HoldsLiveState(gn.typeName))
         return false;
      ClearInputs(gn);
      sRemoved.push_back({ std::move(gn), glfwGetTime() });
      while (sRemoved.size() > kMaxRemoved)
      {
         Retire(sRemoved.front().gn);
         sRemoved.pop_front();
      }
      return true;
   }

   // Once a frame: nodes nobody has asked back for a while give their memory up.
   void TickRemovedNodes()
   {
      const double now = glfwGetTime();
      while (!sRemoved.empty() && now - sRemoved.front().removedAt > kRemovedSeconds)
      {
         Retire(sRemoved.front().gn);
         sRemoved.pop_front();
      }
   }

   // Another document: its undo can never ask for these.
   void DropRemovedNodes()
   {
      for (RemovedNode& r : sRemoved)
         Retire(r.gn);
      sRemoved.clear();
   }

   size_t RemovedNodeCount() { return sRemoved.size(); }
}
