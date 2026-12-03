//! expect: ok

fn smallest() -> i8 {
    return -128i8;
}

fn largest() -> u8 {
    return 255;
}

struct State {
    n: i64,
}

cell c {
    state: State;
    caps: [];
}

fn c.init() -> State {
    return State { n: 0 };
}

fn c.step(inout s: State, dt: f64) -> void {
    s.n = cast<i64>(dt);
}
