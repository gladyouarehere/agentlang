//! expect: E_LEX_BAD_ESCAPE @ 2:35
fn bad() -> void { al_log_str(in "\u{D800}"); }
