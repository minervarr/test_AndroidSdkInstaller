// SPDX-License-Identifier: AGPL-3.0-or-later
// Conformance: the C++ core and the Python reference core run on the same OFFLINE fixtures and must print the same
// text. Each case calls probe (C++) and oracle_probe.py (Python reference) and compares stdout and exit status.
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "android_sdk/util.hh"
#include "check.hh"

namespace fs = std::filesystem;
using namespace sdk;

namespace {
const std::string kProbe = SDK_PROBE;
const std::string kPython = SDK_PYTHON;       // empty: no interpreter, the whole file is skipped
const std::string kOracle = SDK_ORACLE;
const std::string kRef = SDK_REFERENCE_DIR;
const fs::path kFix = SDK_FIXTURES;
const fs::path kTmp = SDK_TEST_TMP;

fs::path fresh(const std::string& name) {
  fs::path d = kTmp / ("conf_" + name);
  fs::remove_all(d);
  fs::create_directories(d);
  return d;
}

// Runs both implementations; `subst` replaces the token @D@ by a different scratch directory for each side, so
// that two installs never see each other's files.
struct Pair { ProcessResult cpp, py; };
Pair both(std::vector<std::string> args, const fs::path& dir_cpp = {}, const fs::path& dir_py = {}) {
  auto fill = [&](const fs::path& dir) {
    std::vector<std::string> out;
    for (auto a : args) {
      for (std::size_t p; (p = a.find("@D@")) != std::string::npos;) a.replace(p, 3, dir.string());
      out.push_back(a);
    }
    return out;
  };
  std::vector<std::string> c{kProbe}, p{kPython, "-B", "-I", kOracle, kRef};
  for (auto& a : fill(dir_cpp)) c.push_back(a);
  for (auto& a : fill(dir_py)) p.push_back(a);
  return {run_process(c, 120), run_process(p, 120)};
}

// Same output on both sides; returns it for extra literal checks.
std::string same(std::vector<std::string> args, const fs::path& dc = {}, const fs::path& dp = {}, bool allow_empty = false) {
  Pair r = both(std::move(args), dc, dp);
  bool ok = r.cpp.exit_code == 0 && r.py.exit_code == 0 && r.cpp.out == r.py.out && (allow_empty || !r.cpp.out.empty());
  if (!ok) {
    std::fprintf(stderr, "---- C++ (exit %d) ----\n%s%s\n---- Python (exit %d) ----\n%s%s\n", r.cpp.exit_code,
                 r.cpp.out.c_str(), r.cpp.err.c_str(), r.py.exit_code, r.py.out.c_str(), r.py.err.c_str());
  }
  CHECK(ok);
  return r.cpp.out;
}
std::string xml() { return (kFix / "repository_small.xml").string(); }
bool have_python() { return !kPython.empty(); }
}  // namespace

CR_TEST(conformance_human) {
  if (!have_python()) return;
  same({"human", "0", "1", "512", "1023", "1023.6", "1024", "1536", "1048576", "1572864", "1073741824",
        "5368709120", "1099511627776", "0.5", "2.5", "3.5"});
}

CR_TEST(conformance_sort_key) {
  if (!have_python()) return;
  same({"sortkey", "30.0.16248370", "android-36", "36.0.0-rc1", "r27c", "1..2", "1.2.3", "android-37.0", "7", "-", "a-b.c"});
}

CR_TEST(conformance_manifest_archives_for_each_cpu) {
  if (!have_python()) return;
  for (const char* arch : {"x64", "aarch64", "none", "riscv"}) {
    std::string out = same({"archives", xml(), arch});
    CHECK(out.find("ndk;30.0.1|30.0.1|https://dl.google.com/android/repository/android-ndk-r30-linux.zip|70|") !=
          std::string::npos);
  }
  same({"stable", xml(), "x64"});
}

CR_TEST(conformance_family_and_resolve) {
  if (!have_python()) return;
  for (const char* prefix : {"ndk;", "platforms;", "build-tools;", "cmdline-tools;", "platform-tools", "emulator", "nothing;"})
    same({"family", xml(), "x64", prefix}, {}, {}, true);
  struct C { const char* prefix; const char* want; };
  const C cases[] = {
      {"ndk;", "@None"}, {"ndk;", "latest"}, {"ndk;", "none"}, {"ndk;", "r27c"}, {"ndk;", "r27d"}, {"ndk;", "r30"},
      {"ndk;", "r99"}, {"ndk;", "30.0.1"}, {"ndk;", "9.9"}, {"ndk;", " r29 "}, {"ndk;", "r27"},
      {"platforms;", "36"}, {"platforms;", "android-35"}, {"platforms;", "37.0"}, {"platforms;", "CinnamonBun"},
      {"platforms;", "latest"}, {"platforms;", "@None"}, {"platforms;", " 36 "}, {"platforms;", "999"},
      {"nothing;", "@None"}, {"nothing;;", "@None"}, {"sources;", "@None"},
      {"build-tools;", "36.0.0"}, {"build-tools;", "99"}, {"build-tools;", "@None"}, {"build-tools;", "36.1.0-rc1"},
      {"cmdline-tools;", "latest"}, {"cmdline-tools;", "@None"}, {"cmdline-tools;", "19.0"},
      {"platform-tools", "@None"}, {"emulator", "@None"}};
  for (const C& c : cases) same({"resolve", xml(), "x64", c.prefix, c.want});
  same({"resolve", xml(), "aarch64", "ndk;", "r27c"});
  same({"resolve", xml(), "aarch64", "emulator", "@None"});
}

CR_TEST(conformance_plan) {
  if (!have_python()) return;
  fs::path home = fresh("plan");
  fs::create_directories(home / "platform-tools");
  std::ofstream(home / "platform-tools" / "adb") << "x";
  fs::create_directories(home / "ndk" / "30.0.1");
  std::ofstream(home / "ndk" / "30.0.1" / "ndk-build") << "x";
  std::string h = home.string();
  std::string messy = h + "//sub/./x/";
  struct C { std::vector<std::string> a; };
  // HOME TOOLS NO_PT API PLATFORM BUILD_TOOLS NDK
  const std::vector<std::vector<std::string>> cases = {
      {h, "-", "0", "-", "-", "36.0.0", "-"},
      {h, "latest", "1", "-", "-", "none", "none"},
      {h, "none", "0", "35", "android-37.0", "35.0.1", "r27c"},
      {h, "19.0", "0", "-", "android-37.0", "-", "27.3.13750724"},
      {h, "-", "0", "-", "36", "36.0.0", "r30"},
      {h, "-", "0", "99", "-", "36.0.0", "-"},
      {h, "-", "0", "-", "-", "7.7.7", "-"},
      {h, "-", "0", "-", "-", "36.0.0", "r1"},
      {messy, "-", "1", "-", "-", "none", "none"},
      {"~/sdk", "-", "1", "-", "-", "none", "none"},
  };
  for (auto& c : cases) {
    std::vector<std::string> a{"plan", xml(), "x64"};
    a.insert(a.end(), c.begin(), c.end());
    same(a);
  }
}

CR_TEST(conformance_sha1_and_env) {
  if (!have_python()) return;
  fs::path d = fresh("sha1");
  { std::ofstream(d / "empty"); }
  { std::ofstream o(d / "big", std::ios::binary); std::string s(3 * 1000 * 1000 + 17, 'z'); for (std::size_t i = 0; i < s.size(); i += 251) s[i] = char(i); o << s; }
  for (const fs::path& f : {d / "empty", d / "big", kFix / "tiny_ndk.zip", kFix / "repository_small.xml"}) same({"sha1", f.string()});
  CHECK_EQ(same({"sha1", (d / "empty").string()}), "da39a3ee5e6b4b0d3255bfef95601890afd80709\n");
  // env.sh prints the home it was written in, so both sides use the same directory one after the other.
  for (const char* ndk : {"30.0.1", "-", "", "27.2.12479018"}) {
    fs::path e = fresh("env");
    std::string out = same({"env", e.string(), ndk});
    CHECK_EQ(out.find("NDK") != std::string::npos, std::string(ndk) != "-" && std::string(ndk) != "");
  }
  fs::path e = fresh("env");
  std::string out = same({"env", e.string(), "30.0.1"});
  CHECK(out.find("export ANDROID_NDK_ROOT=\"$ANDROID_NDK_HOME\"\n") != std::string::npos);
}

CR_TEST(conformance_java_detection) {
  if (!have_python()) return;
  struct J { const char* name; const char* body; };
  const J javas[] = {
      {"j21", "echo 'openjdk version \"21.0.2\" 2024-01-16' >&2"},
      {"j8", "echo 'java version \"1.8.0_292\"' >&2"},
      {"j17s", "echo 'openjdk version \"17\"' >&2"},
      {"stdout", "echo 'openjdk version \"25.0.1\"'"},
      {"garbage", "echo hello >&2"},
      {"dead", "exit 3"},
      {"one", "echo 'java version \"1\"' >&2"},
  };
  const char* old = std::getenv("PATH");
  std::string saved = old ? old : "";
  for (const J& j : javas) {
    fs::path bin = fresh(std::string("java_") + j.name);
    {
      std::ofstream o(bin / "java");
      o << "#!/bin/sh\n" << j.body << "\n";
    }
    fs::permissions(bin / "java", fs::perms::owner_all);
    setenv("PATH", (bin.string() + ":/usr/bin:/bin").c_str(), 1);
    std::string out = same({"java"});
    CHECK(out.rfind("major=", 0) == 0);
  }
  fs::path empty = fresh("java_none");
  setenv("PATH", empty.c_str(), 1);
  CHECK_EQ(same({"java"}), "NONE\n");
  setenv("PATH", saved.c_str(), 1);
}

CR_TEST(conformance_install) {
  if (!have_python()) return;
  if (!which("unzip") && !which("bsdtar")) return;
  for (const char* zip : {"tiny_ndk.zip", "flat_tools.zip"}) {
    fs::path dc = fresh(std::string("inst_c_") + zip), dp = fresh(std::string("inst_p_") + zip);
    for (const fs::path& d : {dc, dp}) {                     // a previous install that must be replaced
      fs::create_directories(d / "out");
      std::ofstream(d / "out" / "stale.txt") << "old";
    }
    std::string out = same({"install", (kFix / zip).string(), "@D@/out"}, dc, dp);
    CHECK(out.find("stale.txt") == std::string::npos);
    if (std::string(zip) == "tiny_ndk.zip") {
      CHECK(out.find("toolchains/cc l -> clang") != std::string::npos);
      CHECK(out.find("__MACOSX") == std::string::npos);
      CHECK(out.find("ndk-build f 21 1 ") == 0 || out.find("\nndk-build f 21 1 ") != std::string::npos);
    }
  }
}

CR_TEST(conformance_fetch_manifest_cache) {
  if (!have_python()) return;
  fs::path d = fresh("manifest");
  fs::copy_file(kFix / "repository_small.xml", d / "fresh.xml");
  std::string out = same({"manifest", (d / "fresh.xml").string()});
  CHECK(std::atoi(out.c_str()) > 20);
  fs::copy_file(kFix / "repository_small.xml", d / "stale.xml");
  fs::last_write_time(d / "stale.xml", fs::file_time_type::clock::now() - std::chrono::hours(30));
  CHECK_EQ(same({"manifest", (d / "stale.xml").string()}), "ERR fetch\n");
}

int main(int argc, char** argv) { return crt::run_all(argc, argv); }
