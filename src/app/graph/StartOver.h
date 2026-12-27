#pragma once
// Play from the start, every node at its beginning, as an export starts (AudioTopology.cpp). Main thread.
namespace app
{
   void PlayStartingOver(double fromSeconds);   // plays a frame or two later, once the audio thread has let go of the nodes
   void CancelStartingOver();
   bool StartingOver();
   void StartOverPoll();   // once a frame
}
