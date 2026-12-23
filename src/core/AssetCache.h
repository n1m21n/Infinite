#pragma once

#include <filesystem>
#include <functional>
#include <list>
#include <string>
#include <unordered_map>
#include <vector>

// Every cache in the process, so a render that opens its files once can hand their decoded copies back (hundreds of MB
// in a model scene). Main thread, between frames: it drops what Get() returned.
namespace AssetCaches
{
   inline std::vector<std::function<void()>>& All()
   {
      static std::vector<std::function<void()>> all;
      return all;
   }
   inline void ClearAll()
   {
      for (auto& clear : All()) clear();
   }
   // While a job list runs: drops everything but the files the next job opens too, and those as well past `most` bytes.
   inline std::vector<std::function<void(const std::vector<std::string>&, size_t&)>>& Trims()
   {
      static std::vector<std::function<void(const std::vector<std::string>&, size_t&)>> all;
      return all;
   }
   inline void KeepOnly(const std::vector<std::string>& paths, size_t most)
   {
      for (auto& trim : Trims()) trim(paths, most);
   }
}

// Process-wide, path-keyed cache for decoded asset data (image pixels, parsed
// meshes, audio sample buffers). Undo/redo and multi-node delete/spawn
// respawn nodes from scratch, and every respawn re-decodes its source file
// from disk even though the bytes on disk haven't changed - see
// docs/plans/undo-delete-perf-prompt.md Part B. This cache lets a node ask
// "have I already decoded this exact file?" before paying for another decode.
//
// Keyed by path, validated by mtime+size (not a content hash - too expensive
// to be worth it for the case this exists to speed up) so an edit-in-place
// invalidates the entry. Bounded by a byte budget with LRU eviction so a
// session that touches many large assets doesn't grow this without limit.
//
// One AssetCache<T> instance per decoded-value type; nodes share the same
// instance across their whole process lifetime via a function-local static
// (see e.g. ImageSourceNode.cpp's GetImageCache()).
template <typename T>
class AssetCache
{
public:
   // clearable false: a cache other threads read, which ClearAll() leaves alone.
   explicit AssetCache(size_t budgetBytes, bool clearable = true) : mBudgetBytes(budgetBytes)
   {
      if (!clearable) return;
      AssetCaches::All().push_back([this] { Clear(); });
      AssetCaches::Trims().push_back([this](const std::vector<std::string>& paths, size_t& room) { KeepOnly(paths, room); });
   }
   AssetCache(const AssetCache&) = delete;
   AssetCache& operator=(const AssetCache&) = delete;

   void Clear()
   {
      mEntries.clear();
      mLru.clear();
      mTotalBytes = 0;
   }

   void KeepOnly(const std::vector<std::string>& paths, size_t& room)
   {
      for (auto it = mEntries.begin(); it != mEntries.end();)
      {
         bool wanted = false;
         for (const std::string& p : paths) wanted = wanted || it->first == p || it->first.rfind(p + "|", 0) == 0 || it->first.rfind(p + "#", 0) == 0;
         if (wanted && it->second.bytes <= room)
         {
            room -= it->second.bytes;
            ++it;
            continue;
         }
         mTotalBytes -= it->second.bytes;
         mLru.erase(it->second.lruIt);
         it = mEntries.erase(it);
      }
   }

   // Returns the cached value for `path` if present and still valid (mtime
   // and size unchanged since it was cached), else nullptr. The returned
   // pointer is only valid until the next Get()/Put() call on this cache.
   const T* Get(const std::string& path)
   {
      auto it = mEntries.find(path);
      if (it == mEntries.end())
         return nullptr;

      std::error_code ec;
      const auto mtime = std::filesystem::last_write_time(path, ec);
      const auto size = std::filesystem::file_size(path, ec);
      if (ec || mtime != it->second.mtime || size != it->second.size)
      {
         // Stale - drop it rather than serving decoded data for bytes that
         // no longer exist on disk.
         mLru.erase(it->second.lruIt);
         mEntries.erase(it);
         return nullptr;
      }

      mLru.erase(it->second.lruIt);
      mLru.push_front(path);
      it->second.lruIt = mLru.begin();
      return &it->second.value;
   }

   // Stores `value` (decoded from `path`, costing `bytes` towards the
   // budget) and evicts the least-recently-used entries until back under
   // budget. Overwrites any existing entry for the same path.
   void Put(const std::string& path, T value, size_t bytes)
   {
      std::error_code ec;
      const auto mtime = std::filesystem::last_write_time(path, ec);
      const auto size = std::filesystem::file_size(path, ec);
      if (ec)
         return; // file vanished between decode and cache - not cacheable

      auto existing = mEntries.find(path);
      if (existing != mEntries.end())
      {
         mTotalBytes -= existing->second.bytes;
         mLru.erase(existing->second.lruIt);
         mEntries.erase(existing);
      }

      mLru.push_front(path);
      Entry entry{ std::move(value), mtime, size, bytes, mLru.begin() };
      mEntries.emplace(path, std::move(entry));
      mTotalBytes += bytes;

      while (mTotalBytes > mBudgetBytes && !mLru.empty())
      {
         const std::string& lruPath = mLru.back();
         auto lruIt = mEntries.find(lruPath);
         if (lruIt != mEntries.end())
         {
            mTotalBytes -= lruIt->second.bytes;
            mEntries.erase(lruIt);
         }
         mLru.pop_back();
      }
   }

private:
   struct Entry
   {
      T value;
      std::filesystem::file_time_type mtime;
      uintmax_t size = 0;
      size_t bytes = 0;
      std::list<std::string>::iterator lruIt;
   };

   size_t mBudgetBytes;
   size_t mTotalBytes = 0;
   std::unordered_map<std::string, Entry> mEntries;
   std::list<std::string> mLru; // front = most recently used
};
