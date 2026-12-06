struct CounterState { value: i64 }
pub struct model::State { total: i64 }
pub fn math::next(n: i64) -> i64 { return n + 1; }

cell counter { state: CounterState; }
fn counter.init() -> CounterState { return CounterState { value: 21 }; }
fn counter.step(inout s: CounterState, dt: f64) -> void {}
