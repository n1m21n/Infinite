#pragma once
// The one table of commands an agent, the CLI, a batch or the Terminal can call. Each command says what it takes,
// what it gives back and what it costs, once, here; help, search, checking of arguments and the JSON list are all
// read from this table. A command with a `run` is handled here; one without is declared here and still handled by its
// older handler (Rpc*.cpp), so nothing that worked by name before stops working.
#include <functional>
#include <string>
#include <vector>
#include "json.hpp"


namespace app::api
{
   using json = nlohmann::json;

   struct Arg
   {
      std::string name;
      std::string type;        // text, number, int, bool, node, list, object, any, or a|b|c for a fixed choice
      bool required = false;
      std::string fallback;    // what an absent argument means, as text
      bool ranged = false;
      double lo = 0.0, hi = 0.0;
      std::string about;
   };

   enum class Cost { Instant, Cook, Render };  // reads state / runs the patch for a moment / draws or renders

   using Run = std::function<bool(const json& params, json& result, std::string& error)>;

   struct Command
   {
      std::string name;
      std::string area;
      std::string about;
      std::string args;        // "code:text! kind:signal|pixel=pixel n:int[1,64]=8 {plain words}" , see ParseArgs
      std::string returns;
      std::string example;     // JSON params that work as written
      bool edits = false;      // changes the patch, so it is one undo step
      Cost cost = Cost::Instant;
      Run run;                 // empty = handled by an older handler
      std::vector<Arg> parsed; // filled by Declare
      const char* where = "";  // the source file that declares it
      bool ownUndo = false;    // makes its own undo step, so Dispatch makes none
   };

   void Declare(Command c, const char* where = __builtin_FILE());
   const std::vector<Command>& Commands();
   const Command* Find(const std::string& name);
   std::vector<std::string> Nearest(const std::string& name, size_t count = 3);
   json ToJson(const Command& c, bool full);

   // True when the table handled the call; `ok` then says whether it worked.
   bool Dispatch(const std::string& name, const json& params, json& result, std::string& error, bool& ok);

   // A node from an index, id, title, type or "selected"; -1 with the reason in `error`.
   int ResolveNode(const json& ref, std::string& error);

   // Brings every node up to date with the patch as it is now.
   void CookNow();

   // The patch run offline from a chosen time, a sixtieth of a second per step, cooking every node. Puts the transport
   // back where it was when it goes out of scope.
   class OfflineRun
   {
   public:
      explicit OfflineRun(double from = 0.0);
      ~OfflineRun();
      void Step();
      double Seconds() const { return mFrom + mSteps / 60.0; }

   private:
      double mFrom, mWas;
      bool mPlaying;
      long mSteps = -1;
   };

   // One per family, called once by Commands().
   void DeclareCore();
   void DeclareLearn();
   void DeclareField();
   void DeclareScene();
   void DeclareScene3D();
   void DeclareWhy();
   void DeclareTree();
   void DeclareScript();
}
