patch counter base #{{ir_hash}} {
    extern "C" fn al_log_str(in message: str) caps [log] -> void;

    caps: [log];

    fn counter.step(inout s: CounterState, dt: f64) caps [log] -> void {
        s.count += 10;
        al_log_str(in "probation rollback marker");
        assert s.count < 10;
    }
}
