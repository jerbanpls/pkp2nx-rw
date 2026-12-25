#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The last look before something goes public: no game files, no keys, no paths of
# somebody's computer, nothing private. It reads the files that git has or would
# add, their text, and the messages of the commits GitHub does not have yet.
# Every find is one line; with any find the exit status is 1. The commit hook,
# `make check-public` and GitHub's own checks run this.
#
# Optional, for what must not be named here: private/denylist.txt, one regular
# expression (grep -E) a line, `#` starts a comment, and `title:` in front makes
# it a title ID.
#
# Variables, which GitHub's checks set:
#   PUBLIC_BASE           the messages of commits after this one are read;
#                         without it, after main of the GitHub remote
#   PR_TITLE, PR_BODY     a pull request's words. They can become a commit
#                         message, so the same rules hold for them
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
LARGEST=$((4 * 1024 * 1024))

finds=0
found() {
    printf 'public-tree: %s\n' "$1" >&2
    finds=$((finds + 1))
}
in_git() { git rev-parse --is-inside-work-tree >/dev/null 2>&1; }

work=$(mktemp -d)
trap 'rm -rf -- "${work:?}"' EXIT

# --- which files ---

# Each name ends with a zero byte: names may hold anything else.
all_files() {
    if in_git; then
        git ls-files -z --cached --others --exclude-standard
    else
        # An unpacked source archive: leave out what .gitignore would.
        find . \( -path ./.git -o -path ./.venv -o -path ./build -o -path ./app/build -o -path ./data \
                -o -path ./external -o -path ./private \) -prune \
            -o -type f ! -path ./.env ! -path './games/*/local.ini' ! -path './games/*/copied.json' \
            -print0 | sed -z 's#^\./##'
    fi | sort -zu
}
files=()
while IFS= read -r -d '' file; do
    files+=("$file")
done < <(all_files)

# --- names and sizes ---

for file in "${files[@]}"; do
    case "$file" in
        private/*|data/*|external/*|.env)
            found "private file is tracked: $file" ;;
        *.nsp|*.nup|*.xci|*.nca|*.cnmt|*.tik|*.nro|*.kip|*.romfs|*.exefs|*.sav|*.save)
            found "game/package file is tracked: $file" ;;
        *.keys|keys.txt|keys.dat|keys.ini)
            found "key file is tracked: $file" ;;
        games/*/copied.json|games/*/local.ini)
            found "a profile's local paths are tracked: $file" ;;
        games/*.png|games/*.jpg|games/*.jpeg|games/*.webp|games/*.bmp)
            found "game art is tracked: $file" ;;
    esac
    # Deleted but not committed yet: nothing to measure.
    size=$(stat -c %s -- "$file" 2>/dev/null || echo 0)
    [ "$size" -le "$LARGEST" ] || found "file larger than 4 MiB: $file ($size bytes)"
done

# --- text ---

# Two lists of expressions. Paths may stand nowhere. A game's title ID may
# stand in its profile, and in other people's files, which we do not change.
# (The quotes in the middle keep this script from finding itself.)
printf '%s\n' '/ho''me/' '/Us''ers/' '/run/me''dia/' >"$work/paths"
: >"$work/titles"

add_denylist() {
    # Git ignores private/, so a second worktree has none. The first one,
    # where the shared .git is, does.
    local main=. shared line list
    shared=$(git rev-parse --path-format=absolute --git-common-dir 2>/dev/null) && main=$(dirname "$shared")
    [ -f "$main/private/denylist.txt" ] || return 0
    while IFS= read -r line || [ -n "$line" ]; do
        [[ -n $line && $line != \#* ]] || continue
        list=$work/paths
        if [[ $line == title:* ]]; then
            list=$work/titles line=${line#title:}
        fi
        printf '%s\n' "$line" >>"$list"
    done <"$main/private/denylist.txt"
}
add_denylist

for profile in games/*/profile.ini; do
    [ -f "$profile" ] || continue
    # Its 16 digits, each letter as [aA]: it counts in either spelling.
    sed -nE 's/^[[:space:]]*title_id[[:space:]]*=[[:space:]]*(0[xX])?([0-9A-Fa-f]{16}).*/\2/p' "$profile" |
        sed 's/[aA]/[aA]/g; s/[bB]/[bB]/g; s/[cC]/[cC]/g; s/[dD]/[dD]/g; s/[eE]/[eE]/g; s/[fF]/[fF]/g' \
            >>"$work/titles"
done

search() { # <list> <what a find is> <files...>
    local list=$1 what=$2 file expression status=0
    shift 2
    if [ ! -s "$list" ] || [ $# = 0 ]; then return; fi
    grep -qE -f "$list" /dev/null || status=$?
    if [ "$status" -gt 1 ]; then
        found "an expression in private/denylist.txt is not valid; nothing was checked against its list (${list##*/})"
        return
    fi
    # First which files have any, all at once; then, for these, which one.
    while IFS= read -r -d '' file; do
        while IFS= read -r expression; do
            if grep -qIE -e "$expression" -- "$file"; then
                found "$what '$expression' in $file"
            fi
        done <"$list"
    done < <(printf '%s\0' "$@" | xargs -0 grep -lIZE -f "$list" -- || true)
}

texts=() texts_without_titles=()
for file in "${files[@]}"; do
    case "$file" in private/*|.env) continue ;; esac # reported above
    [ -f "$file" ] || continue
    texts+=("$file")
    case "$file" in
        games/*|third_party/*) ;;
        *) texts_without_titles+=("$file") ;;
    esac
done
search "$work/paths" "private pattern" ${texts[@]+"${texts[@]}"}
search "$work/titles" "title ID outside games/:" ${texts_without_titles[@]+"${texts_without_titles[@]}"}

# --- commit messages and pull requests ---

# Once public, a message is as hard to take back as a file. What is public
# already is not looked at again; history stays as it is.
judge() { # <whose words, the text on stdin> [what to add to each find]
    local problem
    while IFS= read -r problem; do
        found "$1: $problem${2:-}"
    done < <(./scripts/check-public-messages.sh || true)
}

github_main() { # its name here, if there is one
    local remote url
    while read -r remote url _; do
        case "$url" in *github.com*) ;; *) continue ;; esac
        if git rev-parse -q --verify "refs/remotes/$remote/main" >/dev/null; then
            echo "refs/remotes/$remote/main"
            return
        fi
    done < <(git remote -v | grep '(fetch)$')
}

since=${PUBLIC_BASE:-}
if [ -z "$since" ] && in_git; then
    since=$(github_main)
fi
if [ -n "$since" ]; then
    cat "$work/paths" "$work/titles" >"$work/words"
    git rev-list "$since..HEAD" >"$work/commits" ||
        found "the commits after $since cannot be listed, so their messages were not read"
    while IFS= read -r commit; do
        git log -1 --format=%B "$commit" >"$work/message"
        if grep -qaE -f "$work/words" "$work/message"; then
            found "commit ${commit:0:9}: a private pattern in its message"
        fi
        judge "commit ${commit:0:9}" " in its message" <"$work/message"
    done <"$work/commits"
else
    echo "public-tree: commit messages NOT checked (no GitHub remote branch found; set PUBLIC_BASE=<commit>)" >&2
fi
if [ -n "${PR_TITLE:-}" ]; then judge "pull request title" <<<"$PR_TITLE"; fi
if [ -n "${PR_BODY:-}" ]; then judge "pull request description" <<<"$PR_BODY"; fi

if [ "$finds" -gt 0 ]; then
    echo "public-tree: $finds violation(s); refusing to publish." >&2
    exit 1
fi
echo "public-tree: ok, ${#files[@]} files"
