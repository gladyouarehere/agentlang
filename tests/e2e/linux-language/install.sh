#!/bin/sh
# Local installation of the Linux toolchain (DESIGN.md §10.6, "First program": install into a
# user-owned prefix). Run from the repository root:
#
#   sh tests/e2e/linux-language/install.sh
#
# Each case prints one machine-readable line `{"case": NAME, ...}` on stdout.
#
#   install             `make install PREFIX=...` into a fresh prefix outside the checkout installs
#                       exactly the CLI, the production host with its qualification record, the
#                       evidence and the platform data; the host implements the installed platform
#   hello               the one-line program runs from a fresh directory outside the checkout with
#                       only PREFIX/bin and the system directories on PATH and no agentlang
#                       variables; with bubblewrap the checkout is hidden while it runs
#   json_envelope       the same run with --json: exactly one envelope on stdout
#   installed_host      a detached cell started by the installed CLI runs PREFIX/bin/agentlang-host
#   uninstall           `make uninstall` leaves the prefix as it was before the install (gone)
#   shared_prefix       in a prefix with other software, install + uninstall touch nothing else;
#                       a reinstall over an install keeps the record of created directories
#   changed_file_kept   uninstall keeps an installed file that was changed afterwards, and says so
#   destdir             DESTDIR stages the same layout under DESTDIR/PREFIX and removes it again
#   uninstall_empty     uninstall where nothing is installed succeeds and changes nothing
#   unqualified         a host build without its qualification record is refused before any write
: "${E2E_LIB:=$(cd "$(dirname "$0")/../lib" && pwd)}"
. "$E2E_LIB/common.sh"
e2e_init

root=$(cd "$E2E_LIB/../../.." && pwd -P)
script=$root/packaging/linux/install.sh
command -v sha256sum >/dev/null || e2e_skip "sha256sum not available"

result() {
    name=$1
    shift
    python3 -c '
import json, sys
out = {"case": sys.argv[1]}
for kv in sys.argv[2:]:
    k, _, v = kv.partition("=")
    out[k] = json.loads(v)
print(json.dumps(out, sort_keys=True))
' "$name" "$@"
}

# exact FILE TEXT: FILE holds exactly the bytes of printf TEXT.
exact() {
    printf "$2" >"$E2E_TMP/expected"
    cmp -s "$1" "$E2E_TMP/expected" || e2e_fail "$1 is $(od -c "$1" | head -5), expected $(od -c "$E2E_TMP/expected" | head -5)"
}

json_eval() {
    printf '%s' "$1" | python3 -c '
import json, sys
v = json.load(sys.stdin)
sys.exit(0 if eval(sys.argv[1]) else 1)
' "$2" || e2e_fail "not ($2): $1"
}

# snapshot DIR: every entry below DIR with its type, mode and (for files) content hash.
snapshot() {
    (cd "$1" && find . -mindepth 1 | LC_ALL=C sort | while read -r p; do
        if [ -f "$p" ]; then
            echo "$p f $(stat -c %a "$p") $(sha256sum "$p" | cut -d' ' -f1)"
        else
            echo "$p $(stat -c %F "$p") $(stat -c %a "$p")"
        fi
    done)
}

# mk TARGET [PREFIX] [VAR=VALUE...]: `make TARGET PREFIX=...` in the checkout; output in a log.
mk() {
    target=$1
    shift
    make -s -C "$root" "$target" "$@" >"$E2E_TMP/make.out" 2>&1
    MK_RC=$?
}

layout='./bin
./bin/agentlang
./bin/agentlang-host
./bin/agentlang-host.profile
./share
./share/agentlang
./share/agentlang/agentlang-host.evidence.json
./share/agentlang/install-manifest
./share/agentlang/platform
./share/agentlang/platform/base.alplatform.json'

# check_layout DIR: DIR holds exactly the installed layout, with the expected modes and contents.
check_layout() {
    found=$(cd "$1" && find . -mindepth 1 | LC_ALL=C sort)
    [ "$found" = "$layout" ] || e2e_fail "installed layout in $1 is: $found"
    for f in bin/agentlang bin/agentlang-host; do
        [ "$(stat -c %a "$1/$f")" = 755 ] || e2e_fail "$f has mode $(stat -c %a "$1/$f")"
    done
    for f in bin/agentlang-host.profile share/agentlang/agentlang-host.evidence.json \
        share/agentlang/platform/base.alplatform.json share/agentlang/install-manifest; do
        [ "$(stat -c %a "$1/$f")" = 644 ] || e2e_fail "$f has mode $(stat -c %a "$1/$f")"
    done
    cmp -s "$1/bin/agentlang" "$root/compiler/target/release/agentlang" || e2e_fail "bin/agentlang differs from the release build"
    cmp -s "$1/bin/agentlang-host" "$root/runtime/build/agentlang-host" || e2e_fail "bin/agentlang-host differs from the build"
    cmp -s "$1/bin/agentlang-host.profile" "$root/runtime/build/agentlang-host.profile" || e2e_fail "the profile differs"
    cmp -s "$1/share/agentlang/platform/base.alplatform.json" "$root/runtime/platform/base.alplatform.json" \
        || e2e_fail "the platform data differs"
}

# A prefix and a working directory outside the checkout, and an environment without any agentlang
# variable or build-tree path.
case $E2E_TMP/ in "$root"/*) e2e_skip "the temporary directory is inside the checkout" ;; esac
prefix=$E2E_TMP/prefix
work=$E2E_TMP/work
home=$E2E_TMP/home
mkdir "$work" "$home" "$E2E_TMP/tmp"
printf 'println("Hello, world!");\n' >"$work/hello.al"
cp "$root/examples/counter/counter.al" "$work/counter.al"

# in_prefix COMMAND...: runs COMMAND in $work with only the installed toolchain reachable.
in_prefix() {
    (cd "$work" && env -i HOME="$home" TMPDIR="$E2E_TMP/tmp" LC_ALL=C AGENTLANG_RUNTIME_DIR="$AGENTLANG_RUNTIME_DIR" \
        PATH="$prefix/bin:/usr/bin:/bin" "$@")
}

# ---- install -----------------------------------------------------------------------------------
mk install PREFIX="$prefix"
[ "$MK_RC" -eq 0 ] || e2e_fail "make install exited $MK_RC: $(cat "$E2E_TMP/make.out")"
check_layout "$prefix"
"$prefix/bin/agentlang-host" --print-platform >"$E2E_TMP/platform.json" || e2e_fail "installed host --print-platform failed"
cmp -s "$E2E_TMP/platform.json" "$prefix/share/agentlang/platform/base.alplatform.json" \
    || e2e_fail "the installed host does not implement the installed platform data"
grep -q '^dir \.$' "$prefix/share/agentlang/install-manifest" || e2e_fail "the manifest does not record the new prefix"
result install files=5 prefix_outside_checkout=true

# ---- hello -------------------------------------------------------------------------------------
in_prefix agentlang run hello.al >"$E2E_TMP/hello.out" 2>"$E2E_TMP/hello.err"
rc=$?
[ "$rc" -eq 0 ] || e2e_fail "installed agentlang run hello.al exited $rc: $(cat "$E2E_TMP/hello.err")"
exact "$E2E_TMP/hello.out" 'Hello, world!\n'
[ ! -s "$E2E_TMP/hello.err" ] || e2e_fail "unexpected stderr: $(cat "$E2E_TMP/hello.err")"
left=$(ls -A "$work")
[ "$left" = "$(printf 'counter.al\nhello.al')" ] || e2e_fail "the run left files in the program directory: $left"
# The same run with the whole checkout hidden behind an empty tmpfs.
hidden=false
if command -v bwrap >/dev/null && bwrap --ro-bind / / --dev /dev true 2>/dev/null; then
    (cd "$work" && bwrap --ro-bind / / --dev /dev --proc /proc --tmpfs "$root" --bind "$E2E_TMP" "$E2E_TMP" --chdir "$work" \
        env -i HOME="$home" TMPDIR="$E2E_TMP/tmp" LC_ALL=C AGENTLANG_RUNTIME_DIR="$AGENTLANG_RUNTIME_DIR" \
        PATH="$prefix/bin:/usr/bin:/bin" sh -c '[ -z "$(ls -A "$1")" ] || exit 99; agentlang run hello.al' sh "$root" \
        >"$E2E_TMP/hello.out" 2>"$E2E_TMP/hello.err")
    rc=$?
    [ "$rc" -ne 99 ] || e2e_fail "the checkout is still visible inside the sandbox"
    [ "$rc" -eq 0 ] || e2e_fail "with the checkout hidden, agentlang run hello.al exited $rc: $(cat "$E2E_TMP/hello.err")"
    exact "$E2E_TMP/hello.out" 'Hello, world!\n'
    hidden=true
fi
e2e_assert_clean
result hello stdout='"Hello, world!\n"' exit=0 env='"PREFIX/bin only"' checkout_hidden="$hidden"

# ---- json_envelope -----------------------------------------------------------------------------
in_prefix agentlang --json run hello.al >"$E2E_TMP/json.out" 2>"$E2E_TMP/json.err"
rc=$?
[ "$rc" -eq 0 ] || e2e_fail "--json run exited $rc: $(cat "$E2E_TMP/json.out" "$E2E_TMP/json.err")"
[ "$(wc -l <"$E2E_TMP/json.out")" -eq 1 ] || e2e_fail "stdout is not one envelope: $(cat "$E2E_TMP/json.out")"
json_eval "$(cat "$E2E_TMP/json.out")" 'v["ok"] is True and v["result"]["run_once"] is True and v["result"]["exit_status"] == 0'
exact "$E2E_TMP/json.err" 'Hello, world!\n'
result json_envelope envelopes=1 ok=true

# ---- installed_host ----------------------------------------------------------------------------
# The exit trap's cleanup uses this CLI while a host from the prefix may be running.
saved_agentlang=$AGENTLANG
AGENTLANG=$prefix/bin/agentlang
out=$(in_prefix agentlang --json run counter.al --paused --detach) || e2e_fail "detached run failed: $out"
pid=$(json_field "$out" result.pid)
id=$(json_field "$out" result.id)
exe=$(readlink "/proc/$pid/exe") || e2e_fail "host $pid is not running"
[ "$exe" = "$prefix/bin/agentlang-host" ] || e2e_fail "the installed CLI started $exe"
out=$(in_prefix agentlang --json stop "$id") || e2e_fail "stop failed: $out"
assert_field "$out" result.stopped true
AGENTLANG=$saved_agentlang
e2e_assert_clean
result installed_host host='"PREFIX/bin/agentlang-host"' stopped=true

# ---- uninstall ---------------------------------------------------------------------------------
mk uninstall PREFIX="$prefix"
[ "$MK_RC" -eq 0 ] || e2e_fail "make uninstall exited $MK_RC: $(cat "$E2E_TMP/make.out")"
[ ! -e "$prefix" ] || e2e_fail "uninstall left: $(cd "$prefix" && find . | LC_ALL=C sort)"
result uninstall prefix_removed=true

# ---- shared_prefix -----------------------------------------------------------------------------
shared=$E2E_TMP/shared
mkdir -p "$shared/bin" "$shared/share/doc/other" "$shared/lib"
printf '#!/bin/sh\necho other\n' >"$shared/bin/other-tool"
chmod 755 "$shared/bin/other-tool"
printf 'notes\n' >"$shared/share/doc/other/README"
snapshot "$shared" >"$E2E_TMP/before"
(cd "$root" && sh "$script" install "$shared") >"$E2E_TMP/make.out" 2>&1 || e2e_fail "install: $(cat "$E2E_TMP/make.out")"
(cd "$root" && sh "$script" install "$shared") >"$E2E_TMP/make.out" 2>&1 || e2e_fail "reinstall: $(cat "$E2E_TMP/make.out")"
manifest_dirs=$(sed -n 's/^dir //p' "$shared/share/agentlang/install-manifest" | tr '\n' ' ')
[ "$manifest_dirs" = "share/agentlang share/agentlang/platform " ] || e2e_fail "the reinstall records created directories: $manifest_dirs"
[ "$(cat "$shared/bin/other-tool")" = "$(printf '#!/bin/sh\necho other')" ] || e2e_fail "install changed bin/other-tool"
mk uninstall PREFIX="$shared"
[ "$MK_RC" -eq 0 ] || e2e_fail "make uninstall exited $MK_RC: $(cat "$E2E_TMP/make.out")"
snapshot "$shared" >"$E2E_TMP/after"
cmp -s "$E2E_TMP/before" "$E2E_TMP/after" || e2e_fail "the prefix changed: $(diff "$E2E_TMP/before" "$E2E_TMP/after")"
result shared_prefix unchanged=true reinstall=true

# ---- changed_file_kept -------------------------------------------------------------------------
(cd "$root" && sh "$script" install "$shared") >"$E2E_TMP/make.out" 2>&1 || e2e_fail "install: $(cat "$E2E_TMP/make.out")"
printf 'local note\n' >>"$shared/share/agentlang/agentlang-host.evidence.json"
(cd "$root" && sh "$script" uninstall "$shared") >"$E2E_TMP/un.out" 2>"$E2E_TMP/un.err" \
    || e2e_fail "uninstall exited $?: $(cat "$E2E_TMP/un.err")"
grep -q "kept $shared/share/agentlang/agentlang-host.evidence.json" "$E2E_TMP/un.err" \
    || e2e_fail "no notice for the kept file: $(cat "$E2E_TMP/un.err")"
left=$(cd "$shared" && find share/agentlang bin -name '*agentlang*' | LC_ALL=C sort | tr '\n' ' ')
[ "$left" = "share/agentlang share/agentlang/agentlang-host.evidence.json " ] || e2e_fail "uninstall left: $left"
rm -r "$shared/share/agentlang"
snapshot "$shared" >"$E2E_TMP/after"
cmp -s "$E2E_TMP/before" "$E2E_TMP/after" || e2e_fail "the prefix changed: $(diff "$E2E_TMP/before" "$E2E_TMP/after")"
result changed_file_kept kept='"share/agentlang/agentlang-host.evidence.json"' notice=true

# ---- destdir -----------------------------------------------------------------------------------
stage=$E2E_TMP/stage
mk install PREFIX=/opt/agentlang DESTDIR="$stage"
[ "$MK_RC" -eq 0 ] || e2e_fail "make install DESTDIR exited $MK_RC: $(cat "$E2E_TMP/make.out")"
[ "$(cd "$stage" && find . -maxdepth 2 | LC_ALL=C sort | tr '\n' ' ')" = ". ./opt ./opt/agentlang " ] \
    || e2e_fail "DESTDIR holds: $(cd "$stage" && find . | LC_ALL=C sort)"
check_layout "$stage/opt/agentlang"
mk uninstall PREFIX=/opt/agentlang DESTDIR="$stage"
[ "$MK_RC" -eq 0 ] || e2e_fail "make uninstall DESTDIR exited $MK_RC: $(cat "$E2E_TMP/make.out")"
[ "$(cd "$stage" && find . | LC_ALL=C sort | tr '\n' ' ')" = ". ./opt " ] \
    || e2e_fail "uninstall left: $(cd "$stage" && find . | LC_ALL=C sort)"
result destdir staged='"DESTDIR/opt/agentlang"' removed=true

# ---- uninstall_empty ---------------------------------------------------------------------------
mk uninstall PREFIX="$shared"
[ "$MK_RC" -eq 0 ] || e2e_fail "uninstall of nothing exited $MK_RC: $(cat "$E2E_TMP/make.out")"
grep -q 'nothing installed' "$E2E_TMP/make.out" || e2e_fail "no notice: $(cat "$E2E_TMP/make.out")"
snapshot "$shared" >"$E2E_TMP/after"
cmp -s "$E2E_TMP/before" "$E2E_TMP/after" || e2e_fail "the prefix changed: $(diff "$E2E_TMP/before" "$E2E_TMP/after")"
result uninstall_empty exit=0 unchanged=true

# ---- unqualified -------------------------------------------------------------------------------
fake=$E2E_TMP/fake-runtime
mkdir "$fake"
cp "$root/runtime/build/agentlang-host" "$root/runtime/build/agentlang-host.evidence.json" "$fake/"
(cd "$root" && AL_RUNTIME="$fake" sh "$script" install "$E2E_TMP/refused") >"$E2E_TMP/un.out" 2>"$E2E_TMP/un.err"
rc=$?
[ "$rc" -eq 1 ] || e2e_fail "installing an unqualified host exited $rc"
grep -q 'is not qualified' "$E2E_TMP/un.err" || e2e_fail "no reason given: $(cat "$E2E_TMP/un.err")"
[ ! -e "$E2E_TMP/refused" ] || e2e_fail "a refused install wrote $(find "$E2E_TMP/refused")"
result unqualified exit=1 written=false

echo "PASS install: 10 cases"
