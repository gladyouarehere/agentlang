// Port of Sieve from Are We Fast Yet.
struct S {
    checksum: u64,
}

cell sieve {
    state: S;
    caps: [];
}

fn sieve.init() -> S {
    return S { checksum: 0 };
}

fn sieve.step(inout s: S, _dt: f64) -> void {
    let mut flags: [bool; 5000] = [true; _];
    let mut prime_count: i32 = 0;
    for i in 2i32..5001i32 {
        if flags[cast<usize>(i - 1)] {
            prime_count = prime_count + 1;
            let mut k: i32 = i + i;
            while k <= 5000 {
                flags[cast<usize>(k - 1)] = false;
                k = k + i;
            }
        }
    }
    s.checksum = cast<u64>(prime_count);
}
