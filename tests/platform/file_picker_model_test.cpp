// The rules of Infinite's own Linux file browser (src/app/FilePickerModel.cpp), without a window:
// listing and filtering, selection, and what Open / Save / Choose answer.
//   g++ -std=c++17 -I src tests/platform/file_picker_model_test.cpp src/app/FilePickerModel.cpp -o fp_test && ./fp_test

#include "app/FilePickerModel.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace app::FilePicker;

static int gFailures = 0;

#define CHECK(cond)                                                                 \
   do                                                                               \
   {                                                                                \
      if (!(cond))                                                                  \
      {                                                                             \
         std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
         gFailures++;                                                               \
      }                                                                             \
   } while (0)

static void Touch(const fs::path& p) { std::ofstream(p) << "x"; }

static bool Start(State& s, std::vector<std::string> args)
{
   std::vector<char*> argv;
   for (std::string& a : args)
      argv.push_back(a.data());
   return app::FilePicker::Start(s, (int)argv.size(), argv.data());
}

static int Find(const State& s, const std::string& name)
{
   for (size_t i = 0; i < s.entries.size(); i++)
      if (s.entries[i].name == name)
         return (int)i;
   return -1;
}

int main()
{
   char tmpl[] = "/tmp/fp_test_XXXXXX";
   const char* made = mkdtemp(tmpl);
   if (made == nullptr)
      return 1;
   const fs::path root = made;
   fs::create_directory(root / "proj");
   fs::create_directory(root / ".secret");
   Touch(root / "a.inf");
   Touch(root / "B.INF");
   Touch(root / "notes.txt");
   Touch(root / ".hidden.inf");
   Touch(root / "proj" / "c.inf");
   const std::string r = root.string();

   // Open: folders first, then the files the filter lets through; hidden ones only on request.
   {
      State s;
      CHECK(Start(s, { "open", "Open", r, "Infinite patch", "*.inf", "--parent", "x11:1a" }));
      CHECK(s.kind == Kind::Open && s.folder == r && s.parent == "x11:1a");
      CHECK(s.patterns.size() == 1 && s.patterns[0] == "*.inf");
      CHECK(s.entries.size() == 3);
      CHECK(Find(s, "proj") == 0 && s.entries[0].dir);
      CHECK(Find(s, "a.inf") >= 0 && Find(s, "B.INF") >= 0); // the filter ignores case
      CHECK(Find(s, "notes.txt") < 0 && Find(s, ".hidden.inf") < 0 && Find(s, ".secret") < 0);
      s.allFiles = true;
      Reload(s);
      CHECK(Find(s, "notes.txt") >= 0);
      s.showHidden = true;
      Reload(s);
      CHECK(Find(s, ".hidden.inf") >= 0 && Find(s, ".secret") >= 0);

      // Nothing selected: nothing to answer.
      s.showHidden = false;
      s.allFiles = false;
      Reload(s);
      CHECK(!CanConfirm(s));
      // A folder selected: Open goes into it.
      Click(s, (size_t)Find(s, "proj"), false, false);
      CHECK(Confirm(s) == Step::Stay && s.folder == r + "/proj");
      // A file selected: that is the answer.
      Click(s, (size_t)Find(s, "c.inf"), false, false);
      CHECK(CanConfirm(s) && Confirm(s) == Step::Done);
      CHECK(s.result.size() == 1 && s.result[0] == r + "/proj/c.inf");
      CHECK(ParentOf(s.folder) == r && ParentOf("/") == "/");
   }

   // Many: Ctrl adds, Shift takes the range, folders stay out of the answer.
   {
      State s;
      CHECK(Start(s, { "many", "Open", r, "Infinite patch", "*.inf" }));
      Click(s, (size_t)Find(s, "a.inf"), false, false);
      Click(s, (size_t)Find(s, "B.INF"), true, false);
      CHECK(Confirm(s) == Step::Done && s.result.size() == 2);
      Click(s, 0, false, false);
      Click(s, s.entries.size() - 1, false, true);
      CHECK(Confirm(s) == Step::Done && s.result.size() == 2);
   }

   // Save: the start path names the folder and the file; the filter's extension is added; an existing file asks.
   {
      State s;
      CHECK(Start(s, { "save", "Save", r + "/untitled.inf", "Infinite patch", "*.inf" }));
      CHECK(s.folder == r && s.fileName == "untitled.inf");
      s.fileName = "mine";
      CHECK(SavePath(s) == r + "/mine.inf");
      CHECK(Confirm(s) == Step::Done && s.result[0] == r + "/mine.inf");
      s.fileName = "a.inf";
      CHECK(Confirm(s) == Step::AskReplace);
      CHECK(Confirm(s, true) == Step::Done && s.result[0] == r + "/a.inf");
      s.fileName = "proj"; // a folder's name opens it
      CHECK(Confirm(s) == Step::Stay && s.folder == r + "/proj" && s.fileName.empty());
      s.fileName = "nowhere/x.inf";
      CHECK(Confirm(s) == Step::Stay && s.problem == Problem::NoSuchFolder);
      s.fileName = "  ";
      CHECK(!CanConfirm(s));
   }

   // Folder: subfolders only; the answer is the selected one, else the folder on screen.
   {
      State s;
      CHECK(Start(s, { "folder", "Choose", r, "" }));
      CHECK(s.entries.size() == 1 && s.entries[0].name == "proj");
      CHECK(Confirm(s) == Step::Done && s.result[0] == r);
      Click(s, 0, false, false);
      CHECK(Confirm(s) == Step::Done && s.result[0] == r + "/proj");
   }

   // A missing start folder falls back to $HOME; an unreadable path reports a problem and keeps the old folder.
   {
      setenv("HOME", r.c_str(), 1);
      State s;
      CHECK(Start(s, { "open", "Open", r + "/missing", "", "" }));
      CHECK(s.folder == r);
      CHECK(!Load(s, r + "/a.inf") && s.problem == Problem::CantOpen && s.folder == r);
      CHECK(ExpandHome("~/proj") == r + "/proj");
      CHECK(!Start(s, { "open", "Open" }));
   }

   fs::remove_all(root);
   if (gFailures == 0)
      std::printf("file picker model: all checks passed\n");
   return gFailures == 0 ? 0 : 1;
}
