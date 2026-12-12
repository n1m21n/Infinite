#pragma once

namespace app
{
   // `Infinite --file-picker ...`: Infinite's own file browser in a window of its own, the last
   // fallback for Linux file dialogs (see FilePickerProcess.cpp). argv starts after "--file-picker".
   // Prints the chosen paths on stdout. Returns 0 chosen, 1 cancelled, 2 no window could open.
   int RunFilePickerProcess(int argc, char** argv);
}
