#pragma once
// The one table of commands an agent, the CLI, a batch or the Terminal can call. Each command says what it takes,
// what it gives back and what it costs, once, here; help, search, checking of arguments and the JSON list are all
// read from this table. A command with a `run` is handled here; one without is declared here and still handled by its
// older handler (Rpc*.cpp), so nothing that worked by name before stops working.
#include <memory>
#include <functional>
#include <string>
#include <vector>
#include "json.hpp"


namespace app { class WholeControls; }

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

   // The version of the promise in docs/api/contract.json, which tools/api/contract.py checks: the second number goes up
   // when something is added, the first when a script that worked would stop working.
   inline constexpr const char* kContract = "1.1";

   // A command that has a new name. The old one keeps working, and the answer says what to write instead.
   struct Renamed
   {
      std::string from, to, since;   // since: the contract version that brought the new name
   };
   const std::vector<Renamed>& OldNames();

   void Declare(Command c, const char* where = __builtin_FILE());
   const std::vector<Command>& Commands();
   const Command* Find(const std::string& name);
   std::vector<std::string> Nearest(const std::string& name, size_t count = 3);
   json ToJson(const Command& c, bool full);

   // Limits and common mistakes of a command or a node type (ApiNotes.cpp).
   std::vector<std::string> Notes(const std::string& about);

   // True when the table handled the call; `ok` then says whether it worked.
   bool Dispatch(const std::string& name, const json& params, json& result, std::string& error, bool& ok);

   // A node from an index, id, title, type or "selected"; -1 with the reason in `error`.
   int ResolveNode(const json& ref, std::string& error);

   // Brings every node up to date with the patch as it is now.
   void CookNow();

   // The patch run offline from a chosen time, a sixtieth of a second per step, cooking every node. Puts the transport
   // back where it was when it goes out of scope. A step nobody looks at (`seen` false) leaves the pictures undrawn that
   // no later frame depends on (INode::CookUnseen); INFINITE_DRAW_UNSEEN=1 draws them all the same, to compare.
   class OfflineRun
   {
   public:
      explicit OfflineRun(double from = 0.0);
      ~OfflineRun();
      void Step(bool seen = true);
      double Seconds() const { return mFrom + mSteps / 60.0; }

   private:
      void Settle();
      int NextFrame();
      int mRun = 0, mFrame = -1;
      double mFrom, mWas;
      bool mPlaying;
      long mSteps = -1;
      std::unique_ptr<WholeControls> mWhole;
   };

   // ---- shared by the measuring commands ----
   // The patch's own checks, one-line JSON each, saved with it.
   std::vector<std::string>& SavedChecks();
   // Everything a node is made from, sources first, the node itself last.
   std::vector<int> ChainTo(int index);
   // A node heard offline from the start, at 48 kHz. False when it makes no sound.
   bool HearNode(int index, double seconds, std::vector<float>& l, std::vector<float>& r);
   // Pixels (RGBA, top row first) into `out` as size, full_size and png, no longer than `size`; and made smaller.
   bool PackPicture(std::vector<unsigned char> px, int w, int h, int size, json& out, std::string& error);
   std::vector<unsigned char> ShrinkPicture(const std::vector<unsigned char>& px, int w, int h, int tw, int th);
   // Runs the calls, then `during` with the change in, then puts everything back. False only when it could not put it back.
   bool TryCalls(const json& calls, const std::function<void(bool ok, const json& results, const std::string& why)>& during, std::string& error);

   // One per family, called once by Commands().
   void DeclareCore();
   void DeclareLearn();
   void DeclareField();
   void DeclareScene();
   void DeclareScene3D();
   void DeclareView2D();
   void DeclareFieldBoxes();
   void DeclareStudio();
   void DeclareWhy();
   void DeclareMeasure();
   void DeclareTree();
   void DeclareScript();
   void DeclareNodes();
   void DeclareArrange();
   void DeclareWindow();
}
