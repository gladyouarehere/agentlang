//! expect: ok
fn log_all() caps [log] -> void {
    al_log_str(in "");
    al_log_str(in "UTF-8: café 雪");
    al_log_str(in "\n\t\r\\\"\0\x41\u{1F642}");
}
