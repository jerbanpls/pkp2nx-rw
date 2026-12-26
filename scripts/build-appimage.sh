#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Packs the desktop app for Linux into one file that runs without installing
# anything: PKP2NX-x86_64.AppImage (docs/gui.md, "AppImage").
#
# usage: scripts/build-appimage.sh [--toolkit DIR] [--out DIR] [--allow-libs]
#   --toolkit DIR   the output of scripts/build-toolkit.py for this commit
#   --out DIR       where the AppImage goes (both: dist/)
#   --allow-libs    do not check that the app starts on Ubuntu 22.04 and newer.
#                   For a try on this computer; a release is built on 22.04
#
# What is in it, below usr/:
#   bin/                     the app with SDL2 linked in, its resources and
#                            all licence texts (scripts/collect-licenses.py)
#   share/ounce2nx/payload/  what the app puts into the user's folder at its
#                            first start (tools/engine/o2n_fetch.py bundled),
#                            because an AppImage's own files are gone when it
#                            closes: this commit's source, its toolkit, a Python
#                            for the scripts, and payload.json that names them.
#                            Also hacBrewPack's source, for the GPL-2.0
#   share/ounce2nx/source/   the source of the AppImage's own first part and of
#                            libfuse in it, for the LGPL-2.1
#
# Needs git, curl, cmake, ninja, a C++ compiler, mksquashfs, and what SDL2 is
# built with for X11, Wayland and OpenGL (the list is in
# .github/workflows/release.yml).
#
# The app later looks for updates of the repository and branch or tag it was
# made from. O2N_APPIMAGE_REPO (owner/name) and O2N_APPIMAGE_REF say other ones.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
top=$PWD
. scripts/downloads.sh

# --- what we download; each is checked ---

python_release=20261026
python_name=cpython-3.12.16+$python_release
python_file=$python_name-x86_64-unknown-linux-gnu-install_only.tar.gz
python_sha256=6a79e922e50006b601f29e688407659da1c2b86ebcd4e9c7254cf234be8b89de
runtime_tag=20251108
runtime_commit=dd6cebedcbddde9c82f89b011e8e1d40b6e43868 # what the tag is
runtime_sha256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
fuse_version=3.15.0
fuse_file=fuse-$fuse_version.tar.xz
fuse_sha256=70589cfd5e1cff7ccd6ac91c86c01be340b227285c5e200baa284e401eea2ca0

say() { echo "build-appimage: $*"; }
fail() {
    say "$@" >&2
    exit 1
}
release_file() { # <owner/name> <tag> <file>: the URL
    echo "https://github.com/$1/releases/download/$2/${3//+/%2B}"
}

toolkit_folder=$top/dist out=$top/dist check_libraries=yes
while [ $# -gt 0 ]; do
    case "$1:$#" in
        --allow-libs:*) check_libraries=no; shift; continue ;;
        --toolkit:1|--out:1) ;;
        --toolkit:*) toolkit_folder=$(cd "$2" && pwd); shift 2; continue ;;
        --out:*) mkdir -p "$2"; out=$(cd "$2" && pwd); shift 2; continue ;;
    esac
    echo "usage: $0 [--toolkit DIR] [--out DIR] [--allow-libs]" >&2
    exit 2
done
for program in git cmake ninja curl mksquashfs sha256sum python3; do
    command -v "$program" >/dev/null 2>&1 || fail "$program is required"
done
[ "$(uname -s) $(uname -m)" = "Linux x86_64" ] ||
    fail "this makes an x86_64 AppImage, and only on such a Linux"

# --- of which commit, and where it is from ---

commit=$(git rev-parse HEAD)
[ -z "$(git status --porcelain --untracked-files=no)" ] ||
    say "warning: the tree has changes; the payload holds commit ${commit:0:12} only" >&2
repo=${O2N_APPIMAGE_REPO:-${GITHUB_REPOSITORY:-}}
if [ -z "$repo" ]; then
    repo=$(git remote get-url origin 2>/dev/null | sed -E 's#^.*github\.com[:/]##; s#\.git$##') || repo=""
fi
[[ $repo =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]] || fail "no owner/repo (set O2N_APPIMAGE_REPO)"
ref=${O2N_APPIMAGE_REF:-}
[ -n "$ref" ] || ref=$(git symbolic-ref --quiet --short HEAD) ||
    ref=$(git describe --tags --exact-match 2>/dev/null) || ref=$commit

toolkit=$toolkit_folder/pkp2nx-toolkit-linux-x86_64.zip
[ -f "$toolkit" ] || fail "$toolkit is missing (scripts/build-toolkit.py)"
hacbrewpack=""
for file in "$toolkit_folder"/hacbrewpack-source-*.zip; do
    if [ -f "$file" ]; then hacbrewpack=$file; break; fi
done
[ -n "$hacbrewpack" ] || fail "no hacbrewpack-source-*.zip in $toolkit_folder (scripts/build-toolkit.py)"
python3 -I -c 'import json, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as toolkit:
    made = json.loads(toolkit.read("manifest.json"))
sys.exit([made.get("commit"), made.get("os")] != [sys.argv[2], "linux"])' "$toolkit" "$commit" ||
    fail "the toolkit is not of commit ${commit:0:12}"

# --- the parts ---

cache=$top/build/appimage-cache
work=$top/build/appimage
app_build=$top/build/gui-appimage
tree=$work/AppDir
programs=$tree/usr/bin
payload=$tree/usr/share/ounce2nx/payload
sources=$tree/usr/share/ounce2nx/source

add_app() {
    local driver config part
    for part in pfd fonts; do
        "./scripts/fetch-$part.sh" >/dev/null
    done
    ./scripts/fetch-borealis.sh --with-sdl2 >/dev/null
    # The app is silent, so SDL2 comes without sound.
    cmake -S src/gui -B "$app_build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DO2N_UI_TOURS=OFF \
        -DO2N_GUI_SYSTEM_SDL2=OFF -DSDL_AUDIO=OFF >/dev/null
    ./scripts/ninja.sh -C "$app_build" pkp2nx-gui
    # SDL2 leaves out, without a word, what it finds no development files for;
    # and then the app has no window on somebody else's desktop.
    config=$(find "$app_build" -path '*include*' -name SDL_config.h -print -quit)
    [ -n "$config" ] || fail "SDL2's SDL_config.h was not generated"
    for driver in VIDEO_DRIVER_X11 VIDEO_DRIVER_WAYLAND VIDEO_OPENGL VIDEO_OPENGL_EGL; do
        grep -q "^#define SDL_$driver 1" "$config" ||
            fail "SDL2 was built without SDL_$driver (install its development files)"
    done
    [ "$check_libraries" = no ] || python3 -I scripts/build-toolkit.py --check "$app_build/pkp2nx-gui"
    cp -r "$app_build/pkp2nx-gui" "$app_build/resources" "$app_build/engine" "$programs/"
}

# The parts of Python that we leave out. Nothing of ours uses them, and their
# licences ask for more: with dbm comes Berkeley DB, with tkinter all of Tcl/Tk.
python_without=(
    bin/idle3 bin/idle3.12
    lib/libtcl9.0.so lib/libtcl9tk9.0.so lib/tcl9 lib/tcl9.0 lib/tk9.0 lib/itcl4.3.8 lib/thread3.0.6
    lib/python3.12/tkinter lib/python3.12/idlelib lib/python3.12/turtledemo lib/python3.12/turtle.py
    lib/python3.12/lib-dynload/_tkinter.cpython-312-x86_64-linux-gnu.so
    lib/python3.12/lib-dynload/_dbm.cpython-312-x86_64-linux-gnu.so
)

add_python() {
    local home=$payload/python part left package
    pinned_file "$(release_file astral-sh/python-build-standalone "$python_release" "$python_file")" \
        "$cache/$python_file" "$python_sha256"
    tar -xzf "$cache/$python_file" -C "$payload"
    [ -x "$home/bin/python3" ] || fail "the Python archive holds no python/bin/python3"
    "$home/bin/python3" -I -m pip install --quiet --no-cache-dir --disable-pip-version-check \
        --only-binary :all: -r tools/shaders/requirements.txt
    "$home/bin/python3" -I -c 'import lz4.block; from backports import zstd' ||
        fail "the extractor's packages do not import"
    find "$home" -type d -name __pycache__ -prune -exec rm -rf {} +
    for part in "${python_without[@]}"; do
        rm -rf "${home:?}/$part"
    done
    left=$(find "$home" \( -name 'libtcl*' -o -name 'libtk*' -o -name '_tkinter*' -o -name '_dbm*' \))
    [ -z "$left" ] || fail "these parts of Python should have been left out: $left"
    # Of these, and of this Python, third_party/licenses has the texts.
    for package in "$home"/lib/python3.12/site-packages/*.dist-info; do
        package=$(basename "$package")
        case "$package" in
            lz4-*|backports_zstd-*|pip-*) ;;
            *) fail "Python holds $package, which scripts/licences.ini does not list" ;;
        esac
    done
    grep -qF "$python_name-" third_party/licenses/README.md ||
        fail "third_party/licenses/python is not from $python_name"
}

add_runtime_source() {
    local checkout=$cache/type2-runtime
    mkdir -p "$sources"
    pinned_file "$(release_file libfuse/libfuse "fuse-$fuse_version" "$fuse_file")" \
        "$cache/$fuse_file" "$fuse_sha256"
    cp "$cache/$fuse_file" "$sources/"
    [ -d "$checkout/.git" ] || git clone --quiet https://github.com/AppImage/type2-runtime "$checkout"
    git -C "$checkout" fetch --quiet origin "$runtime_commit"
    git -C "$checkout" archive --format=tar.gz --prefix="type2-runtime-$runtime_tag/" \
        -o "$sources/type2-runtime-$runtime_tag.tar.gz" "$runtime_commit"
    cat >"$sources/README.txt" <<EOF
An AppImage begins with a small program that opens the rest. Here it is
type2-runtime $runtime_tag, commit $runtime_commit,
which has libfuse $fuse_version linked in. libfuse is under the LGPL-2.1; the text is
usr/bin/resources/licenses/libfuse.txt. To build the program again, also with
another libfuse:

type2-runtime-$runtime_tag.tar.gz
    its source. scripts/build-runtime.sh builds it, and changes libfuse with
    patches/libfuse/mount.c.diff.
$fuse_file
    libfuse's source as that script downloads it. SHA-256:
    $fuse_sha256
EOF
}

add_payload() {
    git archive --format=zip --prefix="${repo#*/}-$commit/" -o "$payload/source.zip" "$commit"
    cp "$toolkit" "$hacbrewpack" "$payload/"
    python3 -I - "$payload" owner="${repo%/*}" repo="${repo#*/}" ref="$ref" commit="$commit" \
        python="$python_name" source=source.zip toolkit="$(basename "$toolkit")" \
        hacbrewpack_source="$(basename "$hacbrewpack")" <<'EOF'
import hashlib, json, pathlib, sys
folder = pathlib.Path(sys.argv[1])
about = {}
for argument in sys.argv[2:]:
    key, _, value = argument.partition("=")
    about[key] = value
    if key in ("source", "toolkit", "hacbrewpack_source"):
        about[key + "_sha256"] = hashlib.sha256((folder / value).read_bytes()).hexdigest()
(folder / "payload.json").write_text(json.dumps(about, indent=1))
EOF
}

add_launcher() {
    local icon=$tree/pkp2nx.png converter
    # Without a library path of ours: what the app starts (a file window, the
    # browser, ffmpeg) belongs to the system and needs the system's libraries.
    cat >"$tree/AppRun" <<'EOF'
#!/bin/sh
exec "$(dirname "$(readlink -f "$0")")/usr/bin/pkp2nx-gui" "$@"
EOF
    chmod 755 "$tree/AppRun"
    printf '%s\n' '[Desktop Entry]' Type=Application Name=PKP2NX Exec=pkp2nx-gui Icon=pkp2nx \
        'Comment=Switch 2 games on a Switch 1' 'Categories=Utility;' Terminal=false \
        >"$tree/pkp2nx.desktop"
    # ImageMagick: the name in version 7, then the one before.
    converter=$(command -v magick || command -v convert) || converter=""
    if [ -n "$converter" ]; then
        "$converter" src/settings/icon.jpg "$icon"
    else
        cp src/settings/res/img/o2n_icon.png "$icon"
    fi
    ln -s pkp2nx.png "$tree/.DirIcon"
}

# An AppImage is that small program with a file system image behind it.
write_appimage() { # <file>
    pinned_file "$(release_file AppImage/type2-runtime "$runtime_tag" runtime-x86_64)" \
        "$cache/runtime-x86_64" "$runtime_sha256"
    mksquashfs "$tree" "$work/app.squashfs" -all-root -noappend -comp zstd -quiet >/dev/null
    cat "$cache/runtime-x86_64" "$work/app.squashfs" >"$1.part"
    chmod 755 "$1.part"
    mv -f "$1.part" "$1"
}

rm -rf "${work:?}"
mkdir -p "$cache" "$programs" "$payload" "$out"
add_app
add_python
python3 -I scripts/collect-licenses.py gui appimage --gui-build "$app_build" \
    --out "$programs/resources/licenses"
add_runtime_source
add_payload
add_launcher
appimage=$out/PKP2NX-x86_64.AppImage
write_appimage "$appimage"
say "$appimage ($(du -m "$appimage" | cut -f1) MiB, commit ${commit:0:12}, $repo $ref)"
