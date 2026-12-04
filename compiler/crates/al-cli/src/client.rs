//! The NDJSON protocol client (DESIGN.md §8.2).

use std::io::{BufRead, BufReader, Write};
use std::os::unix::net::UnixStream;
use std::path::Path;

use serde_json::{Map, Value, json};

use crate::output::{EXIT_REFUSED, EXIT_TARGET, Failure};
use crate::target::Process;

pub struct Client {
    writer: UnixStream,
    reader: BufReader<UnixStream>,
    socket: String,
    next_id: u64,
}

impl Client {
    pub fn connect(socket: &Path) -> Result<Client, Failure> {
        let stream = UnixStream::connect(socket).map_err(|e| {
            let code = match e.kind() {
                std::io::ErrorKind::NotFound | std::io::ErrorKind::ConnectionRefused => "E_TARGET_NOT_FOUND",
                _ => "E_TRANSPORT",
            };
            Failure::new(EXIT_TARGET, code, format!("cannot connect to {}: {e}", socket.display()),
                json!({"socket": socket, "os_error": e.to_string()}))
        })?;
        let reader = stream.try_clone().map_err(|e| Failure::transport(format!("cannot use the connection: {e}"), json!({"socket": socket})))?;
        Ok(Client { writer: stream, reader: BufReader::new(reader), socket: socket.display().to_string(), next_id: 1 })
    }

    pub fn to(process: &Process) -> Result<Client, Failure> { Client::connect(&process.socket) }

    /// Sends one request and returns the raw reply. Every failure to send the request or to read
    /// a complete reply is `E_TRANSPORT`: the request may or may not have taken effect.
    pub fn request(&mut self, method: &str, params: Value) -> Result<Value, Failure> {
        let id = format!("cli-{}", self.next_id);
        self.next_id += 1;
        let params = if params.is_null() { Value::Object(Map::new()) } else { params };
        let line = json!({"v": 1, "id": id, "method": method, "params": params}).to_string();
        let sent = self.writer.write_all(line.as_bytes()).and_then(|_| self.writer.write_all(b"\n")).and_then(|_| self.writer.flush());
        if let Err(e) = sent {
            return Err(Failure::transport(format!("cannot send the {method} request: {e}"),
                json!({"socket": self.socket, "method": method, "sent": false})));
        }
        let mut reply = String::new();
        let unknown = |why: String| Failure::transport(
            format!("{why}; the {method} request was sent and may or may not have taken effect (check with inspect or history)"),
            json!({"socket": self.socket, "method": method, "sent": true, "outcome": "unknown"}));
        match self.reader.read_line(&mut reply) {
            Ok(0) => return Err(unknown("the process closed the connection before replying".into())),
            Ok(_) if !reply.ends_with('\n') => return Err(unknown("the connection closed in the middle of the reply".into())),
            Ok(_) => {}
            Err(e) => return Err(unknown(format!("cannot read the reply: {e}"))),
        }
        let value: Value = serde_json::from_str(&reply).map_err(|e| unknown(format!("the reply is not valid JSON ({e})")))?;
        if value["id"] != json!(id) || !value["ok"].is_boolean() {
            return Err(unknown("the reply does not answer the request".into()));
        }
        Ok(value)
    }

    /// Sends a request; an error reply is a refusal (exit 4) carrying the host's code and details.
    pub fn call(&mut self, method: &str, params: Value) -> Result<Value, Failure> {
        let reply = self.request(method, params)?;
        if reply["ok"] == json!(true) {
            return Ok(reply.get("result").cloned().unwrap_or_else(|| json!({})));
        }
        Err(refusal(&reply["error"]))
    }
}

/// The host's error object as a failure with exit code 4.
pub fn refusal(error: &Value) -> Failure {
    let code = error["code"].as_str().unwrap_or("E_INTERNAL");
    let message = error["message"].as_str().unwrap_or("the process refused the request");
    let details = error.get("details").filter(|d| d.is_object()).cloned().unwrap_or_else(|| json!({}));
    Failure::new(EXIT_REFUSED, code, message, details)
}
