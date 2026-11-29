#include "ParamTable.h"
#include "Modulation.h"

#include <algorithm>
#include <sstream>
#include <unordered_map>

namespace Field
{
   const ParamEntry* ParamTable::Find(const std::string& name) const
   {
      for (const auto& p : mParams)
      {
         if (p.name == name)
            return &p;
      }
      return nullptr;
   }

   ParamEntry* ParamTable::Find(const std::string& name)
   {
      for (auto& p : mParams)
      {
         if (p.name == name)
            return &p;
      }
      return nullptr;
   }

   const ParamEntry* ParamTable::FindById(int id) const
   {
      for (const auto& p : mParams)
      {
         if (p.id == id)
            return &p;
      }
      return nullptr;
   }

   void ParamTable::Reconcile(const std::vector<DeclaredParam>& declared, int nodeIndex, std::string& outNotice)
   {
      outNotice.clear();
      std::vector<std::string> droppedModNames;

      std::unordered_map<std::string, const DeclaredParam*> newDeclMap;
      for (const auto& d : declared)
      {
         newDeclMap[d.name] = &d;
      }

      // 1. Mark undeclared params and clean up modulation/expression bindings
      for (auto& p : mParams)
      {
         if (p.isDeclared && newDeclMap.find(p.name) == newDeclMap.end())
         {
            p.isDeclared = false;
            if (nodeIndex >= 0)
            {
               const int paramIndex = kDeclaredParamIndexBase + p.id;
               if (Modulation::Instance().IsModulated(nodeIndex, paramIndex))
               {
                  Modulation::Instance().Unbind(nodeIndex, paramIndex);
                  droppedModNames.push_back(p.name);
               }
               if (Modulation::Instance().HasExpression(nodeIndex, paramIndex))
               {
                  Modulation::Instance().ClearExpression(nodeIndex, paramIndex);
               }
            }
         }
      }

      if (!droppedModNames.empty())
      {
         outNotice = "Dropped modulation on deleted/renamed param";
         if (droppedModNames.size() == 1)
         {
            outNotice += " '" + droppedModNames[0] + "'";
         }
         else
         {
            outNotice += "s: ";
            for (size_t i = 0; i < droppedModNames.size(); ++i)
            {
               if (i > 0) outNotice += ", ";
               outNotice += "'" + droppedModNames[i] + "'";
            }
         }
      }

      // 2. Add or update declared params
      for (const auto& d : declared)
      {
         ParamEntry* existing = Find(d.name);
         if (existing != nullptr)
         {
            existing->isDeclared = true;
            existing->defaultValue = (float)d.defaultValue;
            existing->minValue = (float)d.minValue;
            existing->maxValue = (float)d.maxValue;

            // Clamp modulation range if modulated
            const int paramIndex = kDeclaredParamIndexBase + existing->id;
            if (nodeIndex >= 0 && Modulation::Instance().IsModulated(nodeIndex, paramIndex))
            {
               Modulation::Source src = Modulation::Instance().ModulatorFor(nodeIndex, paramIndex);
               if (src.hasRange)
               {
                  float clampedLo = std::max(existing->minValue, std::min(existing->maxValue, src.lo));
                  float clampedHi = std::max(existing->minValue, std::min(existing->maxValue, src.hi));
                  if (clampedLo != src.lo || clampedHi != src.hi)
                  {
                     Modulation::Instance().SetRange(nodeIndex, paramIndex, clampedLo, clampedHi);
                  }
               }
            }
         }
         else
         {
            int id = 0;
            auto it = mParamIdByName.find(d.name);
            if (it != mParamIdByName.end())
            {
               id = it->second;
            }
            else
            {
               id = AllocateId();
               mParamIdByName[d.name] = id;
            }
            if (id >= mNextParamId)
            {
               mNextParamId = id + 1;
            }

            ParamEntry entry;
            entry.id = id;
            entry.name = d.name;
            entry.value = (float)d.defaultValue;
            entry.defaultValue = (float)d.defaultValue;
            entry.minValue = (float)d.minValue;
            entry.maxValue = (float)d.maxValue;
            entry.isDeclared = true;
            mParams.push_back(entry);
         }
      }

      // 3. Sliders draw in mParams order: keep declared params in the order the code
      // declares them (a patch saved before the param map kept order loads them
      // alphabetically), undeclared leftovers after.
      std::unordered_map<std::string, size_t> declOrder;
      for (size_t i = 0; i < declared.size(); ++i) declOrder.emplace(declared[i].name, i);
      std::stable_sort(mParams.begin(), mParams.end(), [&](const ParamEntry& a, const ParamEntry& b)
      {
         const auto ia = declOrder.find(a.name), ib = declOrder.find(b.name);
         const size_t ka = (a.isDeclared && ia != declOrder.end()) ? ia->second : declared.size();
         const size_t kb = (b.isDeclared && ib != declOrder.end()) ? ib->second : declared.size();
         return ka < kb;
      });
   }

   void ParamTable::ResetDeclaredToDefaults()
   {
      for (auto& p : mParams)
      {
         if (p.isDeclared)
            p.value = p.defaultValue;
      }
   }

   // Ids are never reused while there is room, so a binding saved against a
   // deleted param can't latch onto a new one. Once the counter runs out,
   // take the lowest id no declared param holds, and drop the undeclared
   // name that last had it.
   int ParamTable::AllocateId()
   {
      auto idInUse = [this](int id) {
         if (FindById(id) != nullptr)
            return true;
         for (const auto& kv : mParamIdByName)
         {
            if (kv.second == id)
               return true;
         }
         return false;
      };
      while (mNextParamId >= 1 && mNextParamId <= kMaxParamId)
      {
         const int id = mNextParamId++;
         if (!idInUse(id))
            return id;
      }
      for (int id = 1; id <= kMaxParamId; ++id)
      {
         const ParamEntry* holder = FindById(id);
         if (holder != nullptr && holder->isDeclared)
            continue;
         mParams.erase(std::remove_if(mParams.begin(), mParams.end(),
                                      [id](const ParamEntry& p) { return p.id == id; }),
                       mParams.end());
         for (auto it = mParamIdByName.begin(); it != mParamIdByName.end();)
         {
            if (it->second == id)
               it = mParamIdByName.erase(it);
            else
               ++it;
         }
         return id;
      }
      // Unreachable in practice: FieldIR refuses more than 128 params.
      return kMaxParamId;
   }

   std::string ParamTable::SerializeParamMap() const
   {
      // Knob order first: loading rebuilds mParams in the order written here, so writing
      // the std::map (alphabetical) order would reorder a node's knobs on every reload
      // and undo. Names kept only for id stability (no live entry) follow.
      std::string s;
      bool first = true;
      auto emit = [&](const std::string& name, int id)
      {
         if (!first) s += ",";
         first = false;
         s += name + ":" + std::to_string(id);
      };
      for (const auto& p : mParams)
      {
         auto it = mParamIdByName.find(p.name);
         if (it != mParamIdByName.end()) emit(it->first, it->second);
      }
      for (const auto& kv : mParamIdByName)
      {
         if (!Find(kv.first)) emit(kv.first, kv.second);
      }
      return s;
   }

   void ParamTable::DeserializeParamMap(const std::string& str)
   {
      mParamIdByName.clear();
      if (str.empty()) return;
      std::istringstream ss(str);
      std::string token;
      while (std::getline(ss, token, ','))
      {
         size_t colon = token.find(':');
         if (colon != std::string::npos)
         {
            std::string name = token.substr(0, colon);
            int id = std::atoi(token.substr(colon + 1).c_str());
            bool idTaken = false;
            for (const auto& kv : mParamIdByName)
            {
               if (kv.second == id && kv.first != name)
                  idTaken = true;
            }
            if (!name.empty() && id > 0 && id <= kMaxParamId && !idTaken)
            {
               mParamIdByName[name] = id;
               if (id >= mNextParamId)
                  mNextParamId = id + 1;
               if (!Find(name))
               {
                  ParamEntry pe;
                  pe.id = id;
                  pe.name = name;
                  pe.isDeclared = false;
                  mParams.push_back(pe);
               }
            }
         }
      }
   }

   void ParamTable::VisitParams(ParamVisitor& v)
   {
      v.Int("field_nextParamId", mNextParamId);
      if (mNextParamId < 1 || mNextParamId > kMaxParamId + 1)
         mNextParamId = 1;
      std::string mapStr = SerializeParamMap();
      v.Text("field_paramMap", mapStr);
      if (!mapStr.empty())
      {
         DeserializeParamMap(mapStr);
      }

      for (auto& p : mParams)
      {
         std::string key = "p." + p.name;
         v.Float(key.c_str(), p.value);
      }
   }

   std::map<std::string, float> ParamTable::ValueMap() const
   {
      std::map<std::string, float> res;
      for (const auto& p : mParams)
      {
         if (p.isDeclared)
         {
            res[p.name] = p.value;
         }
      }
      return res;
   }
}
