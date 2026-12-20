#!/usr/bin/env python3
"""Install and smoke-test a Windows portable ZIP with only System32 on PATH."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "tools/engine")]
import o2n_fetch
import o2n_pe


def check_files(folder, names):
    for name in names:
        path = folder / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"missing or empty {path}")


def result(output):
    events = [json.loads(line) for line in output.splitlines()]
    if not events or events[-1].get("t") != "end" or not events[-1].get("ok"):
        raise ValueError("command did not finish successfully")
    return next(event["data"] for event in events if event["t"] == "result")


def test(archive):
    with tempfile.TemporaryDirectory(prefix="o2n win ") as work:
        tmp = Path(work)
        root, home = tmp / "app", tmp / "home"
        root.mkdir()
        home.mkdir()
        with zipfile.ZipFile(archive) as z:
            o2n_fetch.unpack(z, o2n_fetch.check_entries(z), root)

        app = root / "bin"
        payload = root / "share/ounce2nx/payload"
        runtime = payload / "python"
        py = runtime / "python.exe"
        fetch = app / "engine/o2n_fetch.py"
        check_files(app, ["pkp2nx-gui.exe", "engine/o2n_fetch.py", "resources/licenses/README.txt"])
        licenses = app / "resources/licenses"
        check_files(licenses, ["PKP2NX-GPLv3.txt", "Ounce2NX.txt", "borealis-NOTICE.txt", "SDL2.txt", "IBM-Plex.txt",
                               "stb.txt", "portable-file-dialogs.txt", "MinGW-w64-runtime.txt",
                               "GCC-Runtime-Exception.txt", "winpthreads.txt", "hacBrewPack.txt",
                               "mbedtls.txt", "switch-tools.txt", "cJSON.txt", "lz4-library.txt",
                               "python/LICENSE.cpython.txt", "python/LICENSE.openssl-3.txt"])
        for name in ("SDL2-wayland-protocols.txt", "type2-runtime.txt", "libfuse.txt"):
            if (licenses / name).exists():
                raise ValueError(f"unexpected Linux licence in Windows bundle: {name}")
        count = o2n_pe.validate(o2n_pe.tree_files(root), (runtime.relative_to(root).as_posix(),))
        print(f"test-windows-bundle: PE imports verified for {count} app and Python files")

        doc = json.loads((payload / "payload.json").read_text(encoding="utf-8"))
        for key in ("source", "toolkit", "hacbrewpack_source"):
            name = doc[key]
            o2n_fetch.safe_name(name)
            if not re.fullmatch(r"[\w.+-]+\.zip", name, re.ASCII):
                raise ValueError(f"invalid payload ZIP filename: {name}")
            if o2n_fetch.file_sha256(payload / name) != doc[key + "_sha256"]:
                raise ValueError(f"payload checksum mismatch for {name}")

        env = {key: val for key, val in os.environ.items()
               if not key.upper().startswith(("O2N_", "PYTHON", "DOTNET_", "MSYSTEM", "MSYS",
                                              "DEVKIT"))}
        env.update(PATH=str(Path(os.environ["SystemRoot"]) / "System32"),
                   USERPROFILE=str(home), HOME=str(home), APPDATA=str(home / "roaming"),
                   LOCALAPPDATA=str(home / "local"), TEMP=str(tmp), TMP=str(tmp))

        def run(*argv, expected=0):
            p = subprocess.run(argv, cwd=tmp, env=env, stdin=subprocess.DEVNULL,
                               capture_output=True, encoding="utf-8", errors="replace", timeout=120)
            if p.returncode != expected:
                raise ValueError(f"{Path(argv[0]).name} exited {p.returncode}\n{p.stdout}{p.stderr}")
            return p.stdout, p.stderr

        data_dir = home / "local" / "Ounce2NX"
        installed = result(run(py, "-I", "-B", "-X", "utf8", fetch, "bundled", payload, data_dir)[0])
        checkout, python = Path(installed["dir"]), Path(installed["python"])
        if (installed["commit"] != doc["commit"] or installed["existing"]
                or not checkout.is_relative_to(data_dir) or not python.is_relative_to(data_dir)):
            raise ValueError("the first-run installer did not create an independent checkout")
        check_files(checkout / "build/licenses", [
            "README.txt", "PKP2NX-GPLv3.txt", "Ounce2NX.txt", "libnx.txt", "newlib.txt",
            "libvpx-PATENTS.txt", "hacBrewPack.txt", "mbedtls.txt", "switch-tools.txt",
            "cJSON.txt", "uam.txt", "Ryujinx.txt", "dotnet.txt",
            "dotnet-ThirdPartyNotices.txt", "MinGW-w64-runtime.txt"])
        check_files(checkout, ["tools/logdrop/logdrop.py", "scripts/o2n_payload.py",
                               "build/PKP2NX-Rescue.nro", "build/switch-files.json",
                               "build/licenses/Monocypher.txt", "build/licenses/lsfg-deko3d-GPLv3.txt",
                               "external/bin/o2n-lsfg-verify.exe"])
        count = o2n_pe.validate(o2n_pe.tree_files(checkout))
        print(f"test-windows-bundle: PE imports verified for {count} installed toolkit files")

        run(python, "-I", "-B", "-c", "import lz4.block; from backports import zstd")
        env["O2N_SHADER_PYTHON"] = str(python)
        doctor = checkout / "tools/engine/o2n_engine.py"
        if doc.get("source_tree") and doctor.read_bytes() != (app / "engine/o2n_engine.py").read_bytes():
            raise ValueError("local engine differs from the installed source snapshot")
        decoder = checkout / "external/bin/o2n_ooz.dll"
        if decoder.is_file():
            check_files(licenses, ["ooz.txt"])
            check_files(checkout / "build/licenses", ["ooz.txt"])
            extractor = "tools/shaders/o2n_shextract.py"
            if (checkout / extractor).read_bytes() != (checkout / "build/ooz-source" / extractor).read_bytes():
                raise ValueError("the toolkit extractor differs from the installed source")
            run(python, "-I", "-B", "-c", "import ctypes, sys; ctypes.CDLL(sys.argv[1]).o2n_ooz", decoder)
        checks = {c["id"]: c for c in result(
            run(python, "-I", "-B", "-X", "utf8", doctor, "--repo", checkout, "doctor")[0])["checks"]}
        for name in ("python", "runtime", "settings_app", "hacbrewpack", "switch_tools",
                     "shader_tools", "shader_python", "dotnet", "usb"):
            if checks.get(name, {}).get("status") != "ok":
                raise ValueError(f"doctor: {name}: {checks.get(name, {})}")
        if checks["dotnet"]["detail"] != "bundled":
            raise ValueError("doctor did not find the bundled .NET runtime")

        run(checkout / "external/xlate/o2n_xlate.exe", "selftest")
        bin_dir = checkout / "external/bin"
        check_files(bin_dir, ["o2n-mtp.exe"])
        o2n_pe.validate([("external/bin/o2n-mtp.exe", bin_dir / "o2n-mtp.exe")])
        run(bin_dir / "o2n-mtp.exe", "storages")
        print("test-windows-bundle: Windows USB helper initialized WPD")
        # The movie step's ffmpeg (scripts/o2n_ffmpeg_win.py), found by the engine.
        ff = bin_dir / "ffmpeg"
        check_files(ff, ["ffmpeg.exe", "ffprobe.exe", "avcodec-63.dll", "avformat-63.dll"])
        check_files(checkout / "build/licenses", ["FFmpeg-LGPL-3.0.txt", "FFmpeg-Windows-sources.txt"])
        check_files(licenses, ["FFmpeg-LGPL-3.0.txt", "FFmpeg-Windows-sources.txt"])
        if "libvpx-vp9" not in "".join(run(ff / "ffmpeg.exe", "-hide_banner", "-encoders")):
            raise ValueError("the bundled ffmpeg has no libvpx-vp9 encoder")
        # The icon picker's WebP and HEIC pictures (src/gui/icon.cpp) go through it.
        decoders = "".join(run(ff / "ffmpeg.exe", "-hide_banner", "-decoders")).split()
        for name in ("webp", "hevc"):
            if name not in decoders:
                raise ValueError(f"the bundled ffmpeg has no {name} decoder")
        print("test-windows-bundle: bundled ffmpeg decodes WebP and HEVC; AV1 (AVIF):",
              "yes" if "libdav1d" in decoders or "av1" in decoders else "no")
        run(ff / "ffprobe.exe", "-version")
        if checks.get("ffmpeg", {}).get("status") != "ok" or \
                Path(checks["ffmpeg"].get("detail", "")).resolve().parent != ff.resolve():
            raise ValueError(f"doctor did not find the bundled ffmpeg: {checks.get('ffmpeg')}")
        print("test-windows-bundle: bundled ffmpeg runs and has VP9")
        uam = bin_dir / "o2n-uam.exe"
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

        help_text = "".join(run(bin_dir / "hacbrewpack.exe", "--help", expected=1))
        if "hacBrewPack v" not in help_text or "Usage:" not in help_text:
            raise ValueError("hacBrewPack help output is missing")
        npdm = tmp / "main.npdm"
        run(bin_dir / "npdmtool.exe", checkout / "config/game.npdm.json", npdm)
        if npdm.read_bytes()[:4] != b"META":
            raise ValueError("npdmtool did not produce an NPDM")
        nacp = tmp / "control.nacp"
        run(bin_dir / "nacptool.exe", "--create", "Ounce2NX smoke test", "Ounce2NX", "1.0", nacp)
        if nacp.stat().st_size != 0x4000 or not nacp.read_bytes().startswith(b"Ounce2NX smoke test\0"):
            raise ValueError("nacptool did not produce the requested NACP")

        # The self-update's install step (src/gui/selfupdate.cpp runs it after the app
        # closes): the same zip over this install, the portable data kept, the old
        # files in .pkp2nx-previous; a broken zip changes nothing.
        check_files(app, ["engine/apply-update.ps1"])
        ps = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32/WindowsPowerShell/v1.0/powershell.exe"
        script = tmp / "apply-update.ps1"
        shutil.copy2(app / "engine/apply-update.ps1", script)
        (app / "data").mkdir(exist_ok=True)
        (app / "data/marker.txt").write_text("kept", encoding="utf-8")
        (app / "portable.txt").write_text("", encoding="utf-8")
        apply = [ps, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, "-Zip"]
        run(*apply, archive, "-Root", root, "-NoStart")
        check_files(app, ["pkp2nx-gui.exe", "engine/o2n_fetch.py", "data/marker.txt"])
        # The portable marker is usually an empty file: only that it is there counts.
        if not (app / "portable.txt").is_file():
            raise ValueError("the self-update lost portable.txt")
        check_files(root / ".pkp2nx-previous/bin", ["pkp2nx-gui.exe"])
        if (app / "data/marker.txt").read_text(encoding="utf-8") != "kept":
            raise ValueError("the self-update lost the portable data")
        broken = tmp / "broken.zip"
        with zipfile.ZipFile(broken, "w") as z:
            z.writestr("readme.txt", "no app here")
        before = sorted(p.relative_to(root).as_posix() for p in root.rglob("*")
                        if ".pkp2nx-previous" not in p.parts)
        run(*apply, broken, "-Root", root, "-NoStart", expected=1)
        after = sorted(p.relative_to(root).as_posix() for p in root.rglob("*")
                       if ".pkp2nx-previous" not in p.parts and ".pkp2nx-update-new" not in p.parts)
        if before != after:
            raise ValueError("a broken update changed the install")
        print("test-windows-bundle: self-update install keeps the data and refuses a broken zip")
    print("test-windows-bundle: install, licences, Python, doctor and native tool smoke tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("run on Windows")
    try:
        test(args.archive.resolve())
    except (OSError, ValueError, KeyError, StopIteration, subprocess.SubprocessError,
            zipfile.BadZipFile, o2n_fetch.Failure) as e:
        sys.exit(f"test-windows-bundle: {e}")


if __name__ == "__main__":
    main()
