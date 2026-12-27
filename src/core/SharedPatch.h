#pragma once

#include "Patch.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// A whole patch held in memory by an undo step, with everything two steps have
// in common stored once. A step used to be a full copy, so with 200 of them a
// painting, a long note take or a sculpted mesh was in memory 200 times. Now a
// step costs what it changed: a node's settings are shared with every other
// step in which they are the same, and a long text (a recording, a document)
// is shared even when the node's other settings moved. Main thread only.
class SharedPatch
{
public:
   using Params = std::vector<std::pair<std::string, std::string>>;

   SharedPatch() = default;
   SharedPatch(Patch::Data data)
   {
      mNodes.reserve(data.nodes.size());
      for (Patch::NodeRecord& rec : data.nodes)
         mNodes.push_back(PackNode(std::move(rec.params)));
      mStudio = Text(std::move(data.studio));
      mFieldPages = Text(std::move(data.fieldPages));
      data.studio.clear();
      data.fieldPages.clear();
      mRest = std::move(data);
   }

   operator Patch::Data() const { return Unpack(); }

   Patch::Data Unpack() const
   {
      Patch::Data data = mRest;
      for (size_t i = 0; i < data.nodes.size() && i < mNodes.size(); i++)
      {
         if (mNodes[i] == nullptr)
            continue;
         Params params = mNodes[i]->small;
         for (const auto& [at, text] : mNodes[i]->big)
            params[at].second = *text;
         data.nodes[i].params = std::move(params);
      }
      if (mStudio != nullptr)
         data.studio = *mStudio;
      if (mFieldPages != nullptr)
         data.fieldPages = *mFieldPages;
      return data;
   }

   size_t NodeCount() const { return mRest.nodes.size(); }

   // Bytes of settings held by all steps together, and what separate copies would take. For the size self-test.
   static size_t PooledBytes()
   {
      size_t bytes = 0;
      for (const auto& [hash, held] : TextPool())
         if (auto text = held.lock())
            bytes += text->size();
      for (const auto& [hash, held] : NodePool())
         if (auto node = held.lock())
            for (const auto& [key, value] : node->small)
               bytes += sizeof(std::pair<std::string, std::string>) + key.size() + value.size();
      return bytes;
   }

private:
   using TextRef = std::shared_ptr<const std::string>;
   struct Node
   {
      Params small;                              // every setting, a long text left empty here
      std::vector<std::pair<size_t, TextRef>> big; // ...and held here, by its place in `small`
      bool operator==(const Node& o) const { return small == o.small && big == o.big; }
   };
   using NodeRef = std::shared_ptr<const Node>;

   static constexpr size_t kLongText = 256;

   // Everything alive in some step, by content hash. Weak: a step that goes takes what only it had.
   static std::unordered_multimap<uint64_t, std::weak_ptr<const std::string>>& TextPool()
   {
      static std::unordered_multimap<uint64_t, std::weak_ptr<const std::string>> pool;
      return pool;
   }
   static std::unordered_multimap<uint64_t, std::weak_ptr<const Node>>& NodePool()
   {
      static std::unordered_multimap<uint64_t, std::weak_ptr<const Node>> pool;
      return pool;
   }

   template <typename T>
   static std::shared_ptr<const T> Share(std::unordered_multimap<uint64_t, std::weak_ptr<const T>>& pool, uint64_t hash, T&& value)
   {
      auto range = pool.equal_range(hash);
      for (auto it = range.first; it != range.second;)
      {
         if (auto held = it->second.lock())
         {
            if (*held == value)
               return held;
            ++it;
         }
         else
            it = pool.erase(it);
      }
      auto made = std::make_shared<const T>(std::move(value));
      pool.emplace(hash, made);
      // Drop what no step holds any more once the pool has doubled since the last look.
      static size_t sNextSweep = 1024;
      if (pool.size() > sNextSweep)
      {
         for (auto it = pool.begin(); it != pool.end();)
            it = it->second.expired() ? pool.erase(it) : std::next(it);
         sNextSweep = std::max<size_t>(1024, pool.size() * 2);
      }
      return made;
   }

   static uint64_t Mix(uint64_t a, uint64_t b) { return (a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2))) * 0xff51afd7ed558ccdull; }

   static TextRef Text(std::string&& text)
   {
      if (text.empty())
         return nullptr;
      const uint64_t hash = Mix(std::hash<std::string>()(text), text.size());
      return Share<std::string>(TextPool(), hash, std::move(text));
   }

   static NodeRef PackNode(Params&& params)
   {
      Node node;
      uint64_t hash = params.size();
      const std::hash<std::string> of;
      for (size_t i = 0; i < params.size(); i++)
      {
         hash = Mix(hash, of(params[i].first));
         if (params[i].second.size() >= kLongText)
         {
            TextRef text = Text(std::move(params[i].second));
            hash = Mix(hash, (uint64_t)(uintptr_t)text.get());
            node.big.push_back({ i, std::move(text) });
            params[i].second = std::string();
         }
         else
            hash = Mix(hash, of(params[i].second));
      }
      node.small = std::move(params);
      return Share<Node>(NodePool(), hash, std::move(node));
   }

   Patch::Data mRest; // everything else, the nodes' params left out
   std::vector<NodeRef> mNodes;
   TextRef mStudio;
   TextRef mFieldPages;
};
