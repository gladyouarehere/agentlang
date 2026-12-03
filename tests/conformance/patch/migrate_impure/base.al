extern "C" fn al_log_i64(value: i64) caps [log] -> void;

struct CounterState {
    count: i64,
}

cell counter {
    state: CounterState;
    caps: [log];
}

fn counter.init() -> CounterState {
    return CounterState { count: 2 };
}

fn counter.step(inout s: CounterState, dt: f64) caps [log] -> void {
    s.count += 1;
    al_log_i64(s.count);
}
