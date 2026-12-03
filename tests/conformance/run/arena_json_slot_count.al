//! expect: UNSPECIFIED Is Arena JSON slots the arena high watermark or its allocated capacity?
//! ticks: 1

struct State {
    values: Arena<i64>,
}

cell counter {
    state: State;
    caps: [];
}

fn counter.init() -> State {
    return State { values: arena_new() };
}

fn counter.step(inout s: State, dt: f64) -> void {
    arena_alloc(inout s.values, 12);
    arena_alloc(inout s.values, 34);
}
