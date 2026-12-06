struct Window { unused: u8 }

extern "C" fn al_window_open(width: u32, height: u32) caps [window] -> Handle<Window>;
extern "C" fn al_window_next(h: Handle<Window>) caps [window] -> i64;
extern "C" fn al_window_close(h: Handle<Window>) caps [window] -> bool;

struct WindowState {
    window: Handle<Window>,
    last_event: i64,
    closed: bool,
}

cell window_demo {
    state: WindowState;
    caps: [window];
}

fn window_demo.init() caps [window] -> WindowState {
    return WindowState { window: al_window_open(640, 480), last_event: 0, closed: false };
}

fn window_demo.step(inout s: WindowState, dt: f64) caps [window] -> void {
    if !s.closed {
        let event = al_window_next(s.window);
        if event != -11 { s.last_event = event; }
        if event > 0 {
            let kind = event / 281474976710656;
            if kind == 4 || kind == 5 { s.closed = al_window_close(s.window); }
        }
    }
}

fn window_demo.destroy(inout s: WindowState) caps [window] -> void {
    if !s.closed { al_window_close(s.window); }
}
