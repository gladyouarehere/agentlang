patch counter base #{{ir_hash}} {
    extern "C" fn al_log_i64(value: i64) caps [log] -> void;

    caps: [log];

    fn counter.step(inout s: CounterState, dt: f64) caps [log] -> void {
        s.count += 3;
        al_log_i64(s.count);
    }
}
