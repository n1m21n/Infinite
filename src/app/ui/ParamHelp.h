#pragma once

#include <string>

// Plain-words help for module knobs and sliders: what a param does, for someone who knows
// volume and pan but not unison. One table (ParamHelp.cpp), looked up by the module's type
// name and the knob's own label, so every body that draws a knob gets its tooltip without
// touching the body. The text is an English translation key; the caller runs it through T().
// Pure (no ImGui, no app state), so tests/platform/param_help_test.cpp checks it directly.
namespace ParamHelp
{
   // "##id" suffixes cut, a "##"-only label read as its id, lowercased, runs of spaces folded:
   // "mix  a-b" -> "mix a-b", "Detune##eng2" -> "detune".
   std::string NormalizeLabel(const char* label);

   // The help text for `label` on a module of `typeName`, or nullptr when the table has none
   // (the tooltip then shows only the range). An entry for that exact module wins over one for
   // its family (synths, audio effects, note modules, modulators), which wins over one for any
   // sound module, which wins over one for every module.
   const char* Find(const std::string& typeName, const char* label);

   // For the test: every type name the table names on its own, or through a family.
   bool IsKnownModule(const std::string& typeName);
   int EntryCount();
   const char* EntryScope(int i);
   const char* EntryLabels(int i);
   const char* EntryText(int i);
}
