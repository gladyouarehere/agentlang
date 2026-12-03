use serde::Serialize;
use serde_json::Value;

/// A half-open UTF-8 byte range with 1-based, Unicode-scalar coordinates.
#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Span {
    pub file: String,
    pub start: usize,
    pub end: usize,
    pub line: usize,
    pub col: usize,
    pub end_line: usize,
    pub end_col: usize,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Fix {
    pub span: Span,
    pub replacement: String,
    pub description: String,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum Severity {
    Error,
    Warning,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Diagnostic {
    pub code: &'static str,
    pub severity: Severity,
    pub message: String,
    pub span: Span,
    pub details: Value,
    #[serde(skip_serializing_if = "Vec::is_empty")]
    pub fixes: Vec<Fix>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
pub struct DiagCodeInfo {
    pub code: &'static str,
    pub title: &'static str,
    pub explanation: &'static str,
    pub example: &'static str,
    pub fix_hint: &'static str,
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::{json, to_value};

    #[test]
    fn json_preserves_byte_offsets_and_scalar_columns() {
        let mut diagnostic = Diagnostic {
            code: "E_LEX_UNEXPECTED_CHAR",
            severity: Severity::Error,
            message: "Unexpected character".into(),
            // '@' immediately after 'é'.
            span: Span {
                file: "example.al".into(),
                start: 2,
                end: 3,
                line: 1,
                col: 2,
                end_line: 1,
                end_col: 3,
            },
            details: json!({"found": "@"}),
            fixes: vec![],
        };
        let mut expected = json!({
            "code": "E_LEX_UNEXPECTED_CHAR",
            "severity": "error",
            "message": "Unexpected character",
            "span": {"file": "example.al", "start": 2, "end": 3,
                     "line": 1, "col": 2, "end_line": 1, "end_col": 3},
            "details": {"found": "@"},
        });
        assert_eq!(to_value(&diagnostic).unwrap(), expected);

        diagnostic.fixes.push(Fix {
            span: diagnostic.span.clone(),
            replacement: "".into(),
            description: "Remove the character".into(),
        });
        expected["fixes"] = json!([{
            "span": expected["span"],
            "replacement": "",
            "description": "Remove the character",
        }]);
        assert_eq!(to_value(&diagnostic).unwrap(), expected);
    }
}
