//! ticks: 1
//! expect-state: {"root":3.5,"floor_value":-2,"ceiling_value":-1}

extern "C" fn al_sqrt_f32(value: f32) -> f32;
extern "C" fn al_floor_f64(value: f64) -> f64;
extern "C" fn al_ceil_f64(value: f64) -> f64;

struct State {
    root: f32,
    floor_value: f64,
    ceiling_value: f64,
}

cell counter {
    state: State;
    caps: [];
}

fn counter.init() -> State {
    return State { root: 0.0, floor_value: 0.0, ceiling_value: 0.0 };
}

fn counter.step(inout s: State, dt: f64) -> void {
    s.root = al_sqrt_f32(12.25);
    s.floor_value = al_floor_f64(-1.75);
    s.ceiling_value = al_ceil_f64(-1.75);
}
