# Grid runner

A small live-editable game written in agentlang. Tap the arrow keys to move the green player to the yellow square. Blue squares are walls. Each pickup adds a red square to the score strip and plays a short sound; filling the strip wins. The window can be resized or closed normally.

## Play on a Linux desktop

Build the toolchain and the two separate providers. A running PulseAudio-compatible server and SDL2 display are required.

```sh
make build-compiler
make -C providers/window
make -C providers/sound
work=$(mktemp -d /tmp/al-game.XXXXXX)
export AGENTLANG_RUNTIME_DIR="$work/rt"
export AGENTLANG_WINDOW_SOCKET="$work/window.sock"
export AGENTLANG_SOUND_SOCKET="$work/sound.sock"
mkdir -m 700 "$AGENTLANG_RUNTIME_DIR"
providers/window/build/agentlang-window & window_pid=$!
providers/sound/build/agentlang-sound & sound_pid=$!
for _ in $(seq 100); do
    [ -S "$AGENTLANG_WINDOW_SOCKET" ] && [ -S "$AGENTLANG_SOUND_SOCKET" ] && break
    sleep .05
done
if [ -S "$AGENTLANG_WINDOW_SOCKET" ] && [ -S "$AGENTLANG_SOUND_SOCKET" ]; then
    ./compiler/target/debug/agentlang run examples/grid-runner/game.al --tick-ms 100 --grant window,sound --detach
else
    echo "A game provider did not start" >&2
fi
```

The game state and provider errors are visible with `./compiler/target/debug/agentlang state game --json`. Closing the window closes both game resources; stop the cell and providers when finished:

```sh
./compiler/target/debug/agentlang stop game
kill "$window_pid" "$sound_pid"
wait "$window_pid" "$sound_pid" 2>/dev/null || :
```

## Live edit and replay

`speed.al` changes movement from one square per keypress to two, checking every intermediate square for walls and pickups. `migrate.al` adds a collision counter to the existing player; `broken.al` traps during probation and is rolled back. Each is a patch template: fill its `{{ir_hash}}` and, for migration, `{{type_hash:Player}}` from the same live `inspect` result before applying it with `agentlang patch game <file>`. Use `--probation-ticks 0` for the first two patches to compare the exact player position and score before and after.

`input.txt` records the key names, observed SDL scancodes and expected positions and scores for one playthrough, including a wall collision, a pickup, both successful edits and the rejected edit. From the repository root, run:

```sh
sh tests/e2e/linux-language/game.sh
```

The test uses a private Xvfb window, injects those keys through X11, checks the displayed pixels and retained window and process, and compares captured scoring PCM byte for byte. Its capture sink is silent; playing on the desktop uses the real sound provider instead.
