#!/bin/sh
# Linux language 1.0 workloads (DESIGN.md §10.6): runs every acceptance script in this directory
# (`hello.sh`, and those later tasks add) in name order. Each script is also runnable on its own
# from the repository root, e.g. `sh tests/e2e/linux-language/hello.sh`.
set -u
here=$(cd "$(dirname "$0")" && pwd)
status=0
for script in "$here"/*.sh; do
    case $(basename "$script") in run.sh|release.sh) continue ;; esac
    sh "$script"
    rc=$?
    [ "$rc" -eq 77 ] && [ "$status" -eq 0 ] && status=77
    [ "$rc" -ne 0 ] && [ "$rc" -ne 77 ] && status=1
done
exit "$status"
