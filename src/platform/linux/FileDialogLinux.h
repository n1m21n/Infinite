#pragma once

// Every Linux file dialog goes through one function, so all of them get the same order:
//   1. the desktop's own picker through the file chooser portal (xdg-desktop-portal), attached to
//      Infinite's window: GNOME, KDE, and XFCE/others with xdg-desktop-portal-gtk;
//   2. a graphical helper that tinyfiledialogs drives (zenity, kdialog, qarma, matedialog, ...),
//      used only when tinyfiledialogs says it will open a real window;
//   3. otherwise nothing: tinyfiledialogs' last resort is a text dialog in a terminal window (or
//      a prompt on stdin), which reads as broken. Run() returns empty and Unavailable() is true,
//      so the caller can offer its own picker instead.
//
// Defined in PlatformLinux.cpp (the VST3 scanner links that file on its own, so the code lives
// there, not in the media or audio sources that also call it).

#include <string>
#include <vector>

namespace Platform
{
   namespace LinuxDialog
   {
      enum class Kind
      {
         Open,     // one existing file
         OpenMany, // one or more existing files
         Save,     // a file name to write
         Folder    // an existing folder
      };

      struct Spec
      {
         Kind kind = Kind::Open;
         std::string title;
         // Open / OpenMany / Folder: the start folder ("" = the last folder used, else $HOME).
         // Save: the suggested file name, or a full path.
         std::string start;
         std::string filterName;            // "Infinite patches (*.inf, *.infinite)"
         std::vector<std::string> patterns; // { "*.inf", "*.infinite" }; empty = any file
      };

      // Blocks until the user answers. The chosen paths (one, or several for OpenMany), or empty
      // when the user cancelled or no dialog could open (then Unavailable() is true).
      std::vector<std::string> Run(const Spec& spec);

      // Run's answer for the first chosen path, or "".
      std::string RunOne(const Spec& spec);

      // True when the last Run on this thread returned empty because no graphical dialog could open.
      bool Unavailable();

      // Which backend tinyfiledialogs would use for a save dialog ("zenity", "kdialog", "dialog", ...).
      std::string HelperName();

      // True when that backend opens a real window (not a terminal or console prompt).
      bool HelperIsGraphical();
   }
}
