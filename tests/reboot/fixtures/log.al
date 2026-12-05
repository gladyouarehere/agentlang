// Separate scoped capability proposal: only `log`, and the marker stays untouched.
patch marker base #{{ir_hash}} {
    extern "C" fn al_log_i64(v: i64) caps [log] -> void;

    caps: [log];

    fn marker.step(inout s: MarkState, dt: f64) caps [log] -> void {
        al_log_i64(s.marker);
    }
}
