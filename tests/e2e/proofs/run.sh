#!/bin/sh
set -e
proof() {
    name=$1
    shift
    if sh "$@"; then
        echo "PASS proof $name"
    else
        rc=$?
        [ "$rc" -eq 77 ] || echo "FAIL proof $name" >&2
        exit "$rc"
    fi
}
proof '1: zero-downtime code patch' generations.sh swap
sh rejects.sh
sh recovery.sh
proof '7: rollback with and without state loss' generations.sh rollback
proof '8: live source round-trip with comments' generations.sh source
proof '9: loading two patches from the same bundle path' loading.sh
proof '10: bounded inspection of 100,000 particles' pagination.sh
sh guide.sh
