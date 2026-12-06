#!/bin/sh
# Install alongside an existing agentlang toolchain in an absolute prefix.
set -eu
[ "$#" -eq 1 ] || { echo 'usage: install.sh PREFIX' >&2; exit 2; }
prefix=$1
case $prefix in /*) ;; *) echo 'PREFIX must be absolute' >&2; exit 2 ;; esac
[ -x "$prefix/bin/agentlang" ] || { echo 'install agentlang in PREFIX first' >&2; exit 1; }
[ ! -e "$prefix/bin/word-count" ] && [ ! -L "$prefix/bin/word-count" ] || {
    echo 'word-count already exists' >&2
    exit 1
}
here=$(CDPATH= cd "$(dirname "$0")" && pwd -P)
mkdir -p "$prefix/lib/agentlang"
"$prefix/bin/agentlang" package "$here/word-count.alproj" -o "$prefix/lib/agentlang/word-count.alpkg"
install -m 755 "$here/word-count" "$prefix/bin/word-count"
