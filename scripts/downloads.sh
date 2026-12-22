# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# To be sourced: downloads whose content is fixed by a SHA-256 in our scripts.
# (build-hacbrewpack.sh has its own: it is handed out alone, with the source.)

sha256_of() { # <file>
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum <"$1"
    else
        shasum -a 256 <"$1"
    fi | cut -d' ' -f1
}

# Leaves a file alone that already is the right one. A download gets its name
# only once it is known to be right, so a broken one is never taken for it.
pinned_file() { # <URL> <file> <SHA-256>
    if [ -f "$2" ] && [ "$(sha256_of "$2")" = "$3" ]; then
        return 0
    fi
    mkdir -p "$(dirname "$2")"
    curl -fsSL -A generic-client -o "$2.part" "$1" || return 1
    if [ "$(sha256_of "$2.part")" != "$3" ]; then
        rm -f "$2.part"
        echo "$(basename "$2") does not match its SHA-256 ($1)" >&2
        return 1
    fi
    mv -f "$2.part" "$2"
}
