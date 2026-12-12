#pragma once

// File dialogs through the desktop's file chooser portal (org.freedesktop.portal.FileChooser):
// SaveFile for saves, OpenFile for opening one or several files or a folder,
// spoken over libdbus loaded at run time, the same way Ipc.cpp reaches rtkit: no build
// dependency, and a machine without libdbus or without a portal just reports Unavailable.
//
// Why not only zenity / kdialog: a helper process started by Infinite gets no activation
// token, so GNOME (mutter) refuses it focus and stacks its window just below the focused one,
// which is Infinite. The picker opens hidden behind the app: with the dialog on the main thread
// that was the "Save As freezes" report (Ubuntu 26.04, 2.1.0), with it on a worker the app stays
// live but nothing gets saved because nobody can see the picker (2.2.0). The portal takes the
// app's own window as `parent_window` ("x11:<id>"), so the desktop opens the picker attached to
// Infinite, on top and focused, on GNOME and KDE alike.
//
// Header-only so it is compiled into PlatformLinux.cpp and the VST3 scanner (which links that
// file) needs no new source.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>
#include <dlfcn.h>
#include <unistd.h>

namespace Platform
{
   namespace Portal
   {
      enum class Outcome
      {
         Chosen,     // outPath holds the file the user picked
         Cancelled,  // the user closed the picker without choosing
         Unavailable // no libdbus, no session bus, no portal, or the portal failed: use another dialog
      };

      enum class Mode
      {
         Save,     // FileChooser.SaveFile
         Open,     // FileChooser.OpenFile, one file
         OpenMany, // FileChooser.OpenFile, multiple=true
         Folder    // FileChooser.OpenFile, directory=true
      };

      struct Request
      {
         Mode mode = Mode::Save;
         std::string parentWindow; // "x11:<hex id>" or "" (no parent)
         std::string title;
         std::string folder;       // start folder, absolute
         std::string name;         // suggested file name, no folder (Save only)
         std::string filterName;   // "Infinite patch (*.inf)"
         std::vector<std::string> patterns; // { "*.inf" }
      };
      using SaveRequest = Request;

      namespace detail
      {
         // Public layouts from dbus-message.h / dbus-errors.h (stable ABI since libdbus 1.0).
         struct DBusMessageIter
         {
            void* dummy1;
            void* dummy2;
            uint32_t dummy3;
            int dummy4, dummy5, dummy6, dummy7, dummy8, dummy9, dummy10, dummy11;
            int pad1;
            void* pad2;
            void* pad3;
         };
         struct DBusError
         {
            const char* name;
            const char* message;
            unsigned int dummy1 : 1, dummy2 : 1, dummy3 : 1, dummy4 : 1, dummy5 : 1;
            void* padding1;
         };

         struct Api
         {
            bool ok = false;
            int (*threadsInitDefault)();
            void* (*busGetPrivate)(int, DBusError*);
            const char* (*busGetUniqueName)(void*);
            void (*busAddMatch)(void*, const char*, DBusError*);
            void (*setExitOnDisconnect)(void*, uint32_t);
            void* (*newMethodCall)(const char*, const char*, const char*, const char*);
            void (*iterInitAppend)(void*, DBusMessageIter*);
            uint32_t (*iterAppendBasic)(DBusMessageIter*, int, const void*);
            uint32_t (*iterOpenContainer)(DBusMessageIter*, int, const char*, DBusMessageIter*);
            uint32_t (*iterCloseContainer)(DBusMessageIter*, DBusMessageIter*);
            void* (*sendWithReplyAndBlock)(void*, void*, int, DBusError*);
            uint32_t (*iterInit)(void*, DBusMessageIter*);
            int (*iterGetArgType)(DBusMessageIter*);
            void (*iterGetBasic)(DBusMessageIter*, void*);
            uint32_t (*iterNext)(DBusMessageIter*);
            void (*iterRecurse)(DBusMessageIter*, DBusMessageIter*);
            uint32_t (*readWrite)(void*, int);
            void* (*popMessage)(void*);
            uint32_t (*isSignal)(void*, const char*, const char*);
            const char* (*getPath)(void*);
            void (*messageUnref)(void*);
            void (*connectionClose)(void*);
            void (*connectionUnref)(void*);
            void (*errorInit)(DBusError*);
            uint32_t (*errorIsSet)(const DBusError*);
            void (*errorFree)(DBusError*);
         };

         inline const Api& LoadApi()
         {
            static const Api api = []() {
               Api a {};
               void* lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
               if (!lib)
                  return a;
               bool all = true;
               auto get = [&](auto& fn, const char* name) {
                  fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
                  all = all && fn != nullptr;
               };
               get(a.threadsInitDefault, "dbus_threads_init_default");
               get(a.busGetPrivate, "dbus_bus_get_private");
               get(a.busGetUniqueName, "dbus_bus_get_unique_name");
               get(a.busAddMatch, "dbus_bus_add_match");
               get(a.setExitOnDisconnect, "dbus_connection_set_exit_on_disconnect");
               get(a.newMethodCall, "dbus_message_new_method_call");
               get(a.iterInitAppend, "dbus_message_iter_init_append");
               get(a.iterAppendBasic, "dbus_message_iter_append_basic");
               get(a.iterOpenContainer, "dbus_message_iter_open_container");
               get(a.iterCloseContainer, "dbus_message_iter_close_container");
               get(a.sendWithReplyAndBlock, "dbus_connection_send_with_reply_and_block");
               get(a.iterInit, "dbus_message_iter_init");
               get(a.iterGetArgType, "dbus_message_iter_get_arg_type");
               get(a.iterGetBasic, "dbus_message_iter_get_basic");
               get(a.iterNext, "dbus_message_iter_next");
               get(a.iterRecurse, "dbus_message_iter_recurse");
               get(a.readWrite, "dbus_connection_read_write");
               get(a.popMessage, "dbus_connection_pop_message");
               get(a.isSignal, "dbus_message_is_signal");
               get(a.getPath, "dbus_message_get_path");
               get(a.messageUnref, "dbus_message_unref");
               get(a.connectionClose, "dbus_connection_close");
               get(a.connectionUnref, "dbus_connection_unref");
               get(a.errorInit, "dbus_error_init");
               get(a.errorIsSet, "dbus_error_is_set");
               get(a.errorFree, "dbus_error_free");
               a.ok = all && a.threadsInitDefault();
               return a;
            }();
            return api;
         }

         // D-Bus type codes.
         constexpr int kString = 's', kPath = 'o', kBool = 'b', kUint32 = 'u', kByte = 'y';
         constexpr int kArray = 'a', kVariant = 'v', kStruct = 'r', kDictEntry = 'e';

         // file:///a%20b -> /a b. Anything that is not a local file URI gives "".
         inline std::string PathFromFileUri(const std::string& uri)
         {
            const std::string scheme = "file://";
            if (uri.compare(0, scheme.size(), scheme) != 0)
               return {};
            size_t start = scheme.size();
            if (start < uri.size() && uri[start] != '/')
            {
               // file://host/path: only the local host is ours to write to.
               const size_t slash = uri.find('/', start);
               const std::string host = uri.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
               if (host != "localhost" || slash == std::string::npos)
                  return {};
               start = slash;
            }
            auto hex = [](char c) -> int {
               if (c >= '0' && c <= '9') return c - '0';
               if (c >= 'a' && c <= 'f') return c - 'a' + 10;
               if (c >= 'A' && c <= 'F') return c - 'A' + 10;
               return -1;
            };
            std::string out;
            for (size_t i = start; i < uri.size(); i++)
            {
               if (uri[i] == '%' && i + 2 < uri.size() && hex(uri[i + 1]) >= 0 && hex(uri[i + 2]) >= 0)
               {
                  out += (char)(hex(uri[i + 1]) * 16 + hex(uri[i + 2]));
                  i += 2;
               }
               else
                  out += uri[i];
            }
            return out;
         }

         inline void AppendStringOption(const Api& a, DBusMessageIter* dict, const char* key, const std::string& value)
         {
            DBusMessageIter entry, var;
            const char* k = key;
            const char* v = value.c_str();
            a.iterOpenContainer(dict, kDictEntry, nullptr, &entry);
            a.iterAppendBasic(&entry, kString, &k);
            a.iterOpenContainer(&entry, kVariant, "s", &var);
            a.iterAppendBasic(&var, kString, &v);
            a.iterCloseContainer(&entry, &var);
            a.iterCloseContainer(dict, &entry);
         }

         inline void AppendBoolOption(const Api& a, DBusMessageIter* dict, const char* key, bool value)
         {
            DBusMessageIter entry, var;
            const char* k = key;
            const uint32_t b = value ? 1u : 0u;
            a.iterOpenContainer(dict, kDictEntry, nullptr, &entry);
            a.iterAppendBasic(&entry, kString, &k);
            a.iterOpenContainer(&entry, kVariant, "b", &var);
            a.iterAppendBasic(&var, kBool, &b);
            a.iterCloseContainer(&entry, &var);
            a.iterCloseContainer(dict, &entry);
         }

         // current_folder is a byte string with its terminating NUL (the portal spec's "ay").
         inline void AppendBytesOption(const Api& a, DBusMessageIter* dict, const char* key, const std::string& value)
         {
            DBusMessageIter entry, var, arr;
            const char* k = key;
            a.iterOpenContainer(dict, kDictEntry, nullptr, &entry);
            a.iterAppendBasic(&entry, kString, &k);
            a.iterOpenContainer(&entry, kVariant, "ay", &var);
            a.iterOpenContainer(&var, kArray, "y", &arr);
            for (size_t i = 0; i <= value.size(); i++)
            {
               const unsigned char byte = i < value.size() ? (unsigned char)value[i] : 0;
               a.iterAppendBasic(&arr, kByte, &byte);
            }
            a.iterCloseContainer(&var, &arr);
            a.iterCloseContainer(&entry, &var);
            a.iterCloseContainer(dict, &entry);
         }

         // One filter, "(sa(us))": a name and its glob patterns (kind 0 = glob).
         inline void AppendFilter(const Api& a, DBusMessageIter* into, const std::string& name, const std::vector<std::string>& patterns)
         {
            DBusMessageIter filter, list;
            const char* n = name.c_str();
            a.iterOpenContainer(into, kStruct, nullptr, &filter);
            a.iterAppendBasic(&filter, kString, &n);
            a.iterOpenContainer(&filter, kArray, "(us)", &list);
            for (const std::string& p : patterns)
            {
               DBusMessageIter pair;
               const uint32_t kind = 0;
               const char* s = p.c_str();
               a.iterOpenContainer(&list, kStruct, nullptr, &pair);
               a.iterAppendBasic(&pair, kUint32, &kind);
               a.iterAppendBasic(&pair, kString, &s);
               a.iterCloseContainer(&list, &pair);
            }
            a.iterCloseContainer(&filter, &list);
            a.iterCloseContainer(into, &filter);
         }

         inline void AppendFilterOptions(const Api& a, DBusMessageIter* dict, const Request& req)
         {
            if (req.patterns.empty())
               return;
            const std::string name = req.filterName.empty() ? req.patterns[0] : req.filterName;
            {
               DBusMessageIter entry, var, arr;
               const char* k = "filters";
               a.iterOpenContainer(dict, kDictEntry, nullptr, &entry);
               a.iterAppendBasic(&entry, kString, &k);
               a.iterOpenContainer(&entry, kVariant, "a(sa(us))", &var);
               a.iterOpenContainer(&var, kArray, "(sa(us))", &arr);
               AppendFilter(a, &arr, name, req.patterns);
               AppendFilter(a, &arr, "All files", { "*" });
               a.iterCloseContainer(&var, &arr);
               a.iterCloseContainer(&entry, &var);
               a.iterCloseContainer(dict, &entry);
            }
            {
               DBusMessageIter entry, var;
               const char* k = "current_filter";
               a.iterOpenContainer(dict, kDictEntry, nullptr, &entry);
               a.iterAppendBasic(&entry, kString, &k);
               a.iterOpenContainer(&entry, kVariant, "(sa(us))", &var);
               AppendFilter(a, &var, name, req.patterns);
               a.iterCloseContainer(&entry, &var);
               a.iterCloseContainer(dict, &entry);
            }
         }

         // Request.Response(u response, a{sv} results): the code, and every entry of results["uris"].
         inline bool ReadResponse(const Api& a, void* msg, uint32_t& code, std::vector<std::string>& uris)
         {
            DBusMessageIter args;
            if (!a.iterInit(msg, &args) || a.iterGetArgType(&args) != kUint32)
               return false;
            a.iterGetBasic(&args, &code);
            if (!a.iterNext(&args) || a.iterGetArgType(&args) != kArray)
               return true; // a code with no results (a cancel) is still an answer
            DBusMessageIter dict;
            a.iterRecurse(&args, &dict);
            while (a.iterGetArgType(&dict) == kDictEntry)
            {
               DBusMessageIter entry;
               a.iterRecurse(&dict, &entry);
               const char* key = nullptr;
               if (a.iterGetArgType(&entry) == kString)
                  a.iterGetBasic(&entry, &key);
               if (key && std::strcmp(key, "uris") == 0 && a.iterNext(&entry) && a.iterGetArgType(&entry) == kVariant)
               {
                  DBusMessageIter var, list;
                  a.iterRecurse(&entry, &var);
                  if (a.iterGetArgType(&var) == kArray)
                  {
                     a.iterRecurse(&var, &list);
                     while (a.iterGetArgType(&list) == kString)
                     {
                        const char* s = nullptr;
                        a.iterGetBasic(&list, &s);
                        if (s)
                           uris.push_back(s);
                        if (!a.iterNext(&list))
                           break;
                     }
                  }
               }
               if (!a.iterNext(&dict))
                  break;
            }
            return true;
         }
      }

      // Blocks until the user answers. `why` gets a short reason for the log when the result is
      // Unavailable. outPaths holds one path (Save, Open, Folder) or one or more (OpenMany).
      inline Outcome Choose(const Request& req, std::vector<std::string>& outPaths, std::string& why)
      {
         using namespace detail;
         outPaths.clear();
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
         // A private connection _exit()s the whole process if the bus goes away, unless told not to.
         a.setExitOnDisconnect(conn, 0);
         auto finish = [&](Outcome o) {
            a.errorFree(&err);
            a.connectionClose(conn);
            a.connectionUnref(conn);
            return o;
         };

         // The portal answers on /org/freedesktop/portal/desktop/request/<sender>/<token>, where
         // <sender> is our unique bus name without the ':' and with '.' as '_'. Subscribing before
         // the call means a fast answer cannot be missed.
         static std::atomic<unsigned> sCounter { 0 };
         char token[64];
         std::snprintf(token, sizeof token, "infinite_file_%d_%u", (int)getpid(), sCounter.fetch_add(1));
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
                                      "org.freedesktop.portal.FileChooser", req.mode == Mode::Save ? "SaveFile" : "OpenFile");
         if (!call)
         {
            why = "out of memory";
            return finish(Outcome::Unavailable);
         }
         {
            DBusMessageIter args, dict;
            a.iterInitAppend(call, &args);
            const char* parent = req.parentWindow.c_str();
            const char* title = req.title.c_str();
            a.iterAppendBasic(&args, kString, &parent);
            a.iterAppendBasic(&args, kString, &title);
            a.iterOpenContainer(&args, kArray, "{sv}", &dict);
            AppendStringOption(a, &dict, "handle_token", token);
            AppendBoolOption(a, &dict, "modal", true);
            if (req.mode == Mode::Save && !req.name.empty())
               AppendStringOption(a, &dict, "current_name", req.name);
            if (req.mode == Mode::OpenMany)
               AppendBoolOption(a, &dict, "multiple", true);
            // Portals before version 3 ignore "directory" and show a file picker: Folder then
            // takes the picked file's folder (see the end of this function).
            if (req.mode == Mode::Folder)
               AppendBoolOption(a, &dict, "directory", true);
            if (!req.folder.empty())
               AppendBytesOption(a, &dict, "current_folder", req.folder);
            if (req.mode != Mode::Folder)
               AppendFilterOptions(a, &dict, req);
            a.iterCloseContainer(&args, &dict);
         }
         // The portal may be D-Bus activated on first use; a few seconds covers that, and a
         // desktop with no portal answers ServiceUnknown at once.
         void* reply = a.sendWithReplyAndBlock(conn, call, 10000, &err);
         a.messageUnref(call);
         if (!reply)
         {
            why = std::string(req.mode == Mode::Save ? "SaveFile" : "OpenFile") + " failed: " + (err.name ? err.name : "") + (err.message ? std::string(" ") + err.message : "");
            return finish(Outcome::Unavailable);
         }
         {
            // Portals older than handle_token support pick their own path: follow it.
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
            if (!a.readWrite(conn, 250))
            {
               why = "session bus closed while the picker was open";
               return finish(Outcome::Unavailable);
            }
            while (void* msg = a.popMessage(conn))
            {
               uint32_t code = 2;
               std::vector<std::string> uris;
               const bool ours = a.isSignal(msg, "org.freedesktop.portal.Request", "Response") && a.getPath(msg) &&
                                 handle == a.getPath(msg) && ReadResponse(a, msg, code, uris);
               a.messageUnref(msg);
               if (!ours)
                  continue;
               if (code == 0)
               {
                  for (const std::string& uri : uris)
                  {
                     std::string path = PathFromFileUri(uri);
                     if (path.empty())
                     {
                        why = "portal returned no local file (" + uri + ")";
                        outPaths.clear();
                        return finish(Outcome::Unavailable);
                     }
                     outPaths.push_back(path);
                  }
                  if (outPaths.empty())
                  {
                     why = "portal returned no file";
                     return finish(Outcome::Unavailable);
                  }
                  if (req.mode != Mode::OpenMany)
                     outPaths.resize(1);
                  return finish(Outcome::Chosen);
               }
               if (code == 1)
                  return finish(Outcome::Cancelled);
               // 2 = "ended some other way". At once, that is the backend failing (no file chooser
               // implementation); after the user has had the picker up, it is a close.
               if (std::chrono::steady_clock::now() - asked < std::chrono::milliseconds(1500))
               {
                  why = "portal backend ended the request at once";
                  return finish(Outcome::Unavailable);
               }
               return finish(Outcome::Cancelled);
            }
         }
      }

      // One saved file: the original entry point.
      inline Outcome SaveFile(const Request& req, std::string& outPath, std::string& why)
      {
         Request save = req;
         save.mode = Mode::Save;
         std::vector<std::string> paths;
         const Outcome o = Choose(save, paths, why);
         outPath = paths.empty() ? std::string() : paths[0];
         return o;
      }
   }
}
