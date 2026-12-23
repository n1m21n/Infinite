#include "core/MediaCollect.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

#include "platform/AppPaths.h"

namespace MediaCollect
{
   namespace
   {
      // Param values are stored escaped (Patch.cpp's EscapeLine); a path only ever
      // carries the backslash escape.
      std::string Unescape(const std::string& raw)
      {
         std::string out;
         for (size_t i = 0; i < raw.size(); i++)
         {
            if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\')
               i++;
            out += raw[i];
         }
         return out;
      }

      std::string Escape(const std::string& value)
      {
         std::string out;
         for (char c : value)
         {
            if (c == '\\')
               out += '\\';
            out += c;
         }
         return out;
      }

      std::string Lower(std::string s)
      {
         std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
         return s;
      }

      bool EndsWith(const std::string& s, const std::string& tail)
      {
         return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
      }

      // 0 = nothing there, 1 = file, 2 = folder.
      int Kind(const std::string& path)
      {
         std::error_code ec;
         const std::filesystem::path p = AppPaths::FsPath(path);
         if (std::filesystem::is_directory(p, ec))
            return 2;
         if (std::filesystem::is_regular_file(p, ec))
            return 1;
         return 0;
      }

      // Lexically normal form used to tell "the same file twice" from "two files with one name".
      std::string Identity(const std::string& path)
      {
         std::error_code ec;
         std::filesystem::path p = std::filesystem::weakly_canonical(AppPaths::FsPath(path), ec);
         if (ec)
            p = AppPaths::FsPath(path).lexically_normal();
         std::string s = p.generic_u8string();
#ifdef _WIN32
         s = Lower(s);
#endif
         return s;
      }

      std::string BaseName(const std::string& path)
      {
         std::string p = path;
         while (!p.empty() && (p.back() == '/' || p.back() == '\\'))
            p.pop_back();
         const size_t slash = p.find_last_of("/\\");
         return slash == std::string::npos ? p : p.substr(slash + 1);
      }

      // "kick.wav" -> "kick-2.wav"; a folder or a name with no dot gets "-2" at the end.
      std::string Numbered(const std::string& name, int n, bool isFolder)
      {
         const size_t dot = isFolder ? std::string::npos : name.find_last_of('.');
         const std::string suffix = "-" + std::to_string(n);
         if (dot == std::string::npos || dot == 0)
            return name + suffix;
         return name.substr(0, dot) + suffix + name.substr(dot);
      }

      // One word of a 2D View's document (Scene2DNode::EscapeToken): "-" is empty, \\s a space.
      std::string TokenToPath(const std::string& t)
      {
         if (t == "-")
            return std::string();
         std::string out;
         for (size_t i = 0; i < t.size(); i++)
         {
            if (t[i] != '\\' || i + 1 >= t.size())
               out += t[i];
            else
            {
               const char c = t[++i];
               out += c == 's' ? ' ' : c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c;
            }
         }
         return out;
      }

      std::string PathToToken(const std::string& s)
      {
         std::string out;
         for (char c : s)
         {
            if (c == '\\') out += "\\\\";
            else if (c == ' ') out += "\\s";
            else if (c == '\t') out += "\\t";
            else out += c;
         }
         return out.empty() ? "-" : out;
      }

      // Hands `visit` every file path a 2D View's document holds: bitmap fills (fillx, shape, vshape) and lookup
      // tables (adjfile, efffile). True from `visit` = the path was changed. `raw` is the param as stored.
      template <typename F>
      void VisitDocument(std::string& raw, F visit)
      {
         std::string text;
         for (size_t i = 0; i < raw.size(); i++)
            if (raw[i] == '\\' && i + 1 < raw.size())
               text += raw[++i] == 'n' ? '\n' : raw[i];
            else
               text += raw[i];
         std::string out;
         bool changed = false;
         for (size_t at = 0; at < text.size();)
         {
            const size_t end = std::min(text.find('\n', at), text.size());
            std::string line = text.substr(at, end - at);
            at = end + 1;
            const std::string word = line.substr(0, line.find(' '));
            const int skip = word == "adjfile" ? 2 : word == "efffile" ? 3 : 0;
            if (skip > 0)
            {
               size_t p = 0;
               for (int k = 0; k < skip && p != std::string::npos; k++)
                  p = line.find(' ', p == 0 ? 0 : p + 1);
               if (p != std::string::npos)
                  if (std::string path = line.substr(p + 1); visit(path))
                  {
                     line = line.substr(0, p + 1) + path;
                     changed = true;
                  }
            }
            else if (word == "fillx" || word == "shape" || word == "vshape")
            {
               std::string built;
               for (size_t p = 0; p <= line.size();)
               {
                  const size_t e = std::min(line.find(' ', p), line.size());
                  std::string token = line.substr(p, e - p);
                  // Everything else on these lines is a number, "-" or svg path data (which has escaped spaces).
                  if (token.size() > 2 && token.find_first_of("/\\") != std::string::npos)
                     if (std::string path = TokenToPath(token); visit(path))
                     {
                        token = PathToToken(path);
                        changed = true;
                     }
                  built += (p == 0 ? "" : " ") + token;
                  p = e + 1;
               }
               line = built;
            }
            out += line + "\n";
         }
         if (!changed)
            return;
         raw.clear();
         for (char c : out)
            if (c == '\\') raw += "\\\\";
            else if (c == '\n') raw += "\\n";
            else raw += c;
      }

      bool IsDocument(const Patch::NodeRecord& node, const std::string& key)
      {
         return key == "s doc" && node.typeName == "Scene 2D";
      }

      // The files a .gltf keeps beside it (its "uri" entries that are not data), relative to it.
      std::vector<std::string> GltfSidecars(const std::string& path)
      {
         std::vector<std::string> out;
         if (!EndsWith(Lower(path), ".gltf"))
            return out;
         std::ifstream in(AppPaths::FsPath(path), std::ios::binary);
         const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
         for (size_t at = text.find("\"uri\""); at != std::string::npos; at = text.find("\"uri\"", at + 5))
         {
            const size_t open = text.find('"', text.find(':', at + 5));
            const size_t close = open == std::string::npos ? open : text.find('"', open + 1);
            if (close == std::string::npos)
               break;
            std::string uri;
            for (size_t i = open + 1; i < close; i++)
               if (text[i] == '%' && i + 2 < close && std::isxdigit((unsigned char)text[i + 1]) && std::isxdigit((unsigned char)text[i + 2]))
               {
                  uri += (char)std::stoi(text.substr(i + 1, 2), nullptr, 16);
                  i += 2;
               }
               else if (text[i] != '\\')
                  uri += text[i];
            // Inside the model's own folder only: "../" would land outside the packed one.
            if (uri.rfind("data:", 0) != 0 && IsRelative(uri) && uri.find("..") == std::string::npos)
               out.push_back(uri);
         }
         return out;
      }

      std::string JoinDir(const std::string& dir, const std::string& rel)
      {
         if (dir.empty())
            return rel;
         const char last = dir.back();
         return (last == '/' || last == '\\') ? dir + rel : dir + "/" + rel;
      }
   }

   bool IsMediaKey(const std::string& paramKey)
   {
      if (paramKey.size() < 3 || paramKey.compare(0, 2, "s ") != 0)
         return false;
      const std::string name = Lower(paramKey.substr(2));
      // Where the app writes, not what it reads.
      if (name.find("record") != std::string::npos || name.find("export") != std::string::npos)
         return false;
      return EndsWith(name, "path") || EndsWith(name, "file") || name == "folder" || name == "pathb";
   }

   bool IsRelative(const std::string& path)
   {
      if (path.empty())
         return false;
      const char c = path[0];
      if (c == '/' || c == '\\' || c == '~' || c == '@')
         return false;
      if (path.size() >= 2 && std::isalpha((unsigned char)c) && path[1] == ':')
         return false;
      return path.find("://") == std::string::npos;
   }

   std::vector<Item> Plan(Patch::Data& data, const std::string& mediaDir)
   {
      std::vector<Item> items, extra;
      std::map<std::string, size_t> byIdentity;   // source identity -> first item
      std::set<std::string> takenNames;           // lower-case dest names already used
      // `sure`: the key says it is a file, so one that is not there is reported. True = `source` became the new path.
      const auto take = [&](size_t n, std::string& source, bool sure) -> bool
      {
         if (source.empty() || IsRelative(source) || source[0] == '@' || source.find("://") != std::string::npos)
            return false;
         const int kind = Kind(source);
         if (kind == 0)
         {
            // Only something shaped like a file path counts as missing (Gesture's
            // points never contain a separator).
            if (!sure || source.find_first_of("/\\") == std::string::npos)
               return false;
            Item item;
            item.source = source;
            item.state = State::Missing;
            item.node = (int)n;
            items.push_back(item);
            return false;
         }

         Item item;
         item.source = source;
         item.isFolder = kind == 2;
         item.node = (int)n;
         const std::string id = Identity(source);
         auto seen = byIdentity.find(id);
         if (seen != byIdentity.end())
         {
            item.dest = items[seen->second].dest;
            item.state = State::Duplicate;
         }
         else
         {
            const std::string base = BaseName(source);
            std::string name = base;
            for (int k = 2; takenNames.count(Lower(name)) != 0; k++)
               name = Numbered(base, k, item.isFolder);
            takenNames.insert(Lower(name));
            const std::vector<std::string> beside = kind == 1 ? GltfSidecars(source) : std::vector<std::string>();
            // Files beside a .gltf keep their own names, so it gets a folder of its own.
            const std::string dir = beside.empty() ? mediaDir : mediaDir + "/" + name + " files";
            item.dest = dir + "/" + (beside.empty() ? name : base);
            byIdentity[id] = items.size();
            const size_t slash = source.find_last_of("/\\");
            for (const std::string& uri : beside)
            {
               Item part;
               part.source = JoinDir(slash == std::string::npos ? std::string(".") : source.substr(0, slash), uri);
               part.dest = dir + "/" + uri;
               part.state = Kind(part.source) == 1 ? State::Copy : State::Missing;
               part.node = (int)n;
               extra.push_back(part);
            }
         }
         source = item.dest;
         items.push_back(item);
         return true;
      };
      for (size_t n = 0; n < data.nodes.size(); n++)
         for (auto& param : data.nodes[n].params)
         {
            if (IsDocument(data.nodes[n], param.first))
               VisitDocument(param.second, [&](std::string& path) { return take(n, path, false); });
            else if (IsMediaKey(param.first))
               if (std::string path = Unescape(param.second); take(n, path, true))
                  param.second = Escape(path);
         }
      items.insert(items.end(), extra.begin(), extra.end());
      return items;
   }

   bool CopyAll(const std::vector<Item>& items, const std::string& patchDir, int& copied, std::string& error)
   {
      copied = 0;
      for (const Item& item : items)
      {
         if (item.state != State::Copy)
            continue;
         const std::filesystem::path to = AppPaths::FsPath(JoinDir(patchDir, item.dest));
         std::error_code ec;
         std::filesystem::create_directories(to.parent_path(), ec);
         const std::filesystem::path from = AppPaths::FsPath(item.source);
         if (std::filesystem::equivalent(from, to, ec))   // second save into the same media folder
            continue;
         ec.clear();
         if (item.isFolder)
            std::filesystem::copy(from, to,
                                  std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
         else
            std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
         if (ec)
         {
            error = BaseName(item.source) + ": " + ec.message();
            return false;
         }
         copied++;
      }
      return true;
   }

   void ResolveRelative(Patch::Data& data, const std::string& patchDir)
   {
      if (patchDir.empty())
         return;
      for (Patch::NodeRecord& node : data.nodes)
         for (auto& param : node.params)
         {
            if (IsDocument(node, param.first))
               VisitDocument(param.second, [&](std::string& path)
               {
                  const std::string full = JoinDir(patchDir, path);
                  if (!IsRelative(path) || Kind(full) != 1)
                     return false;
                  path = AppPaths::FsPath(full).lexically_normal().u8string();
                  return true;
               });
            if (!IsMediaKey(param.first))
               continue;
            const std::string value = Unescape(param.second);
            if (!IsRelative(value))
               continue;
            const std::string full = JoinDir(patchDir, value);
            if (Kind(full) == 0)
               continue;
            param.second = Escape(AppPaths::FsPath(full).lexically_normal().u8string());
         }
   }

   void MakeRelative(Patch::Data& data, const std::string& patchDir, const std::string& mediaDir)
   {
      if (patchDir.empty() || mediaDir.empty())
         return;
      const std::filesystem::path base = AppPaths::FsPath(patchDir).lexically_normal();
      const std::string root = Identity(JoinDir(patchDir, mediaDir)) + "/";
      for (Patch::NodeRecord& node : data.nodes)
         for (auto& param : node.params)
         {
            const auto shorten = [&](std::string& path)
            {
               if (path.empty() || IsRelative(path) || Kind(path) == 0 || Identity(path).compare(0, root.size(), root) != 0)
                  return false;
               const std::filesystem::path rel = AppPaths::FsPath(path).lexically_normal().lexically_relative(base);
               if (rel.empty())
                  return false;
               path = rel.generic_u8string();
               return true;
            };
            if (IsDocument(node, param.first))
               VisitDocument(param.second, shorten);
            else if (IsMediaKey(param.first))
               if (std::string path = Unescape(param.second); shorten(path))
                  param.second = Escape(path);
         }
   }

   std::string MediaDirFor(const std::string& patchPath)
   {
      std::string name = BaseName(patchPath);
      const size_t dot = name.find_last_of('.');
      if (dot != std::string::npos && dot > 0)
         name = name.substr(0, dot);
      return (name.empty() ? std::string("Untitled") : name) + " media";
   }
}
