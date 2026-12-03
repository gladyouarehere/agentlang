//! expect: UNSPECIFIED Should `1.` report E_LEX_BAD_NUMBER, or a parser error for a field access missing its identifier?
fn number() -> f64 { return 1.; }
