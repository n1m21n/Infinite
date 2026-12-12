#include "app/FilePickerModel.h"

// Only the Linux file browser process uses these rules (fnmatch is POSIX).
#if defined(__linux__)

#include "core/I18n.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <fnmatch.h>

namespace app
{
   namespace FilePicker
   {
      namespace
      {
         namespace fs = std::filesystem;

         std::string Lower(std::string s)
         {
            for (char& c : s)
               c = (char)std::tolower((unsigned char)c);
            return s;
         }

         bool Matches(const State& s, const std::string& name)
         {
            if (s.allFiles || s.patterns.empty())
               return true;
            const std::string lower = Lower(name);
            for (const std::string& pat : s.patterns)
               if (pat == "*" || fnmatch(Lower(pat).c_str(), lower.c_str(), 0) == 0)
                  return true;
            return false;
         }

         std::string Home()
         {
            const char* home = std::getenv("HOME");
            return home != nullptr && home[0] == '/' ? std::string(home) : std::string("/");
         }

         std::string Trimmed(std::string s)
         {
            while (!s.empty() && s.back() == ' ')
               s.pop_back();
            return s;
         }
      }

      std::string Join(const std::string& folder, const std::string& name) { return folder == "/" ? "/" + name : folder + "/" + name; }

      std::string ParentOf(const std::string& folder)
      {
         const std::string parent = fs::path(folder).parent_path().string();
         return parent.empty() ? std::string("/") : parent;
      }

      std::string ExpandHome(const std::string& typed)
      {
         if (typed == "~")
            return Home();
         if (typed.rfind("~/", 0) == 0)
            return Join(Home(), typed.substr(std::strlen("~/")));
         return typed;
      }

      bool Load(State& s, const std::string& folder)
      {
         std::error_code ec;
         std::string dir = fs::path(ExpandHome(folder)).lexically_normal().string();
         while (dir.size() > 1 && dir.back() == '/')
            dir.pop_back();
         if (dir.empty() || dir[0] != '/' || !fs::is_directory(dir, ec))
         {
            s.problem = Problem::CantOpen;
            return false;
         }
         std::vector<Entry> list;
         fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
         if (ec)
         {
            s.problem = Problem::CantOpen;
            return false;
         }
         for (fs::directory_iterator end; it != end; it.increment(ec))
         {
            if (ec)
               break;
            Entry e;
            e.name = it->path().filename().string();
            if (e.name.empty() || (!s.showHidden && e.name[0] == '.'))
               continue;
            std::error_code ec2;
            e.dir = it->is_directory(ec2);
            // Folder pickers list folders only; file pickers hide files of other types, as the desktop pickers do.
            if (!e.dir && (s.kind == Kind::Folder || !Matches(s, e.name)))
               continue;
            list.push_back(std::move(e));
         }
         std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
            if (a.dir != b.dir)
               return a.dir;
            return Lower(a.name) < Lower(b.name);
         });
         s.problem = Problem::None;
         s.folder = dir;
         s.entries = std::move(list);
         s.selected.assign(s.entries.size(), false);
         s.anchor = -1;
         return true;
      }

      bool Start(State& s, int argc, char** argv)
      {
         enum { kKind, kTitle, kStart, kFilter, kFirstPattern };
         if (argc < kFirstPattern)
            return false;
         const std::string kind = argv[kKind];
         s.kind = kind == "many" ? Kind::Many : kind == "save" ? Kind::Save : kind == "folder" ? Kind::Folder : Kind::Open;
         s.title = argv[kTitle];
         s.filterName = argv[kFilter];
         for (int i = kFirstPattern; i < argc; i++)
         {
            if (std::strcmp(argv[i], "--parent") == 0 && i + 1 < argc)
               s.parent = argv[++i];
            else
               s.patterns.push_back(argv[i]);
         }
         std::string folder = argv[kStart];
         if (s.kind == Kind::Save)
         {
            const fs::path start(folder);
            folder = start.parent_path().string();
            s.fileName = start.filename().string();
         }
         if (!Load(s, folder) && !Load(s, Home()))
            Load(s, "/");
         return true;
      }

      void Click(State& s, size_t i, bool ctrl, bool shift)
      {
         if (i >= s.entries.size())
            return;
         if (s.kind == Kind::Many && shift && s.anchor >= 0)
         {
            const size_t a = std::min((size_t)s.anchor, i), b = std::max((size_t)s.anchor, i);
            for (size_t k = 0; k < s.selected.size(); k++)
               s.selected[k] = k >= a && k <= b && !s.entries[k].dir;
            return;
         }
         if (s.kind == Kind::Many && ctrl)
            s.selected[i] = !s.selected[i];
         else
         {
            s.selected.assign(s.selected.size(), false);
            s.selected[i] = true;
         }
         s.anchor = (int)i;
         if (s.kind == Kind::Save && !s.entries[i].dir)
            s.fileName = s.entries[i].name;
      }

      // The typed name as a full path, as typed (no extension added).
      static std::string TypedPath(const State& s)
      {
         const std::string name = ExpandHome(Trimmed(s.fileName));
         if (name.empty())
            return {};
         return name[0] == '/' ? name : Join(s.folder, name);
      }

      std::string SavePath(const State& s)
      {
         std::string path = TypedPath(s);
         if (path.empty())
            return {};
         if (!s.patterns.empty() && !Matches(s, fs::path(path).filename().string()))
         {
            // "*.inf" -> ".inf"
            const std::string& first = s.patterns.front();
            if (first.rfind("*.", 0) == 0 && first.find_first_of("*?[", 1) == std::string::npos)
               path += first.substr(std::strlen("*"));
         }
         return path;
      }

      bool CanConfirm(const State& s)
      {
         if (s.kind == Kind::Save)
            return !SavePath(s).empty();
         if (s.kind == Kind::Folder)
            return !s.folder.empty();
         return std::find(s.selected.begin(), s.selected.end(), true) != s.selected.end();
      }

      Step Confirm(State& s, bool replace)
      {
         std::error_code ec;
         switch (s.kind)
         {
            case Kind::Save:
            {
               // A folder's name (typed or picked) opens that folder.
               const std::string typed = TypedPath(s);
               if (!typed.empty() && fs::is_directory(typed, ec))
               {
                  if (Load(s, typed))
                     s.fileName.clear();
                  return Step::Stay;
               }
               const std::string path = SavePath(s);
               if (path.empty())
                  return Step::Stay;
               if (!fs::is_directory(fs::path(path).parent_path(), ec))
               {
                  s.problem = Problem::NoSuchFolder;
                  return Step::Stay;
               }
               if (fs::exists(path, ec) && !replace)
                  return Step::AskReplace;
               s.result = { path };
               return Step::Done;
            }
            case Kind::Folder:
            {
               // A selected subfolder, else the folder on screen.
               for (size_t i = 0; i < s.entries.size(); i++)
                  if (s.selected[i] && s.entries[i].dir)
                  {
                     s.result = { Join(s.folder, s.entries[i].name) };
                     return Step::Done;
                  }
               s.result = { s.folder };
               return Step::Done;
            }
            default:
            {
               std::vector<std::string> picked;
               for (size_t i = 0; i < s.entries.size(); i++)
                  if (s.selected[i] && !s.entries[i].dir)
                     picked.push_back(Join(s.folder, s.entries[i].name));
               if (picked.empty())
               {
                  // Only a folder selected: open it, as a double-click would.
                  for (size_t i = 0; i < s.entries.size(); i++)
                     if (s.selected[i] && s.entries[i].dir)
                     {
                        Load(s, Join(s.folder, s.entries[i].name));
                        break;
                     }
                  return Step::Stay;
               }
               if (s.kind == Kind::Open)
                  picked.resize(1);
               s.result = std::move(picked);
               return Step::Done;
            }
         }
      }

      std::vector<Place> Places()
      {
         const std::string home = Home();
         const Place all[] = {
            { I18N_KEY("Home"), home },
            { I18N_KEY("Desktop"), Join(home, "Desktop") },
            { I18N_KEY("Documents"), Join(home, "Documents") },
            { I18N_KEY("Music"), Join(home, "Music") },
            { I18N_KEY("Downloads"), Join(home, "Downloads") },
            { I18N_KEY("Computer"), "/" },
         };
         std::vector<Place> out;
         std::error_code ec;
         for (const Place& p : all)
            if (fs::is_directory(p.path, ec))
               out.push_back(p);
         return out;
      }
   }
}

#endif
