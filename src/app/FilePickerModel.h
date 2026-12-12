#pragma once
// The state and rules of Infinite's own file browser (FilePickerProcess.cpp draws it). No drawing here: a folder
// listing, the selection, and what Open / Save / Choose do with them.

#include <string>
#include <vector>

namespace app
{
   namespace FilePicker
   {
      enum class Kind
      {
         Open,   // one existing file
         Many,   // one or more existing files
         Save,   // a file name to write
         Folder  // an existing folder
      };

      enum class Problem
      {
         None,
         CantOpen,     // the folder can't be read
         NoSuchFolder  // Save: the typed name points into a folder that doesn't exist
      };

      struct Entry
      {
         std::string name;
         bool dir = false;
      };

      struct Place
      {
         const char* label; // a translation key
         std::string path;
      };

      struct State
      {
         Kind kind = Kind::Open;
         std::string title;
         std::string filterName;
         std::vector<std::string> patterns; // "*.inf"; empty = any file
         std::string parent;                // "x11:<hex id>" of Infinite's window, or ""
         std::string folder;                // the folder on screen
         std::string fileName;              // Save: the typed name
         std::vector<Entry> entries;        // folders first, then the files the filter lets through
         std::vector<bool> selected;
         int anchor = -1;                   // Shift-click range start
         bool showHidden = false;
         bool allFiles = false;
         Problem problem = Problem::None;
         std::vector<std::string> result;
      };

      // `open|many|save|folder <title> <start> <filter name> [pattern...] [--parent x11:<id>]`.
      // Fills the state and lists the start folder ($HOME when it is missing). False on a short command line.
      bool Start(State& s, int argc, char** argv);

      // Lists `folder` into the state (hidden and filter settings applied). False, with problem set, when it can't.
      bool Load(State& s, const std::string& folder);
      inline void Reload(State& s) { Load(s, s.folder); }
      std::string ParentOf(const std::string& folder);
      std::string Join(const std::string& folder, const std::string& name);
      // "~" and "~/x" read as the home folder.
      std::string ExpandHome(const std::string& typed);

      // A click on row i: Ctrl adds or removes it, Shift selects the range from the last click (Many only).
      void Click(State& s, size_t i, bool ctrl, bool shift);

      // Save: the full path the typed name means, with the filter's extension added when it has none of them.
      std::string SavePath(const State& s);

      enum class Step
      {
         Stay,       // nothing to answer yet (a folder was opened, or nothing is selected)
         Done,       // s.result holds the answer
         AskReplace  // Save: the file exists; call again with replace = true once the person agrees
      };
      Step Confirm(State& s, bool replace = false);
      bool CanConfirm(const State& s);

      // Home, Desktop, Documents, Music, Downloads and the whole computer, those that exist.
      std::vector<Place> Places();
   }
}
