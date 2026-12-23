#pragma once

namespace Platform
{
   // Set for a job that only lists nodes: a node body that wants the MIDI, audio, camera or Syphon devices gets an
   // empty list, not a call to a system service that may never answer in a sandbox.
   inline bool gNoDevices = false;
}
