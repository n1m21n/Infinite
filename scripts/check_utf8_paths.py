#!/usr/bin/env python3
"""W1 ratchet: no narrow file opens in code that Windows compiles.

Engine paths are UTF-8 std::string. On Windows, std::ifstream/ofstream(std::string)
and fopen() read the path in the ANSI code page, so a user called José or a folder
named テスト silently fails to load or save. Open through AppPaths::FsPath(path)
(streams) or AppPaths::OpenFile(path, mode) (FILE*), see src/platform/AppPaths.h.

Skipped: macOS-only (.mm) and Linux-only (src/platform/linux/) sources, and tests.
ALLOW lists the lines that are already safe: the argument is a std::filesystem::path,
or the call sits in a non-Windows #else branch.

Usage: python3 scripts/check_utf8_paths.py   (exit 1 and a list when it finds one)
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SKIP_DIRS = ("src/platform/linux/", "src/platform/mac/", "src/app/selftest/",
             # plugin check tools: developer binaries run on the build machine, like tests
             "src/plugin/shell/ShellCheck.cpp", "src/plugin/shell/TestLicense.cpp", "src/plugin/engine/PluginEngineCheck.cpp", "src/plugin/shell/KeepHostCheck.cpp")
SAFE_ARG = re.compile(r"^(AppPaths::)?FsPath\(|u8path\(|Utf8ToWide\(|WPATH\(")
OPEN = re.compile(r"std::(i|o)?fstream(\s+\w+)?\s*\(|(?<![\w_])(std::)?fopen\s*\(|\.open\s*\(")

# (file, stripped source line) pairs that are fine as written.
ALLOW = {
    ("src/app/Startup.cpp", 'const auto touch = [&](const char* name) { std::ofstream(dir / name) << "x"; };'),
    ("src/core/Extensions.cpp", 'std::ofstream(f).put(\'x\');'),
    ("src/core/Extensions.cpp", 'FILE* f = fopen(target.c_str(), "wb");'),
    ("src/app/panels/Diagnostics.cpp", "std::ifstream f(p, std::ios::binary);"),
    ("src/core/ShareBundle.cpp", "std::ofstream f(dest, std::ios::binary);"),
    ("src/app/graph/LearningLog.cpp", "std::ifstream f(p);"),
    ("src/app/graph/LearningLog.cpp", "std::ifstream f(file);"),
    ("src/nodes/LooperNode.cpp", "std::ofstream f(tmp, std::ios::binary | std::ios::trunc);"),
    # tmp is a std::filesystem::path made by AppPaths::FsPath.
    ("src/audio/FloatWav.cpp", "std::ofstream f(tmp, std::ios::binary | std::ios::trunc);"),
    ("src/platform/common/SingleInstance.h", "std::ofstream f(tmp, std::ios::binary | std::ios::trunc);"),
    ("src/platform/common/SingleInstance.h", "std::ifstream f(req, std::ios::binary);"),
    ("src/platform/common/PathOpen.h", "return std::fopen(pathUtf8.c_str(), mode);"),
    ("src/platform/common/PathOpen.h", "return std::ifstream(pathUtf8, mode);"),
    ("src/platform/AppPaths.h", "return std::fopen(utf8.c_str(), mode);"),
    ("src/audio/AudioFileWriter.cpp", "return fopen(path.c_str(), mode);"),
    # entry.path() is a std::filesystem::path; /dev/null is in the non-Windows #else branch;
    # the eval tool takes its own argv; /proc exists only on Linux.
    ("src/core/InfiniteCli.cpp", "std::ifstream in(entry.path());"),
    ("src/core/InfiniteCli.cpp", 'if (FILE* none = fopen("/dev/null", "r"))'),
    ("src/core/chat/FindEval.cpp", "std::ifstream f(argv[1]);"),
    ("src/platform/common/ProcessTree.cpp", 'std::ifstream in("/proc/" + std::to_string(pid) + "/stat");'),
    # already std::filesystem::path (P() and the licence paths are u8path, tmp is copied from them).
    ("src/core/DawPluginInstall.cpp", "std::ifstream f(P(RecordPath()), std::ios::binary);"),
    ("src/core/DawPluginInstall.cpp", "std::ofstream f(tmp, std::ios::binary | std::ios::trunc);"),
    ("src/core/License.cpp", 'std::ifstream f(AppPaths::FsPath(Dir()) / "license-test-key.hex");'),
    ("src/core/License.cpp", "std::ifstream f(p, std::ios::binary);"),
    ("src/core/License.cpp", "std::ofstream f(tmp, std::ios::binary | std::ios::trunc);"),
    # sketch-check is a developer CLI that takes its own argv.
    ("src/core/sketch/SketchCheck.cpp", 'if (FILE* fp = std::fopen(path.c_str(), "wb"))'),
    ("src/core/sketch/SketchCheck.cpp", 'if (FILE* fp = std::fopen(argv[1], "wb"))'),
    # f, file and files.front() are std::filesystem::path.
    ("src/app/panels/View2DSelfCheck3.cpp", "std::ofstream(f, std::ios::binary).write(bytes.data(), (std::streamsize)bytes.size());"),
    ("src/app/panels/View2DHistory.cpp", "std::ofstream f(file, std::ios::binary);"),
    ("src/nodes/DrumSequencerNode.cpp", "std::ifstream f(files.front());"),
    # LoadIes takes a std::filesystem::path; both callers build it with AppPaths::FsPath.
    ("src/engine/Ies.h", "std::ifstream f(path, std::ios::binary);"),
    # srcPath, spvPath and logPath are std::filesystem::path.
    ("src/engine/rhi/VulkanDevice.cpp", "std::ofstream f(srcPath, std::ios::binary);"),
    ("src/engine/rhi/VulkanDevice.cpp", "std::ifstream f(spvPath, std::ios::binary);"),
    ("src/engine/rhi/VulkanDevice.cpp", "std::ifstream f(logPath, std::ios::binary);"),
}


def first_arg(text, start):
   depth, j = 1, start
   while j < len(text) and depth:
      c = text[j]
      if c == "(":
         depth += 1
      elif c == ")":
         depth -= 1
         if depth == 0:
            break
      elif c == "," and depth == 1:
         break
      j += 1
   return text[start:j].strip()


def main():
   found = []
   for path in sorted((ROOT / "src").rglob("*")):
      if path.suffix not in (".cpp", ".h", ".hpp"):
         continue
      rel = path.relative_to(ROOT).as_posix()
      if rel.startswith(SKIP_DIRS) or "Tests" in path.name or "Test" in path.stem.split("_")[-1:]:
         continue
      text = path.read_text(encoding="utf-8", errors="replace")
      lines = text.splitlines()
      for m in OPEN.finditer(text):
         arg = first_arg(text, m.end())
         line_no = text.count("\n", 0, m.start()) + 1
         line = lines[line_no - 1].strip()
         if line.startswith("//") or line.startswith("*"):
            continue
         if m.group(0).startswith("std::") and "stream" in m.group(0) and (arg.startswith("const ") or arg == ""):
            continue  # a declaration such as `std::ifstream OpenIfstreamUtf8(const std::string& p)`
         if SAFE_ARG.search(arg) or (rel, line) in ALLOW:
            continue
         found.append(f"{rel}:{line_no}: {line}")
   if found:
      print("Narrow file opens (use AppPaths::FsPath / AppPaths::OpenFile, see scripts/check_utf8_paths.py):")
      print("\n".join(found))
      return 1
   print("check_utf8_paths: no narrow file opens")
   return 0


if __name__ == "__main__":
   sys.exit(main())
