#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 jerbanpls
# Counts the lines still written by upstream Ounce2NX (traumzip, MIT) per file,
# with git blame -w at HEAD. Usage: tools/gpl_count.sh [folder or file ...]
# Default: src include. Prints "upstream total path" per file and a sum.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
[ $# -eq 0 ] && set -- src include
sum_u=0; sum_t=0
while IFS= read -r f; do
    t=$(git show "HEAD:$f" | wc -l)
    u=$(git blame -w --line-porcelain HEAD -- "$f" | grep -c '^author-mail .*traumzip' || true)
    [ "$u" -gt 0 ] && printf '%6d %6d %s\n' "$u" "$t" "$f"
    sum_u=$((sum_u + u)); sum_t=$((sum_t + t))
done < <(git ls-files -- "$@" | grep -E '\.(c|h|cpp|hpp|cc|s|S|py|sh|md)$')
printf 'upstream lines: %d of %d\n' "$sum_u" "$sum_t"
