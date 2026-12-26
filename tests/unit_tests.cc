// SPDX-License-Identifier: AGPL-3.0-or-later
// Unit tests of the C++ core. Offline: transports are scripted fakes, archives are tiny fixtures.
#include <algorithm>
#include <fstream>
#include <sstream>

#include "android_sdk/sdk.hh"
#include "check.hh"

namespace fs = std::filesystem;
using namespace sdk;

namespace {
const fs::path kTmp = SDK_TEST_TMP;
const fs::path kFix = SDK_FIXTURES;

fs::path fresh(const std::string& name) {
  fs::path d = kTmp / ("unit_" + name);
  fs::remove_all(d);
  fs::create_directories(d);
  return d;
}
std::string slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
void spit(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << s;
}
Packages fixture_pkgs(const char* arch = "x64") {
  return load_archives(xml::parse_file((kFix / "repository_small.xml").string()), std::string(arch));
}

// Scripted transport: each call pops one action. Serves `blob` honouring Range unless the action says not to.
struct Act {
  enum Kind { Serve, ServeIgnoringRange, Status, Fail, Truncated } kind = Serve;
  long status = 0;
  std::size_t truncate_at = 0;   // Truncated: bytes sent before the connection "ends" (status 200/206)
};
struct FakeHttp : Http {
  std::string blob;
  std::vector<Act> script;
  std::vector<unsigned long long> ranges;   // Range asked by each call
  int calls = 0;
  long get(const std::string&, unsigned long long range_from, const std::function<void(long, long long)>& h,
           const std::function<void(const char*, std::size_t)>& b) override {
    ranges.push_back(range_from);
    Act a = calls < static_cast<int>(script.size()) ? script[calls] : Act{};
    ++calls;
    switch (a.kind) {
      case Act::Fail: throw NetError("connection reset");
      case Act::Status: if (h) h(a.status, 0); return a.status;
      default: break;
    }
    std::size_t from = a.kind == Act::ServeIgnoringRange ? 0 : static_cast<std::size_t>(range_from);
    long status = from ? 206 : 200;
    std::string body = blob.substr(from);
    if (a.kind == Act::Truncated) body = body.substr(0, a.truncate_at);
    if (h) h(status, static_cast<long long>(body.size()));
    for (std::size_t i = 0; i < body.size(); i += 7) b(body.data() + i, std::min<std::size_t>(7, body.size() - i));
    return status;
  }
};
std::string make_blob(std::size_t n) {
  std::string s;
  for (std::size_t i = 0; i < n; ++i) s += static_cast<char>('a' + (i * 7 + i / 13) % 26);
  return s;
}
}  // namespace

// ---- helpers -------------------------------------------------------------------------------------------------

CR_TEST(sha1_known_vectors) {
  CHECK_EQ(sha1_hex(""), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  CHECK_EQ(sha1_hex("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
  CHECK_EQ(sha1_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
           "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
  Sha1 s;                                      // one million 'a', in odd pieces
  std::string piece(997, 'a');
  std::size_t left = 1000000;
  while (left) { std::size_t n = std::min(left, piece.size()); s.update(piece.data(), n); left -= n; }
  CHECK_EQ(s.hex_digest(), "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
  fs::path d = fresh("sha1");
  spit(d / "f", "abc");
  CHECK_EQ(sha1_file(d / "f"), "a9993e364706816aba3e25717850c26c9cd0d89d");
}

CR_TEST(human_formats_like_python) {
  CHECK_EQ(human(0), "0 B");
  CHECK_EQ(human(1023), "1023 B");
  CHECK_EQ(human(1024), "1.0 KiB");
  CHECK_EQ(human(1536), "1.5 KiB");
  CHECK_EQ(human(5.0 * 1024 * 1024), "5.0 MiB");
  CHECK_EQ(human(3.0 * 1024 * 1024 * 1024), "3.0 GiB");
  CHECK_EQ(human(2048.0 * 1024 * 1024 * 1024), "2048.0 GiB");
}

CR_TEST(path_text_matches_python_path_str) {
  CHECK_EQ(path_text("/a//b/./c/"), "/a/b/c");
  CHECK_EQ(path_text("a/b"), "a/b");
  CHECK_EQ(path_text("/"), "/");
  CHECK_EQ(path_text(""), ".");
}

CR_TEST(expand_user_uses_home) {
  setenv("HOME", "/home/tester", 1);
  CHECK_EQ(expand_user("~/Android/Sdk").string(), "/home/tester/Android/Sdk");
  CHECK_EQ(expand_user("~").string(), "/home/tester");
  CHECK_EQ(expand_user("/abs/~x").string(), "/abs/~x");
}

// ---- xml -----------------------------------------------------------------------------------------------------

CR_TEST(xml_reads_elements_attributes_text_entities) {
  auto r = xml::parse("<?xml version='1.0'?><!--c--><a x=\"1\" y='&lt;2&gt;'> hi &amp; <![CDATA[<raw>]]>&#65;&#x42;"
                      "<b>one</b><b/><c><d>deep</d></c>tail</a>");
  CHECK_EQ(r.name, "a");
  CHECK_EQ(std::string(*r.attr("x")), "1");
  CHECK_EQ(std::string(*r.attr("y")), "<2>");
  CHECK(!r.attr("z"));
  CHECK_EQ(r.text, " hi & <raw>AB");               // text before the first child only, like ElementTree
  CHECK_EQ(r.find_all("b").size(), 2u);
  CHECK_EQ(std::string(*r.find_text("b")), "one");
  CHECK_EQ(std::string(*r.find_text("c/d")), "deep");
  CHECK(r.find_text("c/zzz") == std::nullopt);
}

CR_TEST(xml_empty_element_has_empty_text_not_missing) {
  auto r = xml::parse("<a><b/><c></c></a>");
  CHECK_EQ(std::string(*r.find_text("b")), "");
  CHECK_EQ(std::string(*r.find_text("c")), "");
}

CR_TEST(xml_rejects_malformed_input) {
  const char* bad[] = {"", "<a>", "<a></b>", "<a><b></a></b>", "<a x=1/>", "<a>&nope;</a>", "<a/><b/>", "text",
                       "<a x='1' x='2'/>", "<a><!-- x </a>", "<a>&#0;</a>", "<a>&amp</a>"};
  for (const char* b : bad) {
    bool threw = false;
    try { xml::parse(b); } catch (const XmlError&) { threw = true; }
    if (!threw) std::fprintf(stderr, "accepted: %s\n", b);
    CHECK(threw);
  }
  std::string deep;
  for (int i = 0; i < 2000; ++i) deep += "<a>";
  bool threw = false;
  try { xml::parse(deep); } catch (const XmlError&) { threw = true; }
  CHECK(threw);                                    // depth limit, no stack overflow
}

// ---- manifest ------------------------------------------------------------------------------------------------

CR_TEST(manifest_keeps_linux_packages_of_this_cpu) {
  Packages p = fixture_pkgs("x64");
  CHECK(p.find("ndk;30.0.1"));
  CHECK(!p.find("ndk;26.0.1"));                    // obsolete
  CHECK(!p.find("ndk;28.0.1"));                    // macosx
  CHECK(!p.find("ndk;25.0.1"));                    // sha256 only
  CHECK(!p.find("extras;nodata"));                 // no checksum
  CHECK(p.find("ndk;24.0.1"));                     // no host-os is accepted
  CHECK(p.find("emulator"));
  CHECK(!p.find("emulator;aarch"));
  CHECK(!p.find("ndk;27.2.12479018-arm"));
  CHECK_EQ(std::string(p.find("platform-tools")->sha1), std::string(40, 'e'));   // repeated path: the later entry wins
  const Archive* c = p.find("extras;cdata");
  CHECK(c);
  if (c) {
    CHECK_EQ(c->size, 12u);
    CHECK_EQ(c->sha1, "0e0e0e");
    CHECK_EQ(c->url, std::string(kRepoBase) + "cdata.zip");
    CHECK_EQ(c->version, "cdata");
  }
  Packages arm = fixture_pkgs("aarch64");
  CHECK(arm.find("ndk;27.2.12479018-arm"));
  CHECK(arm.find("emulator;aarch"));
  CHECK(!arm.find("emulator"));
  CHECK(load_archives(xml::parse_file((kFix / "repository_small.xml").string()), std::nullopt).find("emulator;aarch"));
}

CR_TEST(manifest_keeps_insertion_order_when_a_path_repeats) {
  Packages p = fixture_pkgs();
  std::vector<std::string> order;
  for (auto& a : p.items()) order.push_back(a.path);
  auto pos = [&](const std::string& s) { return std::find(order.begin(), order.end(), s) - order.begin(); };
  CHECK(pos("platform-tools") < pos("platforms;android-36"));
  CHECK_EQ(std::count(order.begin(), order.end(), "platform-tools"), 1);
}

CR_TEST(manifest_bad_size_is_an_error) {
  auto r = xml::parse("<r><remotePackage path='a;1'><archives><archive><complete><size>12x</size>"
                      "<checksum type='sha1'>aa</checksum><url>u.zip</url></complete></archive></archives></remotePackage></r>");
  bool threw = false;
  try { load_archives(r, std::string("x64")); } catch (const ManifestError&) { threw = true; }
  CHECK(threw);
}

CR_TEST(fetch_manifest_uses_a_fresh_cache_and_fetches_a_stale_one) {
  fs::path d = fresh("fetch");
  fs::copy_file(kFix / "repository_small.xml", d / "m.xml");
  FakeHttp http;
  http.blob = "<r><remotePackage path='x;1'/></r>";
  auto root = fetch_manifest(d / "m.xml", false, http);
  CHECK_EQ(http.calls, 0);                         // fresh: no request
  CHECK(root.find_all("remotePackage").size() > 5);

  std::vector<std::string> log;
  Events ev;
  ev.log = [&](const std::string& s) { log.push_back(s); };
  root = fetch_manifest(d / "m.xml", true, http, ev, "http://x/m.xml");   // refresh
  CHECK_EQ(http.calls, 1);
  CHECK_EQ(root.find_all("remotePackage").size(), 1u);
  CHECK_EQ(log.size(), 1u);
  CHECK_EQ(log.empty() ? "" : log[0], "manifest: fetching http://x/m.xml");
  CHECK(!fs::exists(d / "m.xml.part"));

  fs::last_write_time(d / "m.xml", fs::file_time_type::clock::now() - std::chrono::hours(25));   // stale
  fetch_manifest(d / "m.xml", false, http);
  CHECK_EQ(http.calls, 2);

  FakeHttp bad;
  bad.script = {Act{Act::Status, 404}};
  bool threw = false;
  try { fetch_manifest(d / "other.xml", false, bad); } catch (const DownloadError&) { threw = true; }
  CHECK(threw);
  CHECK(!fs::exists(d / "other.xml"));
}

// ---- resolve -------------------------------------------------------------------------------------------------

CR_TEST(sort_key_orders_numbers_not_text) {
  CHECK(sort_key("30.0.16248370") > sort_key("9.9.99"));
  CHECK(sort_key("36.0.0") > sort_key("35.0.1"));
  CHECK_EQ(sort_key("android-36").size(), 2u);
  auto k1 = sort_key("android-36"), k2 = sort_key("36.0.0-rc1");
  CHECK_EQ(k1[0], -1);
  CHECK_EQ(k2.back(), -1);
}

CR_TEST(stable_detection_looks_at_version_and_url) {
  Packages p = fixture_pkgs();
  CHECK(is_stable(*p.find("ndk;30.0.1")));
  CHECK(!is_stable(*p.find("ndk;30.0.2")));        // beta only in the file name
  CHECK(!is_stable(*p.find("platforms;android-36-beta1")));
  CHECK(!is_stable(*p.find("build-tools;36.1.0-rc1")));
}

CR_TEST(resolve_latest_alias_and_newest_stable) {
  Packages p = fixture_pkgs();
  auto tools = resolve(p, "cmdline-tools;", std::nullopt);
  auto ndk = resolve(p, "ndk;", std::string("latest"));        // 30.0.2 is a beta
  auto bt = resolve(p, "build-tools;", std::nullopt);
  auto pt = resolve(p, "platform-tools", std::nullopt);
  CHECK(tools && ndk && bt && pt);
  CHECK_EQ(tools->path, "cmdline-tools;latest");
  CHECK_EQ(ndk->version, "30.0.1");
  CHECK_EQ(bt->version, "36.0.0");
  CHECK_EQ(pt->path, "platform-tools");
  CHECK(!resolve(p, "ndk;", std::string("none")));
}

CR_TEST(resolve_shortcuts_and_errors) {
  Packages p = fixture_pkgs();
  auto ver = [&](const char* prefix, const char* want) { return resolve(p, prefix, std::string(want))->version; };
  CHECK_EQ(ver("platforms;", "36"), "android-36");
  CHECK_EQ(ver("platforms;", " 35 "), "android-35");
  CHECK_EQ(ver("ndk;", "r27c"), "27.2.12479018");
  CHECK_EQ(ver("ndk;", "r27d"), "27.3.13750724");
  auto err = [&](const std::string& prefix, const std::optional<std::string>& want) {
    try { resolve(p, prefix, want); } catch (const ResolveError& e) { return std::string(e.what()); }
    return std::string("no error");
  };
  CHECK_EQ(err("ndk;", std::string("r99")), "error: no NDK release named r99");
  CHECK_EQ(err("emulators;", std::nullopt), "error: no emulators package in manifest");
  CHECK_EQ(err("nothing;;", std::nullopt), "error: no nothing package in manifest");
  std::string m = err("build-tools;", std::string("1.2.3"));
  CHECK(m.rfind("error: build-tools;1.2.3 not in manifest\navailable: 36.0.0, 35.0.1, 9.0.0", 0) == 0);
}

// ---- plan, env, java -----------------------------------------------------------------------------------------

CR_TEST(plan_default_has_five_steps_in_order) {
  Packages p = fixture_pkgs();
  fs::path home = fresh("plan");
  Options o;
  o.home = home.string();
  auto plan = build_plan(o, p);
  CHECK_EQ(plan.size(), 5u);
  std::vector<std::string> kinds;
  for (auto& s : plan) kinds.push_back(s.kind);
  CHECK((kinds == std::vector<std::string>{"cmdline-tools", "platform-tools", "platforms", "build-tools", "ndk"}));
  CHECK_EQ(plan[0].dest, home / "cmdline-tools" / "latest");
  CHECK_EQ(plan[2].dest, home / "platforms" / "android-36");
  CHECK_EQ(plan[4].dest, home / "ndk" / "30.0.1");
  for (auto& s : plan) CHECK(!is_installed(s));
  spit(home / "platform-tools" / "adb", "x");
  CHECK(is_installed(plan[1]));
  spit(home / "cmdline-tools" / "latest" / "bin" / "sdkmanager", "x");
  CHECK(is_installed(plan[0]));
}

CR_TEST(plan_options_skip_and_override) {
  Packages p = fixture_pkgs();
  Options o;
  o.home = (kTmp / "never").string();
  o.no_platform_tools = true;
  o.ndk = std::string("none");
  o.build_tools = std::string("none");
  o.tools = std::string("none");
  o.api = "35";
  o.platform = "android-37.0";                     // api wins over platform
  auto plan = build_plan(o, p);
  CHECK_EQ(plan.size(), 1u);
  CHECK_EQ(plan[0].archive.path, "platforms;android-35");
  o.api = "";
  plan = build_plan(o, p);
  CHECK_EQ(plan[0].archive.path, "platforms;android-37.0");
  o.platform = "";
  plan = build_plan(o, p);
  CHECK_EQ(plan[0].archive.path, "platforms;android-36");
  o.platform = "android-99";
  bool threw = false;
  try { build_plan(o, p); } catch (const ResolveError&) { threw = true; }
  CHECK(threw);
}

CR_TEST(write_env_with_and_without_ndk) {
  fs::path d = fresh("env");
  auto text = slurp(write_env(d, "30.0.1"));
  CHECK(text.find("export ANDROID_NDK_HOME=\"$ANDROID_HOME/ndk/30.0.1\"\n") != std::string::npos);
  CHECK(text.find("export ANDROID_NDK_ROOT=\"$ANDROID_NDK_HOME\"\n") != std::string::npos);
  CHECK(text.find("export ANDROID_HOME=\"" + d.string() + "\"\n") != std::string::npos);
  CHECK(text.rfind("export PATH=", text.size()) > text.find("ANDROID_NDK_ROOT"));
  text = slurp(write_env(d, ""));
  CHECK(text.find("NDK") == std::string::npos);
}

CR_TEST(java_major_parsing) {
  CHECK_EQ(parse_java_major("openjdk version \"21.0.2\" 2024-01-16"), 21);
  CHECK_EQ(parse_java_major("java version \"1.8.0_292\""), 8);
  CHECK_EQ(parse_java_major("openjdk version \"17\" 2021-09-14"), 17);
  CHECK_EQ(parse_java_major("java version \"1\""), 0);
  CHECK_EQ(parse_java_major("no version here"), 0);
}

// ---- download ------------------------------------------------------------------------------------------------

CR_TEST(download_plain_verify_and_cache) {
  fs::path d = fresh("dl_plain");
  FakeHttp h;
  h.blob = make_blob(100);
  std::vector<std::string> log;
  std::uint64_t last_done = 0, last_total = 0;
  Events ev;
  ev.log = [&](const std::string& s) { log.push_back(s); };
  ev.progress = [&](std::uint64_t done, std::uint64_t total, double) { last_done = done; last_total = total; };
  auto p = download(h, "http://x/a.zip", d / "sub" / "a.zip", sha1_hex(h.blob), 100, false, ev);
  CHECK_EQ(slurp(p), h.blob);
  CHECK(!fs::exists(d / "sub" / "a.zip.part"));
  CHECK_EQ(last_done, 100u);
  CHECK_EQ(last_total, 100u);
  CHECK_EQ(log.back(), "  saved   a.zip  (100 B, sha1 ok)");
  download(h, "http://x/a.zip", p, sha1_hex(h.blob), 100, false, ev);   // cached: no new request
  CHECK_EQ(h.calls, 1);
  CHECK_EQ(log.back(), "  cached  a.zip");
  download(h, "http://x/a.zip", p, sha1_hex(h.blob), 100, true, ev);    // force
  CHECK_EQ(h.calls, 2);
}

CR_TEST(download_resumes_from_a_part_file) {
  fs::path d = fresh("dl_resume");
  FakeHttp h;
  h.blob = make_blob(200);
  spit(d / "a.zip.part", h.blob.substr(0, 60));
  download(h, "u", d / "a.zip", sha1_hex(h.blob), 200);
  CHECK_EQ(h.ranges.size(), 1u);
  CHECK_EQ(h.ranges[0], 60u);
  CHECK_EQ(slurp(d / "a.zip"), h.blob);
}

CR_TEST(download_restarts_when_the_server_ignores_range) {
  fs::path d = fresh("dl_norange");
  FakeHttp h;
  h.blob = make_blob(150);
  h.script = {Act{Act::ServeIgnoringRange}};
  spit(d / "a.zip.part", h.blob.substr(0, 40));
  download(h, "u", d / "a.zip", sha1_hex(h.blob), 150);
  CHECK_EQ(slurp(d / "a.zip"), h.blob);
}

CR_TEST(download_retries_http_errors_and_network_errors_with_backoff) {
  fs::path d = fresh("dl_retry");
  FakeHttp h;
  h.blob = make_blob(80);
  h.script = {Act{Act::Status, 503}, Act{Act::Fail}, Act{Act::Serve}};
  std::vector<int> sleeps;
  std::vector<std::string> log;
  Events ev;
  ev.sleep = [&](int s) { sleeps.push_back(s); };
  ev.log = [&](const std::string& s) { log.push_back(s); };
  download(h, "u", d / "a.zip", sha1_hex(h.blob), 80, false, ev);
  CHECK_EQ(h.calls, 3);
  CHECK((sleeps == std::vector<int>{2, 4}));
  CHECK_EQ(log[0], "  retry 1/5 after HTTP 503");
  CHECK_EQ(log[1], "  retry 2/5 after connection reset");
}

CR_TEST(download_gives_up_after_five_attempts) {
  fs::path d = fresh("dl_giveup");
  FakeHttp h;
  h.blob = "x";
  h.script = std::vector<Act>(10, Act{Act::Status, 500});
  Events ev;
  ev.sleep = [](int) {};
  std::string what;
  try { download(h, "http://x/f.zip", d / "f.zip", "", 1, false, ev); } catch (const DownloadError& e) { what = e.what(); }
  CHECK_EQ(what, "http://x/f.zip: HTTP 500");
  CHECK_EQ(h.calls, 5);
  FakeHttp n;
  n.script = std::vector<Act>(10, Act{Act::Fail});
  what.clear();
  try { download(n, "http://x/f.zip", d / "f.zip", "", 1, false, ev); } catch (const DownloadError& e) { what = e.what(); }
  CHECK_EQ(what, "http://x/f.zip: connection reset");
}

CR_TEST(download_short_read_resumes_without_sleeping) {
  fs::path d = fresh("dl_short");
  FakeHttp h;
  h.blob = make_blob(120);
  h.script = {Act{Act::Truncated, 0, 50}, Act{Act::Serve}};
  int sleeps = 0;
  Events ev;
  ev.sleep = [&](int) { ++sleeps; };
  download(h, "u", d / "a.zip", sha1_hex(h.blob), 120, false, ev);
  CHECK_EQ(h.ranges.size(), 2u);
  CHECK_EQ(h.ranges[1], 50u);
  CHECK_EQ(sleeps, 0);
  CHECK_EQ(slurp(d / "a.zip"), h.blob);
}

CR_TEST(download_416_with_a_complete_part_file_is_success) {
  fs::path d = fresh("dl_416");
  FakeHttp h;
  h.blob = make_blob(90);
  spit(d / "a.zip.part", h.blob);                  // complete: the loop stops before asking at all
  download(h, "u", d / "a.zip", sha1_hex(h.blob), 90);
  CHECK_EQ(h.calls, 0);
  CHECK_EQ(slurp(d / "a.zip"), h.blob);
  fs::path d2 = fresh("dl_416b");
  FakeHttp h2;
  h2.blob = make_blob(90);
  h2.script = {Act{Act::Status, 416}, Act{Act::Serve}};
  spit(d2 / "a.zip.part", h2.blob.substr(0, 30));  // 416 but part is incomplete: it is a retried error
  Events ev;
  ev.sleep = [](int) {};
  download(h2, "u", d2 / "a.zip", sha1_hex(h2.blob), 90, false, ev);
  CHECK_EQ(slurp(d2 / "a.zip"), h2.blob);
}

CR_TEST(download_oversized_part_is_discarded) {
  fs::path d = fresh("dl_big");
  FakeHttp h;
  h.blob = make_blob(50);
  spit(d / "a.zip.part", make_blob(500));
  download(h, "u", d / "a.zip", sha1_hex(h.blob), 50);
  CHECK_EQ(h.ranges[0], 0u);
  CHECK_EQ(slurp(d / "a.zip"), h.blob);
}

CR_TEST(download_hash_mismatch_removes_the_part_and_fails) {
  fs::path d = fresh("dl_bad");
  FakeHttp h;
  h.blob = make_blob(64);
  std::string what;
  try { download(h, "u", d / "a.zip", std::string(40, '0'), 64); } catch (const DownloadError& e) { what = e.what(); }
  CHECK(what.rfind("a.zip: sha1 mismatch (expected 000", 0) == 0);
  CHECK(!fs::exists(d / "a.zip"));
  CHECK(!fs::exists(d / "a.zip.part"));
}

CR_TEST(download_without_expected_hash_or_size_accepts_the_body) {
  fs::path d = fresh("dl_nohash");
  FakeHttp h;
  h.blob = make_blob(33);
  download(h, "u", d / "a.zip", "", 0);
  CHECK_EQ(slurp(d / "a.zip"), h.blob);
}

// ---- install -------------------------------------------------------------------------------------------------

namespace {
struct FakeZip : Unzipper {
  std::vector<std::string> files;   // relative paths created in target
  void extract(const fs::path&, const fs::path& target) override {
    for (auto& f : files) spit(target / f, "data");
  }
};
}  // namespace

CR_TEST(install_drops_a_single_top_level_directory_and_macosx) {
  fs::path d = fresh("inst_one");
  FakeZip z;
  z.files = {"top/a.txt", "top/sub/b.txt", "__MACOSX/junk"};
  spit(d / "ndk" / "1" / "old.txt", "old");      // replaced
  install(z, "ignored.zip", d / "ndk" / "1");
  CHECK(fs::exists(d / "ndk" / "1" / "a.txt"));
  CHECK(fs::exists(d / "ndk" / "1" / "sub" / "b.txt"));
  CHECK(!fs::exists(d / "ndk" / "1" / "old.txt"));
  CHECK(!fs::exists(d / "ndk" / "1" / "top"));
  int hidden = 0;
  for (auto& e : fs::directory_iterator(d / "ndk")) if (e.path().filename().string()[0] == '.') ++hidden;
  CHECK_EQ(hidden, 0);                            // staging directory gone
}

CR_TEST(install_keeps_a_flat_layout_and_cleans_up_on_failure) {
  fs::path d = fresh("inst_flat");
  FakeZip z;
  z.files = {"adb", "lib/a.txt"};
  install(z, "x.zip", d / "pt");
  CHECK(fs::exists(d / "pt" / "adb"));
  CHECK(fs::exists(d / "pt" / "lib" / "a.txt"));
  struct Boom : Unzipper { void extract(const fs::path&, const fs::path&) override { throw ExtractError("boom"); } } boom;
  bool threw = false;
  try { install(boom, "x.zip", d / "other"); } catch (const ExtractError&) { threw = true; }
  CHECK(threw);
  CHECK(!fs::exists(d / "other"));
  int leftovers = 0;
  for (auto& e : fs::directory_iterator(d)) if (e.path().filename().string()[0] == '.') ++leftovers;
  CHECK_EQ(leftovers, 0);
}

CR_TEST(command_unzipper_extracts_a_real_zip_with_symlink_and_modes) {
  if (!which("unzip") && !which("bsdtar")) return;
  fs::path d = fresh("inst_real");
  CommandUnzipper u;
  install(u, kFix / "tiny_ndk.zip", d / "ndk" / "rX");
  CHECK(fs::exists(d / "ndk" / "rX" / "ndk-build"));
  CHECK(fs::is_symlink(d / "ndk" / "rX" / "toolchains" / "cc"));
  CHECK_EQ(fs::read_symlink(d / "ndk" / "rX" / "toolchains" / "cc").string(), "clang");
  CHECK((fs::status(d / "ndk" / "rX" / "ndk-build").permissions() & fs::perms::owner_exec) != fs::perms::none);
  CHECK(!fs::exists(d / "ndk" / "rX" / "__MACOSX"));
  Step s{"ndk", d / "ndk" / "rX", {}};
  CHECK(is_installed(s));
  bool threw = false;
  try { install(u, kFix / "does_not_exist.zip", d / "ndk" / "no"); } catch (const ExtractError&) { threw = true; }
  CHECK(threw);
}

CR_TEST(curl_transport_reports_connection_failure_as_net_error) {
  auto http = make_curl_http();
  if (!http) return;                              // built without libcurl
  bool threw = false;
  try {
    http->get("http://127.0.0.1:1/none", 0, nullptr, [](const char*, std::size_t) {});
  } catch (const NetError&) { threw = true; }
  CHECK(threw);
}

int main(int argc, char** argv) { return crt::run_all(argc, argv); }
