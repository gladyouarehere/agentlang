#!/bin/sh
# Installs or removes the agentlang toolchain in a prefix (DESIGN.md §10.6, "First program").
# `make install` and `make uninstall` call it; it can also be run directly from the repository
# root after `make install-build`:
#
#   sh packaging/linux/install.sh install   [PREFIX]   # default: $HOME/.local
#   sh packaging/linux/install.sh uninstall [PREFIX]
#
# Environment:
#   DESTDIR      staging root for packaging; files go to $DESTDIR$PREFIX
#   AL_CLI       the agentlang executable to install  (default: compiler/target/release/agentlang)
#   AL_RUNTIME   the runtime build directory holding agentlang-host, its qualification record
#                agentlang-host.profile and agentlang-host.evidence.json (default: runtime/build)
#
# Layout under PREFIX:
#   bin/agentlang                                   the compiler and CLI
#   bin/agentlang-host                              the production host (found next to agentlang)
#   bin/agentlang-host.profile                      its stack qualification (read as <exe>.profile)
#   share/agentlang/agentlang-host.evidence.json    the qualification evidence for that build
#   share/agentlang/platform/base.alplatform.json   the platform manifest the host implements
#   share/agentlang/install-manifest                what this script installed (read by uninstall)
#
# The manifest lists every installed file with its SHA-256 and every directory the install
# created (`.` is the prefix itself). Uninstall removes a file only while it still has the installed content, then the
# directories it created if they are empty, then the manifest. Files it did not install are never
# touched. Each file is written to a temporary name and renamed into place, so a running host or
# compiler keeps its executable.
set -eu

die() {
    echo "agentlang install: $*" >&2
    exit 1
}

usage() {
    echo "usage: sh packaging/linux/install.sh install|uninstall [PREFIX]" >&2
    exit 2
}

[ $# -ge 1 ] && [ $# -le 2 ] || usage
action=$1
prefix=${2:-${HOME:?HOME is not set}/.local}
case $prefix in /*) ;; *) die "PREFIX must be an absolute path: $prefix" ;; esac
case ${DESTDIR:-} in '' | /*) ;; *) die "DESTDIR must be an absolute path: $DESTDIR" ;; esac
root=${DESTDIR:-}$prefix
manifest_rel=share/agentlang/install-manifest
manifest=$root/$manifest_rel

hash_of() {
    sha256sum "$1" | cut -d' ' -f1
}

do_uninstall() {
    if [ ! -f "$manifest" ]; then
        echo "agentlang: nothing installed in $root"
        return 0
    fi
    kept=0
    dirs=
    while read -r kind a b; do
        case $kind in
            file)
                path=$root/$b
                if [ -f "$path" ] && [ ! -L "$path" ] && [ "$(hash_of "$path")" = "$a" ]; then
                    rm -f "$path"
                elif [ -e "$path" ] || [ -L "$path" ]; then
                    echo "agentlang: kept $path: changed since it was installed" >&2
                    kept=$((kept + 1))
                fi
                ;;
            dir) dirs="$a $dirs" ;; # deepest last in the manifest, so removed first
            '' | '#'*) ;;
            *) die "unreadable manifest line in $manifest: $kind" ;;
        esac
    done <"$manifest"
    rm -f "$manifest"
    for d in $dirs; do
        if [ "$d" = . ]; then path=$root; else path=$root/$d; fi
        [ -d "$path" ] && rmdir "$path" 2>/dev/null || :
    done
    if [ "$kept" -gt 0 ]; then
        echo "agentlang: uninstalled from $root; kept $kept changed file(s)"
    else
        echo "agentlang: uninstalled from $root"
    fi
}

do_install() {
    cli=${AL_CLI:-compiler/target/release/agentlang}
    rt=${AL_RUNTIME:-runtime/build}
    host=$rt/agentlang-host
    platform=runtime/platform/base.alplatform.json
    [ -f runtime/include/agentlang_rt.h ] || die "run from the repository root"
    [ -x "$cli" ] || die "$cli is not built (make install-build)"
    [ -x "$host" ] || die "$host is not built (make install-build)"
    # Without its record the production host refuses every cell (runtime/qualification/README.md).
    [ -f "$host.profile" ] || die "$host is not qualified: no $host.profile (see $rt/agentlang-host.evidence.json)"
    [ -f "$rt/agentlang-host.evidence.json" ] || die "no qualification evidence $rt/agentlang-host.evidence.json"
    # The installed platform data must describe the installed host.
    actual=$("$host" --print-platform) || die "$host --print-platform failed"
    [ "$actual" = "$(cat "$platform")" ] || die "$host does not implement $platform; rebuild the runtime"

    # Directories this install creates, parents first, merged with those a previous install made.
    created=
    if [ -f "$manifest" ]; then
        created=$(sed -n 's/^dir //p' "$manifest")
    fi
    if [ ! -d "$root" ]; then
        mkdir -p "$root"
        created="$created
."
    fi
    for d in bin share share/agentlang share/agentlang/platform; do
        if [ ! -d "$root/$d" ]; then
            mkdir -p "$root/$d"
            created="$created
$d"
        fi
    done

    tmp=$root/share/agentlang/.install-manifest.$$
    trap 'rm -f "$tmp"' EXIT
    {
        echo "# agentlang install manifest: file SHA-256 PATH | dir PATH (relative to the prefix)"
        printf '%s\n' "$created" | awk 'NF && !seen[$0]++ { print "dir " $0 }'
    } >"$tmp"

    put() { # put MODE SOURCE DEST: temporary file + rename, then record its hash
        mode=$1 src=$2 dest=$3
        part=$root/$(dirname "$dest")/.$(basename "$dest").$$
        install -m "$mode" "$src" "$part"
        mv -f "$part" "$root/$dest"
        echo "file $(hash_of "$root/$dest") $dest" >>"$tmp"
    }
    # The record before the host and the host before the CLI: an interrupted install never leaves
    # a new CLI starting an unqualified host.
    put 0644 "$host.profile" bin/agentlang-host.profile
    put 0755 "$host" bin/agentlang-host
    put 0644 "$rt/agentlang-host.evidence.json" share/agentlang/agentlang-host.evidence.json
    put 0644 "$platform" share/agentlang/platform/base.alplatform.json
    put 0755 "$cli" bin/agentlang
    mv -f "$tmp" "$manifest"
    trap - EXIT
    echo "agentlang: installed in $root"
    case ":${PATH:-}:" in
        *":$prefix/bin:"*) ;;
        *) [ -n "${DESTDIR:-}" ] || echo "agentlang: add $prefix/bin to PATH to run agentlang" ;;
    esac
}

case $action in
    install) do_install ;;
    uninstall) do_uninstall ;;
    *) usage ;;
esac
