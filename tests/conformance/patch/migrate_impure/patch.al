patch counter base #{{ir_hash}} {
    migrate CounterState#{{type_hash:CounterState}} -> CounterState (old) {
        al_log_i64(old.count);
        return CounterState { count: old.count };
    }
}
