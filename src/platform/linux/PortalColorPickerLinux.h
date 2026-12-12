#pragma once

// The colour picker's eyedropper on Linux: org.freedesktop.portal.Screenshot.PickColor, spoken over the same
// run-time libdbus as the file chooser (PortalFileChooserLinux.h). The desktop shows its own picker (a crosshair
// and magnifier on GNOME and KDE), so the pick works anywhere on screen, on X11 and Wayland alike, and needs no
// screen-capture code here. A machine without libdbus or a Screenshot portal reports Unavailable at once, and the
// app then picks inside its own window.
//
// Header-only so it is compiled into PlatformLinux.cpp and the VST3 scanner needs no new source.

#include "platform/linux/PortalFileChooserLinux.h"
#include <algorithm>
#include <atomic>

namespace Platform
{
   namespace Portal
   {
      namespace detail
      {
         constexpr int kDouble = 'd';

         // Request.Response(u response, a{sv} results): the code, and results["color"] = (ddd), 0..1 sRGB.
         inline bool ReadColorResponse(const Api& a, void* msg, uint32_t& code, float rgb[3], bool& haveColor)
         {
            haveColor = false;
            DBusMessageIter args;
            if (!a.iterInit(msg, &args) || a.iterGetArgType(&args) != kUint32)
               return false;
            a.iterGetBasic(&args, &code);
            if (!a.iterNext(&args) || a.iterGetArgType(&args) != kArray)
               return true;
            DBusMessageIter dict;
            a.iterRecurse(&args, &dict);
            while (a.iterGetArgType(&dict) == kDictEntry)
            {
               DBusMessageIter entry;
               a.iterRecurse(&dict, &entry);
               const char* key = nullptr;
               if (a.iterGetArgType(&entry) == kString)
                  a.iterGetBasic(&entry, &key);
               if (key && std::strcmp(key, "color") == 0 && a.iterNext(&entry) && a.iterGetArgType(&entry) == kVariant)
               {
                  DBusMessageIter var, st;
                  a.iterRecurse(&entry, &var);
                  if (a.iterGetArgType(&var) == kStruct)
                  {
                     a.iterRecurse(&var, &st);
                     int i = 0;
                     while (i < 3 && a.iterGetArgType(&st) == kDouble)
                     {
                        double d = 0.0;
                        a.iterGetBasic(&st, &d);
                        rgb[i++] = (float)std::min(1.0, std::max(0.0, d));
                        if (!a.iterNext(&st))
                           break;
                     }
                     haveColor = i == 3;
                  }
               }
               if (!a.iterNext(&dict))
                  break;
            }
            return true;
         }
      }

      // Blocks until the person picks or cancels (call it off the main thread). `cancel` set from another thread
      // closes the desktop's picker. `why` gets a short reason for the log when the result is Unavailable.
      inline Outcome PickColor(const std::string& parentWindow, const std::atomic<bool>& cancel, float rgb[3], std::string& why)
      {
         using namespace detail;
         if (const char* off = std::getenv("INFINITE_NO_PORTAL"); off && off[0] != '\0' && off[0] != '0')
         {
            why = "INFINITE_NO_PORTAL is set";
            return Outcome::Unavailable;
         }
         const Api& a = LoadApi();
         if (!a.ok)
         {
            why = "libdbus not found";
            return Outcome::Unavailable;
         }

         DBusError err;
         a.errorInit(&err);
         void* conn = a.busGetPrivate(0 /* DBUS_BUS_SESSION */, &err);
         if (!conn)
         {
            why = std::string("no session bus") + (a.errorIsSet(&err) && err.message ? std::string(": ") + err.message : "");
            a.errorFree(&err);
            return Outcome::Unavailable;
         }
         a.setExitOnDisconnect(conn, 0);
         auto finish = [&](Outcome o) {
            a.errorFree(&err);
            a.connectionClose(conn);
            a.connectionUnref(conn);
            return o;
         };

         static std::atomic<unsigned> sCounter { 0 };
         char token[64];
         std::snprintf(token, sizeof token, "infinite_pick_%d_%u", (int)getpid(), sCounter.fetch_add(1));
         std::string sender = a.busGetUniqueName(conn) ? a.busGetUniqueName(conn) : "";
         if (!sender.empty() && sender[0] == ':')
            sender.erase(0, 1);
         for (char& c : sender)
            if (c == '.')
               c = '_';
         std::string handle = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
         a.busAddMatch(conn, "type='signal',interface='org.freedesktop.portal.Request',member='Response'", &err);
         if (a.errorIsSet(&err))
         {
            why = std::string("match rule refused: ") + (err.message ? err.message : "");
            return finish(Outcome::Unavailable);
         }

         void* call = a.newMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                      "org.freedesktop.portal.Screenshot", "PickColor");
         if (!call)
         {
            why = "out of memory";
            return finish(Outcome::Unavailable);
         }
         {
            DBusMessageIter args, dict;
            a.iterInitAppend(call, &args);
            const char* parent = parentWindow.c_str();
            a.iterAppendBasic(&args, kString, &parent);
            a.iterOpenContainer(&args, kArray, "{sv}", &dict);
            AppendStringOption(a, &dict, "handle_token", token);
            a.iterCloseContainer(&args, &dict);
         }
         void* reply = a.sendWithReplyAndBlock(conn, call, 10000, &err);
         a.messageUnref(call);
         if (!reply)
         {
            why = std::string("PickColor failed: ") + (err.name ? err.name : "") + (err.message ? std::string(" ") + err.message : "");
            return finish(Outcome::Unavailable);
         }
         {
            DBusMessageIter it;
            if (a.iterInit(reply, &it) && a.iterGetArgType(&it) == kPath)
            {
               const char* path = nullptr;
               a.iterGetBasic(&it, &path);
               if (path && path[0] != '\0')
                  handle = path;
            }
            a.messageUnref(reply);
         }

         const auto asked = std::chrono::steady_clock::now();
         for (;;)
         {
            if (cancel.load())
            {
               // Request.Close takes the desktop's picker down; the answer does not matter.
               if (void* close = a.newMethodCall("org.freedesktop.portal.Desktop", handle.c_str(),
                                                 "org.freedesktop.portal.Request", "Close"))
               {
                  if (void* r = a.sendWithReplyAndBlock(conn, close, 1000, &err))
                     a.messageUnref(r);
                  a.messageUnref(close);
               }
               return finish(Outcome::Cancelled);
            }
            if (!a.readWrite(conn, 100))
            {
               why = "session bus closed while the picker was open";
               return finish(Outcome::Unavailable);
            }
            while (void* msg = a.popMessage(conn))
            {
               uint32_t code = 2;
               bool haveColor = false;
               const bool ours = a.isSignal(msg, "org.freedesktop.portal.Request", "Response") && a.getPath(msg) &&
                                 handle == a.getPath(msg) && ReadColorResponse(a, msg, code, rgb, haveColor);
               a.messageUnref(msg);
               if (!ours)
                  continue;
               if (code == 0 && haveColor)
                  return finish(Outcome::Chosen);
               if (code == 1)
                  return finish(Outcome::Cancelled);
               // 2 = "ended some other way". At once, that is a desktop with no colour picker behind the portal.
               if (std::chrono::steady_clock::now() - asked < std::chrono::milliseconds(1500))
               {
                  why = "portal backend ended the request at once";
                  return finish(Outcome::Unavailable);
               }
               return finish(Outcome::Cancelled);
            }
         }
      }
   }
}
