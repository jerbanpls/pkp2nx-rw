#!/usr/bin/env python3
"""Unpack and smoke-test PKP2NX-macos-arm64.zip with Homebrew/toolchain paths off PATH."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "tools/engine")]
import o2n_fetch


def check_files(folder, names):
    for name in names:
        path = folder / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"missing or empty {path}")


def is_macho(path):
    if not path.is_file() or path.is_symlink():
        return False
    try:
        with path.open("rb") as f:
            magic = f.read(4)
        return magic in (b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
                         b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca")
    except OSError:
        return False


def check_macho_tree(tree):
    bad = []
    count = 0
    for p in sorted(tree.rglob("*")):
        if not is_macho(p):
            continue
        count += 1
        r = subprocess.run(["otool", "-L", str(p)], capture_output=True, text=True, check=True)
        for line in r.stdout.splitlines()[1:]:
            dep = line.strip().split(" (", 1)[0]
            if dep.startswith(("/opt/homebrew/", "/usr/local/")):
                bad.append(f"{p.relative_to(tree)} links {dep}")
    if bad:
        raise ValueError("Mach-O dependencies escape system paths:\n  " + "\n  ".join(bad))
    return count


def result(output):
    events = [json.loads(line) for line in output.splitlines()]
    if not events or events[-1].get("t") != "end" or not events[-1].get("ok"):
        raise ValueError("command did not finish successfully")
    return next(event["data"] for event in events if event["t"] == "result")


def test(archive):
    with tempfile.TemporaryDirectory(prefix="o2n mac ") as work:
        tmp = Path(work)
        root, home = tmp / "app", tmp / "home"
        root.mkdir()
        home.mkdir()
        subprocess.run(["unzip", "-q", str(archive), "-d", str(root)], check=True)

        app_bundle = root / "PKP2NX.app"
        contents = app_bundle / "Contents"
        macos_dir = contents / "MacOS"
        res_dir = contents / "Resources"
        payload = res_dir / "share/ounce2nx/payload"
        runtime = payload / "python"
        py = runtime / "bin/python3"
        fetch = res_dir / "engine/o2n_fetch.py"

        subprocess.run(["xattr", "-cr", str(app_bundle)], check=True)
        subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app_bundle)], check=True)

        check_files(contents, ["Info.plist", "MacOS/ounce2nx-gui",
                               "Resources/engine/o2n_fetch.py",
                               "Resources/resources/licenses/README.txt"])
        licenses = res_dir / "resources/licenses"
        check_files(licenses, ["PKP2NX-GPLv3.txt", "Ounce2NX.txt", "borealis-NOTICE.txt",
                               "SDL2.txt", "IBM-Plex.txt", "stb.txt", "portable-file-dialogs.txt",
                               "hacBrewPack.txt", "mbedtls.txt", "switch-tools.txt", "cJSON.txt",
                               "lz4-library.txt", "python/LICENSE.cpython.txt",
                               "python/LICENSE.openssl-3.txt"])
        for name in ("SDL2-wayland-protocols.txt", "type2-runtime.txt", "libfuse.txt",
                     "MinGW-w64-runtime.txt"):
            if (licenses / name).exists():
                raise ValueError(f"unexpected non-macOS licence in macOS bundle: {name}")

        count = check_macho_tree(app_bundle)
        print(f"test-macos-bundle: otool -L verified for {count} app and Python Mach-O files")

        doc = json.loads((payload / "payload.json").read_text(encoding="utf-8"))
        for key in ("source", "toolkit", "hacbrewpack_source"):
            name = doc[key]
            o2n_fetch.safe_name(name)
            if not re.fullmatch(r"[\w.+-]+\.zip", name, re.ASCII):
                raise ValueError(f"invalid payload ZIP filename: {name}")
            if o2n_fetch.file_sha256(payload / name) != doc[key + "_sha256"]:
                raise ValueError(f"payload checksum mismatch for {name}")

        env = {key: val for key, val in os.environ.items()
               if not key.upper().startswith(("O2N_", "PYTHON", "DOTNET_", "DEVKIT", "HOMEBREW"))}
        env.update(PATH="/usr/bin:/bin:/usr/sbin:/sbin",
                   HOME=str(home), TMPDIR=str(tmp))

        def run(*argv, expected=0):
            p = subprocess.run(argv, cwd=tmp, env=env, stdin=subprocess.DEVNULL,
                               capture_output=True, encoding="utf-8", errors="replace", timeout=120)
            if p.returncode != expected:
                raise ValueError(f"{Path(argv[0]).name} exited {p.returncode}\n{p.stdout}{p.stderr}")
            return p.stdout, p.stderr

        data_dir = home / "Library/Application Support/Ounce2NX"
        installed = result(run(py, "-I", "-B", "-X", "utf8", fetch, "bundled", payload, data_dir)[0])
        checkout, python = Path(installed["dir"]), Path(installed["python"])
        if (installed["commit"] != doc["commit"] or installed["existing"]
                or not checkout.is_relative_to(data_dir) or not python.is_relative_to(data_dir)):
            raise ValueError("the first-run installer did not create an independent checkout")
        check_files(checkout / "build/licenses", [
            "README.txt", "PKP2NX-GPLv3.txt", "Ounce2NX.txt", "libnx.txt", "newlib.txt",
            "libvpx-PATENTS.txt", "hacBrewPack.txt", "mbedtls.txt", "switch-tools.txt",
            "cJSON.txt", "uam.txt", "Ryujinx.txt", "dotnet.txt", "dotnet-ThirdPartyNotices.txt"])
        count = check_macho_tree(checkout)
        print(f"test-macos-bundle: otool -L verified for {count} installed toolkit Mach-O files")

        run(python, "-I", "-B", "-c", "import lz4.block; from backports import zstd")
        env["O2N_SHADER_PYTHON"] = str(python)
        doctor = checkout / "tools/engine/o2n_engine.py"
        if doc.get("source_tree") and doctor.read_bytes() != (res_dir / "engine/o2n_engine.py").read_bytes():
            raise ValueError("local engine differs from the installed source snapshot")
        checks = {c["id"]: c for c in result(
            run(python, "-I", "-B", "-X", "utf8", doctor, "--repo", checkout, "doctor")[0])["checks"]}
        for name in ("python", "runtime", "settings_app", "hacbrewpack", "switch_tools",
                     "shader_tools", "shader_python", "dotnet"):
            if checks.get(name, {}).get("status") != "ok":
                raise ValueError(f"doctor: {name}: {checks.get(name, {})}")
        if checks["dotnet"]["detail"] != "bundled":
            raise ValueError("doctor did not find the bundled .NET runtime")

        run(checkout / "external/xlate/o2n_xlate", "selftest")
        bin_dir = checkout / "external/bin"
        uam = bin_dir / "o2n-uam"
        changes = json.loads((checkout / "tools/shaders/uam/changes.json").read_text(encoding="utf-8"))
        if run(uam, "--o2n-id")[0].strip() != changes["changes"][-1]["id"]:
            raise ValueError("o2n-uam source ID differs from changes.json")
        shader = tmp / "test.comp"
        shader.write_text("#version 460\nlayout(local_size_x = 64) in;\n"
                          "layout(std430, binding = 0) buffer B { float v[]; };\n"
                          "void main() { v[gl_GlobalInvocationID.x] *= 2.0; }\n", encoding="utf-8")
        dksh = tmp / "test.dksh"
        run(uam, "-s", "comp", "-o", dksh, shader)
        if dksh.read_bytes()[:4] != b"DKSH":
            raise ValueError("o2n-uam did not produce a DKSH module")

        help_text = "".join(run(bin_dir / "hacbrewpack", "--help", expected=1))
        if "hacBrewPack v" not in help_text or "Usage:" not in help_text:
            raise ValueError("hacBrewPack help output is missing")
        npdm = tmp / "main.npdm"
        run(bin_dir / "npdmtool", checkout / "config/game.npdm.json", npdm)
        if npdm.read_bytes()[:4] != b"META":
            raise ValueError("npdmtool did not produce an NPDM")
        nacp = tmp / "control.nacp"
        run(bin_dir / "nacptool", "--create", "PKP2NX smoke test", "PKP2NX", "1.0", nacp)
        if nacp.stat().st_size != 0x4000 or not nacp.read_bytes().startswith(b"PKP2NX smoke test\0"):
            raise ValueError("nacptool did not produce the requested NACP")
    print("test-macos-bundle: install, codesign, otool, licences, Python, doctor and native tool smoke tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    if sys.platform != "darwin":
        parser.error("run on macOS")
    try:
        test(args.archive.resolve())
    except (OSError, ValueError, KeyError, StopIteration, subprocess.SubprocessError,
            zipfile.BadZipFile, o2n_fetch.Failure) as e:
        sys.exit(f"test-macos-bundle: {e}")


if __name__ == "__main__":
    main()
