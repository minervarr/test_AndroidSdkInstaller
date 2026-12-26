"""Oracle for the conformance tests: runs the Python reference core and prints a canonical text.

usage: python3 -B -I oracle_probe.py REFERENCE_DIR COMMAND [ARGS...]
The C++ probe (probe.cc) prints byte-identical text for the same command. See probe.cc for the commands.
"""
import contextlib
import io
import os
import sys
import time
import types
import urllib.request
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, sys.argv[1])
import android_sdk_core as core  # noqa: E402

cmd, args = sys.argv[2], sys.argv[3:]
time.sleep = lambda s: None                      # no retry back-off in tests


def none(v):
    return None if v == "-" else v


def archives(xml, arch):
    core.host_arch = lambda: none(arch) if arch != "none" else None
    return core.load_archives(ET.parse(xml).getroot())


def line(a):
    return f"{a.path}|{a.version}|{a.url}|{a.size}|{a.sha1}"


def tree(root: Path):
    rows = []
    for dirpath, dirnames, filenames in os.walk(root):
        for name in dirnames + filenames:
            p = Path(dirpath) / name
            rel = p.relative_to(root).as_posix()
            if p.is_symlink():
                rows.append(f"{rel} l -> {os.readlink(p)}")
            elif p.is_dir():
                rows.append(f"{rel} d")
            else:
                data = p.read_bytes()
                import hashlib
                rows.append(f"{rel} f {len(data)} {int(os.access(p, os.X_OK))} {hashlib.sha1(data).hexdigest()}")
    return sorted(rows)


if cmd == "human":
    for a in args:
        print(core.human(float(a)))
elif cmd == "archives":
    for a in archives(args[0], args[1]).values():
        print(line(a))
elif cmd == "sortkey":
    for v in args:
        print(",".join(str(x) for x in core.sort_key(v)))
elif cmd == "stable":
    for a in archives(args[0], args[1]).values():
        print(f"{a.path} {int(core.is_stable(a))}")
elif cmd == "family":
    for a in core.family(archives(args[0], args[1]), args[2]):
        print(a.version)
elif cmd == "resolve":
    pkgs = archives(args[0], args[1])
    try:
        r = core.resolve(pkgs, args[2], None if args[3] == "@None" else args[3])
        print("NONE" if r is None else "OK " + line(r))
    except SystemExit as e:
        print("ERR " + str(e.code).replace("\n", "\\n"))
elif cmd == "plan":
    xml, arch, home, tools, pt, api, plat, bt, ndk = args
    ns = types.SimpleNamespace(home=home, tools=none(tools), no_platform_tools=pt == "1", api=none(api),
                               platform=none(plat), build_tools=none(bt), ndk=none(ndk))
    try:
        for s in core.build_plan(ns, archives(xml, arch)):
            print(f"{s.kind}|{s.dest}|{s.archive.path}|{int(core.is_installed(s))}")
    except SystemExit as e:
        print("ERR " + str(e.code).replace("\n", "\\n"))
elif cmd == "sha1":
    print(core.sha1_file(Path(args[0])))
elif cmd == "env":
    sys.stdout.write(core.write_env(Path(args[0]), none(args[1])).read_text())
elif cmd == "java":
    d = core.java_details()
    print("NONE" if d is None else f"major={d[1]}")
elif cmd == "install":
    core.install(Path(args[0]), Path(args[1]))
    print("\n".join(tree(Path(args[1]))))
elif cmd == "manifest":
    def no_net(*a, **k):
        raise RuntimeError("network")
    urllib.request.urlopen = no_net
    with contextlib.redirect_stdout(io.StringIO()):
        try:
            root = core.fetch_manifest(Path(args[0]))
            out = f"{len(root.findall('remotePackage'))}"
        except RuntimeError:
            out = "ERR fetch"
    print(out)
elif cmd == "download":
    url, dest, sha1, size, force = args
    with contextlib.redirect_stdout(io.StringIO()):
        try:
            p = core.download(url, Path(dest), sha1, int(size), force == "1")
            data = p.read_bytes()
            import hashlib
            out = f"ok {len(data)} {hashlib.sha1(data).hexdigest()}"
        except core.DownloadError:
            out = "ERR DownloadError"
    print(out)
else:
    sys.exit("unknown command " + cmd)
