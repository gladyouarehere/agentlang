//! expect: E_LEX_UNEXPECTED_CHAR @ 3:26
fn log() caps [log] -> void {
    al_log_str(in "é雪"); @
}
