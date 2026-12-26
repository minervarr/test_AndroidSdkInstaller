// SPDX-License-Identifier: AGPL-3.0-or-later
// C++ side of the conformance tests: prints the same canonical text as oracle_probe.py for each command.
//   human N...                      archives XML ARCH            sortkey V...          stable XML ARCH
//   family XML ARCH PREFIX          resolve XML ARCH PREFIX WANT plan XML ARCH HOME TOOLS PT API PLAT BT NDK
//   sha1 FILE                       env DIR NDK                  java                  install ZIP DEST
//   manifest CACHE                  download URL DEST SHA1 SIZE FORCE
// ARCH "none" = no CPU filtering; "-" = unset option; WANT "@None" = no version requested.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

#include "android_sdk/sdk.hh"

namespace fs = std::filesystem;
using namespace sdk;

namespace {
std::optional<std::string> none(const std::string& v) { return v == "-" ? std::nullopt : std::optional<std::string>(v); }

std::string line(const Archive& a) {
  return a.path + "|" + a.version + "|" + a.url + "|" + std::to_string(a.size) + "|" + a.sha1;
}

Packages archives(const std::string& xml_path, const std::string& arch) {
  return load_archives(xml::parse_file(xml_path), arch == "none" ? std::nullopt : std::optional<std::string>(arch));
}

std::string escape(std::string s) {
  std::string out;
  for (char c : s) out += c == '\n' ? std::string("\\n") : std::string(1, c);
  return out;
}

std::vector<std::string> tree(const fs::path& root) {
  std::vector<std::string> rows;
  for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator(); ++it) {
    const fs::path& p = it->path();
    std::string rel = p.lexically_relative(root).generic_string();
    if (fs::is_symlink(p)) {
      rows.push_back(rel + " l -> " + fs::read_symlink(p).string());
    } else if (fs::is_directory(p)) {
      rows.push_back(rel + " d");
    } else {
      std::ifstream in(p, std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      std::string data = ss.str();
      bool x = (fs::status(p).permissions() & fs::perms::owner_exec) != fs::perms::none;
      rows.push_back(rel + " f " + std::to_string(data.size()) + " " + (x ? "1" : "0") + " " + sha1_hex(data));
    }
  }
  std::sort(rows.begin(), rows.end());
  return rows;
}

struct NoNet : Http {
  long get(const std::string&, unsigned long long, const std::function<void(long, long long)>&,
           const std::function<void(const char*, std::size_t)>&) override {
    throw NetError("network");
  }
};
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  std::string cmd = argv[1];
  std::vector<std::string> a(argv + 2, argv + argc);
  if (cmd == "human") {
    for (auto& v : a) std::cout << human(std::stod(v)) << "\n";
  } else if (cmd == "archives") {
    Packages pk = archives(a[0], a[1]);
    for (auto& x : pk.items()) std::cout << line(x) << "\n";
  } else if (cmd == "sortkey") {
    for (auto& v : a) {
      std::string s;
      for (long long k : sort_key(v)) s += (s.empty() ? "" : ",") + std::to_string(k);
      std::cout << s << "\n";
    }
  } else if (cmd == "stable") {
    Packages pk = archives(a[0], a[1]);
    for (auto& x : pk.items()) std::cout << x.path << " " << is_stable(x) << "\n";
  } else if (cmd == "family") {
    for (auto& x : family(archives(a[0], a[1]), a[2])) std::cout << x.version << "\n";
  } else if (cmd == "resolve") {
    Packages pkgs = archives(a[0], a[1]);
    try {
      auto r = resolve(pkgs, a[2], a[3] == "@None" ? std::nullopt : std::optional<std::string>(a[3]));
      std::cout << (r ? "OK " + line(*r) : std::string("NONE")) << "\n";
    } catch (const ResolveError& e) {
      std::cout << "ERR " << escape(e.what()) << "\n";
    }
  } else if (cmd == "plan") {
    Options o;
    o.home = a[2];
    o.tools = none(a[3]);
    o.no_platform_tools = a[4] == "1";
    o.api = none(a[5]).value_or("");
    o.platform = none(a[6]).value_or("");
    o.build_tools = none(a[7]);
    o.ndk = none(a[8]);
    try {
      for (auto& s : build_plan(o, archives(a[0], a[1])))
        std::cout << s.kind << "|" << path_text(s.dest) << "|" << s.archive.path << "|" << is_installed(s) << "\n";
    } catch (const ResolveError& e) {
      std::cout << "ERR " << escape(e.what()) << "\n";
    }
  } else if (cmd == "sha1") {
    std::cout << sha1_file(a[0]) << "\n";
  } else if (cmd == "env") {
    fs::path env = write_env(a[0], none(a[1]).value_or(""));
    std::ifstream in(env);
    std::cout << in.rdbuf();
  } else if (cmd == "java") {
    auto d = java_details();
    std::cout << (d ? "major=" + std::to_string(d->major) : std::string("NONE")) << "\n";
  } else if (cmd == "install") {
    CommandUnzipper u;
    install(u, a[0], a[1]);
    for (auto& r : tree(a[1])) std::cout << r << "\n";
  } else if (cmd == "manifest") {
    NoNet net;
    try {
      auto root = fetch_manifest(a[0], false, net);
      std::cout << root.find_all("remotePackage").size() << "\n";
    } catch (const NetError&) {
      std::cout << "ERR fetch\n";
    }
  } else if (cmd == "download") {
    auto http = make_curl_http();
    if (!http) { std::cout << "ERR no curl\n"; return 3; }
    Events ev;
    ev.sleep = [](int) {};
    try {
      fs::path p = download(*http, a[0], a[1], a[2], std::stoull(a[3]), a[4] == "1", ev);
      std::ifstream in(p, std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      std::cout << "ok " << ss.str().size() << " " << sha1_hex(ss.str()) << "\n";
    } catch (const DownloadError&) {
      std::cout << "ERR DownloadError\n";
    }
  } else {
    std::cerr << "unknown command " << cmd << "\n";
    return 2;
  }
  return 0;
}
