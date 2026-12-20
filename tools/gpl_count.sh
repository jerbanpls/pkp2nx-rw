#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Counts the lines still written by upstream Ounce2NX (traumzip, MIT) per file,
# with git blame -w at HEAD. Usage: tools/gpl_count.sh [-v] [folder or file ...]
# Default: src include. Prints "upstream total path" per file and a sum.
# Lines of 12 characters or fewer (braces, blanks, short statements) are not
# counted: blame matches them by chance in rewritten files. -v also prints the
# longer lines still matched, for review (header signatures, library calls and
# values fixed by a standard match by design).
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
verbose=0
[ "${1:-}" = "-v" ] && { verbose=1; shift; }
[ $# -eq 0 ] && set -- src include
sum_u=0; sum_t=0
while IFS= read -r f; do
    t=$(git show "HEAD:$f" | wc -l)
    lines=$(git blame -w --line-porcelain HEAD -- "$f" | awk '
        /^author-mail/ { m = $2 }
        /^\t/ { if (m ~ /traumzip/) { s = substr($0, 2); t = s; gsub(/[ \t]/, "", t); if (length(t) > 12) print s } }')
    u=$(printf '%s' "$lines" | grep -c . || true)
    if [ "$u" -gt 0 ]; then
        printf '%6d %6d %s\n' "$u" "$t" "$f"
        [ "$verbose" = 1 ] && printf '%s\n' "$lines" | sed 's/^/         | /'
    fi
    sum_u=$((sum_u + u)); sum_t=$((sum_t + t))
done < <(git ls-files -- "$@" | grep -E '\.(c|h|cpp|hpp|cc|s|S|py|sh|md)$')
printf 'upstream lines: %d of %d\n' "$sum_u" "$sum_t"
