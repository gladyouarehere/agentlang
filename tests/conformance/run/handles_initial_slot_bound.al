//! expect: UNSPECIFIED Is the initial handles() slot bound the arena high watermark or its allocated capacity?
//! ticks: 1

struct State {
    arena: Arena<i32>,
    seen: usize,
}

cell counter {
    state: State;
    caps: [];
}

fn counter.init() -> State {
    return State { arena: arena_new(), seen: 0 };
}

fn counter.step(inout s: State, dt: f64) -> void {
    arena_alloc(inout s.arena, 1);
    for h in handles(in s.arena) {
        s.seen += 1;
        if s.arena[h] == 1 {
            arena_alloc(inout s.arena, 2);
        }
    }
}
