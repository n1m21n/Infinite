#pragma once

#include <string>

// A take that is still being recorded, met by an older snapshot of itself: an undo of something else puts the
// snapshot back while the recording goes on. The running take holds everything the snapshot does and more, so it
// stays. Takes only ever grow at the end, so "the same take" is "starts with the same text".
namespace TakeText
{
   inline bool RunningTakeHolds(bool recording, const std::string& running, const std::string& saved)
   {
      return recording && !saved.empty() && running.compare(0, saved.size(), saved) == 0;
   }
}
