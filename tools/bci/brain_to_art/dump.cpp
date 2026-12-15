// Experiment harness (not in repo): runs the real BciDspEngine on the simulated brain
// (a sequence of moods) or a CSV recording and dumps per-frame pins + image column.
// Row layout (float32): t, label, pins[24], imageZ[160]  => 186 floats
#include "core/bci/BciDspEngine.h"
#include "core/bci/SyntheticCortex.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace Bci;
static void emit(FILE* o, double t, float lab, const float* pins, const TelemetrySnapshot& tel) {
  float row[186]; row[0] = (float)t; row[1] = lab;
  for (int i = 0; i < 24; ++i) row[2 + i] = pins[i];
  for (int i = 0; i < kImageColumnSize; ++i) row[26 + i] = tel.imageZ[i];
  fwrite(row, sizeof(float), 186, o);
}
int main(int argc, char** argv) {
  // usage: dump syn <seed> <out> <preset:seconds>...   |  dump csv <file> <out>
  BciDspEngine eng; eng.SetPersistProfile(false); eng.Reset(256.0);
  std::vector<SampleFrame> fr; float pins[kOutputPinCount]; TelemetrySnapshot tel;
  std::string mode = argv[1];
  if (mode == "syn") {
    SyntheticCortex s; s.Reset((uint32_t)atoi(argv[2])); FILE* o = fopen(argv[3], "wb"); FILE* raw = fopen((std::string(argv[3]) + ".raw").c_str(), "wb"); double t = 0;
    for (int a = 4; a < argc; ++a) {
      int p = atoi(argv[a]); double secs = atof(strchr(argv[a], ':') + 1);
      s.SetPreset((SyntheticPreset)p);
      size_t n = (size_t)(secs * 256.0);
      for (size_t k = 0; k + 12 <= n; k += 12) { s.Generate(12, 256.0, fr); for (auto& f : fr) fwrite(f.ch, sizeof(float), 4, raw); eng.Process(fr.data(), 12, pins, tel); t += 12 / 256.0; emit(o, t, (float)p, pins, tel); }
    }
    fclose(o); fclose(raw);
  } else {
    std::string err; SyntheticCortex s; if (!s.LoadCsv(argv[2], err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    FILE* o = fopen(argv[3], "wb"); double t = 0; size_t n = s.CsvFrameCount();
    for (size_t k = 0; k + 12 <= n; k += 12) { s.Generate(12, 256.0, fr); eng.Process(fr.data(), 12, pins, tel); t += 12 / 256.0; emit(o, t, -1.0f, pins, tel); }
    fclose(o);
  }
}
