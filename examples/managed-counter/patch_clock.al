// Asks for the `clock` capability. The cell has no grant for it, so the supervisor records
// the proposal as pending; in the demo the operator denies it.
patch counter base #{{ir_hash}} {
    extern "C" fn al_clock_now_ns() caps [clock] -> u64;
    caps: [clock];

    fn counter.step(inout s: CounterState, dt: f64) caps [clock] -> void {
        if al_clock_now_ns() > 0u64 {
            s.count = s.count + s.step_size * s.multiplier;
        }
    }
}
