#pragma once

#include <string>

// In-place update: download the release asset UpdateCheck found, verify its SHA-256 against GitHub's digest, stage it
// beside this copy (Platform::PrepareSelfUpdate), and swap it in once Infinite exits - on "Restart to update", or on a
// normal quit where the platform can do that safely. With automatic updates on, Tick() does the download and install
// in the background so all that is left for the person is the restart.
// One copy, updated where it is - so the OS never has an older Infinite to open patches with.
// Same worker + mutex shape as Extensions; everything here is main-thread except the worker itself.
namespace SelfUpdate
{
   enum class Stage { Idle, Downloading, Checking, Installing, Ready, Failed };
   inline bool Working(Stage s) { return s == Stage::Downloading || s == Stage::Checking || s == Stage::Installing; }

   // Offered only when the platform can replace this copy and the release names a matching asset with a digest.
   // `whyNot` explains a false return (shown beside the plain Download button).
   bool Available(std::string& whyNot);

   // Starts the download for UpdateCheck::ResultVersion(). No-op while one is running, or when that version is
   // already ready; a newer version replaces an older ready one.
   void Start();

   // Once a frame, interactive app only (never a DAW plugin or a headless run). `busy`: a recording or render is
   // under way, so nothing new starts. Starts the background update and re-checks for releases every few hours.
   void Tick(bool busy);

   // "Download and install updates automatically". On by default; the marker file is only written when turned off.
   bool AutoInstallEnabled();
   void SetAutoInstallEnabled(bool on);

   Stage GetStage();
   float Progress();                  // 0..1, or -1 when the size is unknown
   const std::string& LastError();    // valid when Failed

   // Ready only: starts the swap helper; the caller quits normally (after its unsaved-changes prompt) right after.
   bool LaunchHelper(bool relaunch, std::string& outError);

   // On the way out: puts a ready update in place, without relaunching, if automatic updates are on, the helper is
   // not already running and the platform can swap safely at quit. Does nothing otherwise.
   void ApplyOnQuit();

   // Cancels and joins the worker. Call before the process exits.
   void Shutdown();

   // Test seams. StageLocal: stage a local payload (DMG / unpacked folder / AppImage) without the network or the
   // digest check. StartFrom: the whole worker, from a URL and digest the test names.
   bool StageLocal(const std::string& payload, const std::string& version, std::string& outError);
   void StartFrom(const std::string& url, const std::string& sha256, const std::string& version);
}
