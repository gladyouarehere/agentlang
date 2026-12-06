patch counter base #{{ir_hash}} {
    state: model::State;
    fn counter.init() -> model::State { return model::State { total: 0 }; }
    fn counter.step(inout s: model::State, dt: f64) -> void {}
    migrate CounterState#{{type_hash:CounterState}} -> model::State (old) {
        return model::State { total: math::next(old.value) };
    }
}
