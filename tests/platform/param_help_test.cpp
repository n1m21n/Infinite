// Plain-language knob help (src/app/ui/ParamHelp.cpp), without a window.
//   g++ -std=c++17 -I src tests/platform/param_help_test.cpp src/app/ui/ParamHelp.cpp -o param_help_test && ./param_help_test

#include "app/ui/ParamHelp.h"

#include <cstdio>
#include <cstring>
#include <string>

static int gFailures = 0;
#define CHECK(cond)                                                              \
   do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++gFailures; } } while (0)

static bool Has(const char* text, const char* part)
{
   return text != nullptr && std::strstr(text, part) != nullptr;
}

int main()
{
   // Labels are matched the way the knobs print them: hidden ids dropped, case and spacing folded.
   CHECK(ParamHelp::NormalizeLabel("##mix") == "mix");
   CHECK(ParamHelp::NormalizeLabel("Detune##x") == "detune");
   CHECK(ParamHelp::NormalizeLabel("  Vol   1 ") == "vol 1");

   // The knob from the request: unison on the Oscillator module.
   CHECK(ParamHelp::Find("Oscillator", "Unison") != nullptr);

   // A module's own entry wins over its family's.
   const char* analogVoices = ParamHelp::Find("Analog", "voices");
   CHECK(Has(analogVoices, "oscillator 1"));
   CHECK(Has(ParamHelp::Find("Reverb", "mix"), "effect"));
   const char* granularMix = ParamHelp::Find("Granular", "mix");
   CHECK(granularMix != nullptr && !Has(granularMix, "the effect you hear"));

   // Modules with no written help keep the plain range tip.
   CHECK(ParamHelp::Find("Not A Module", "mix") == nullptr);
   CHECK(ParamHelp::Find("Oscillator", "no such knob") == nullptr);
   CHECK(ParamHelp::Find("Oscillator", "") == nullptr);

   // Every module a help entry names is one the families know, and every entry has text and labels.
   int entries = ParamHelp::EntryCount();
   CHECK(entries > 100);
   for (int i = 0; i < entries; ++i)
   {
      std::string scope = ParamHelp::EntryScope(i);
      CHECK(ParamHelp::EntryText(i)[0] != '\0');
      CHECK(ParamHelp::EntryLabels(i)[0] != '\0');
      size_t start = 0;
      while (start <= scope.size())
      {
         size_t bar = scope.find('|', start);
         std::string token = scope.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
         if (token.empty() || (token[0] != '@' && token != "*"))
         {
            if (!ParamHelp::IsKnownModule(token))
               std::printf("unknown module in help scope: '%s'\n", token.c_str());
            CHECK(ParamHelp::IsKnownModule(token));
         }
         if (bar == std::string::npos)
            break;
         start = bar + 1;
      }
   }

   if (gFailures == 0)
      std::printf("param_help_test: all checks passed (%d entries)\n", entries);
   return gFailures == 0 ? 0 : 1;
}
