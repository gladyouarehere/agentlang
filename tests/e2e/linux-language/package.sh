#!/bin/sh
# Build twice against one versioned library; distribute only the packages (§10.6.9).
: "${E2E_LIB:=$(cd "$(dirname "$0")/../lib" && pwd)}"
. "$E2E_LIB/common.sh"
e2e_init
root=$(cd "$E2E_LIB/../../.." && pwd)
case $AGENTLANG in /*) ;; *) AGENTLANG=$(pwd)/$AGENTLANG ;; esac
src=$E2E_TMP/author
prefix=$E2E_TMP/recipient
mkdir -p "$src/shared" "$src/one" "$src/two" "$E2E_TMP/home" || e2e_fail mkdir
printf 'pub fn enough(n: u64) -> bool { return n >= 2; }\n' >"$src/shared/shared.al"
version() {
    printf '{"format":"agentlang.project/v3","name":"shared","version":"%s","sources":["shared.al"]}\n' "$1" >"$src/shared/lib.alproj"
}
version 1.4.0
for app in one two; do
    printf '%s\n' '{"format":"agentlang.project/v3","libraries":["../shared/lib.alproj"],"requires":[{"name":"shared","version":"1.3.2"}],"sources":["main.al"]}' >"$src/$app/app.alproj"
    printf 'import shared;\nif shared::enough(2) { println("%s"); }\n' "$app" >"$src/$app/main.al"
    al package "$src/$app/app.alproj" -o "$E2E_TMP/$app.alpkg"
    assert_exit 0
    assert_field "$AL_OUT" result.libraries.0.version 1.4.0
    assert_field "$AL_OUT" result.inputs 4
    printf '%s' "$AL_OUT" >"$E2E_TMP/$app.json"
done
version 2.0.0
al package "$src/one/app.alproj" -o "$E2E_TMP/refused"
assert_exit 2
assert_field "$AL_OUT" error.code E_LIBRARY_VERSION
assert_field "$AL_OUT" error.details.required 1.3.2
assert_field "$AL_OUT" error.details.found 2.0.0
[ ! -e "$E2E_TMP/refused" ] || e2e_fail 'version refusal created output'
rm -r "$src" || e2e_fail 'could not remove authoring fixture'

# Install into an empty prefix. Neither the build nor the launch can consult the source fixture.
rt=${AGENTLANG_HOST:-$root/runtime/build/agentlang-host}
(cd "$root" && AL_CLI="$AGENTLANG" AL_RUNTIME="$(dirname "$rt")" sh packaging/linux/install.sh install "$prefix") || e2e_fail install
cd "$E2E_TMP" || e2e_fail cd
hide_checkout=false
if command -v bwrap >/dev/null && bwrap --ro-bind / / --unshare-net true 2>/dev/null; then hide_checkout=true; fi
recipient() {
    set -- env -i HOME="$E2E_TMP/home" PATH="$prefix/bin:/usr/bin:/bin" TMPDIR="$E2E_TMP" AGENTLANG_RUNTIME_DIR="$AGENTLANG_RUNTIME_DIR" agentlang "$@"
    if "$hide_checkout"; then
        bwrap --ro-bind / / --dev /dev --proc /proc --unshare-net --tmpfs "$root" --bind "$E2E_TMP" "$E2E_TMP" --chdir "$E2E_TMP" "$@"
    else
        "$@"
    fi
}
for app in one two; do
    pkg=$app.alpkg
    built=$(recipient --json build "$pkg" -o "$app.rebuilt") || e2e_fail "offline build: $built"
    original=$(cat "$app.json")
    for hash in ir_hash bundle_hash; do
        assert_field "$built" "result.$hash" "$(json_field "$original" "result.$hash")"
    done
    for artifact in "$pkg" "$app.rebuilt"; do
        result=$(recipient --json run "$artifact" 2>out) || e2e_fail "launch $artifact: $result"
        assert_field "$result" result.host "$prefix/bin/agentlang-host"
        assert_field "$result" result.exit_status 0
        printf '%s\n' "$app" | cmp - out || e2e_fail "wrong output from $artifact"
    done
done
al run one.alpkg --detach
assert_exit 2
assert_field "$AL_OUT" error.details.run_once true
ln -s one.alpkg alias || e2e_fail symlink
al build one.alpkg -o alias
assert_exit 2
assert_field "$AL_OUT" error.code E_USAGE
blob=$(python3 -c 'import json; print(json.load(open("one.alpkg/package.json"))["units"][1]["members"][0])') || e2e_fail lock
printf 'changed' >"one.alpkg/inputs/$blob"
al build one.alpkg -o damaged
assert_exit 3
assert_field "$AL_OUT" error.code E_PACKAGE
assert_field "$AL_OUT" error.details.reason hash
[ ! -e damaged ] || e2e_fail 'damaged input produced a bundle'
echo 'PASS package: shared dependency, version refusal, offline rebuild, clean-prefix execution and input integrity'
