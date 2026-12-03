//! expect: UNSPECIFIED How is a required init that constructs state larger than 64 KiB exempted from the source-frame temporary limit?

struct Large {
    data: [u8; 65537],
}

cell c {
    state: Large;
    caps: [];
}

fn c.init() -> Large {
    return Large { data: [0; 65537] };
}

fn c.step(inout s: Large, dt: f64) -> void {
    s.data[0] = cast<u8>(dt);
}
