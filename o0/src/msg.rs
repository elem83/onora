use crate::span::{FileManager, Span};
use std::fmt::Write as _;

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub enum CompileError {
    Lexer(LexerError),
}

impl CompileError {
    pub fn span(self) -> Span {
        match self {
            CompileError::Lexer(e) => e.span(),
        }
    }

    pub fn code(self) -> &'static str {
        match self {
            CompileError::Lexer(e) => e.code(),
        }
    }

    pub fn message(self) -> String {
        match self {
            CompileError::Lexer(e) => e.message(),
        }
    }

    pub fn into_error(self) -> Error {
        match self {
            CompileError::Lexer(e) => e.into_error(),
        }
    }

    pub fn report(self, db: &mut MsgDB) {
        db.push(self.into_error());
    }
}

impl From<LexerError> for CompileError {
    fn from(e: LexerError) -> Self {
        CompileError::Lexer(e)
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub enum LexerError {
    UnexpectedChar { span: Span, found: char },
    InvalidInt { span: Span },
    InvalidFloat { span: Span },
    UnterminatedString { span: Span },
    UnterminatedChar { span: Span },
    EmptyChar { span: Span },
    CharTooLong { span: Span },
    InvalidEscape { span: Span, found: char },
    UnterminatedComment { span: Span },
}

impl LexerError {
    pub fn span(self) -> Span {
        match self {
            LexerError::UnexpectedChar { span, .. } => span,
            LexerError::InvalidInt { span } => span,
            LexerError::InvalidFloat { span } => span,
            LexerError::UnterminatedString { span } => span,
            LexerError::UnterminatedChar { span } => span,
            LexerError::EmptyChar { span } => span,
            LexerError::CharTooLong { span } => span,
            LexerError::InvalidEscape { span, .. } => span,
            LexerError::UnterminatedComment { span } => span,
        }
    }

    pub fn code(self) -> &'static str {
        match self {
            LexerError::UnexpectedChar { .. } => "E1001",
            LexerError::InvalidInt { .. } => "E1002",
            LexerError::InvalidFloat { .. } => "E1003",
            LexerError::UnterminatedString { .. } => "E1004",
            LexerError::UnterminatedChar { .. } => "E1005",
            LexerError::EmptyChar { .. } => "E1006",
            LexerError::CharTooLong { .. } => "E1007",
            LexerError::InvalidEscape { .. } => "E1008",
            LexerError::UnterminatedComment { .. } => "E1009",
        }
    }

    pub fn message(self) -> String {
        match self {
            LexerError::UnexpectedChar { found, .. } => {
                format!("unexpected character `{found}`")
            }
            LexerError::InvalidInt { .. } => "integer literal out of range".to_string(),
            LexerError::InvalidFloat { .. } => "float literal out of range".to_string(),
            LexerError::UnterminatedString { .. } => "unterminated string literal".to_string(),
            LexerError::UnterminatedChar { .. } => "unterminated character literal".to_string(),
            LexerError::EmptyChar { .. } => "empty character literal".to_string(),
            LexerError::CharTooLong { .. } => "character literal too long".to_string(),
            LexerError::InvalidEscape { found, .. } => {
                format!("unknown escape `{found}`")
            }
            LexerError::UnterminatedComment { .. } => "unterminated block comment".to_string(),
        }
    }

    fn label(self) -> &'static str {
        match self {
            LexerError::UnexpectedChar { .. } => "unexpected character here",
            LexerError::InvalidInt { .. } => "does not fit in 64 bits",
            LexerError::InvalidFloat { .. } => "does not fit in 64 bits",
            LexerError::UnterminatedString { .. } => "string starts here",
            LexerError::UnterminatedChar { .. } => "character starts here",
            LexerError::EmptyChar { .. } => "empty character here",
            LexerError::CharTooLong { .. } => "more than one character here",
            LexerError::InvalidEscape { .. } => "invalid escape here",
            LexerError::UnterminatedComment { .. } => "comment starts here",
        }
    }

    pub fn help(self) -> Option<&'static str> {
        match self {
            LexerError::UnexpectedChar { .. } => None,
            LexerError::InvalidInt { .. } => Some("use a smaller integer literal"),
            LexerError::InvalidFloat { .. } => Some("use a smaller float literal"),
            LexerError::UnterminatedString { .. } => Some("add a closing `\"`"),
            LexerError::UnterminatedChar { .. } => Some("add a closing `'`"),
            LexerError::EmptyChar { .. } => Some("write a character between the quotes"),
            LexerError::CharTooLong { .. } => Some("use a string literal for text"),
            LexerError::InvalidEscape { .. } => {
                Some("valid escapes are `\\n`, `\\t`, `\\r`, `\\0`, `\\\\`, `\\'`")
            }
            LexerError::UnterminatedComment { .. } => Some("add a closing `*/`"),
        }
    }

    pub fn into_error(self) -> Error {
        let mut b = Error::error(self.message())
            .code(self.code())
            .primary(self.span(), self.label());
        if let Some(h) = self.help() {
            b = b.help(h);
        }
        b.build()
    }

    pub fn report(self, db: &mut MsgDB) {
        db.push(self.into_error());
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Severity {
    Error,
    Warning,
    Note,
}

impl Severity {
    fn name(self) -> &'static str {
        match self {
            Severity::Error => "error",
            Severity::Warning => "warning",
            Severity::Note => "note",
        }
    }
}

#[derive(Clone, Debug)]
pub struct Label {
    pub span: Span,
    pub text: String,
    pub primary: bool,
}

#[derive(Clone, Debug)]
pub struct Error {
    pub severity: Severity,
    pub code: Option<&'static str>,
    pub msg: String,
    pub labels: Vec<Label>,
    pub help: Option<String>,
    pub note: Option<String>,
}

impl Error {
    pub fn error(msg: impl Into<String>) -> ErrorBuilder {
        ErrorBuilder::new(Severity::Error, msg)
    }

    pub fn warning(msg: impl Into<String>) -> ErrorBuilder {
        ErrorBuilder::new(Severity::Warning, msg)
    }

    pub fn note(msg: impl Into<String>) -> ErrorBuilder {
        ErrorBuilder::new(Severity::Note, msg)
    }
}

pub struct ErrorBuilder {
    inner: Error,
}

impl ErrorBuilder {
    fn new(severity: Severity, msg: impl Into<String>) -> Self {
        Self {
            inner: Error {
                severity,
                code: None,
                msg: msg.into(),
                labels: Vec::new(),
                help: None,
                note: None,
            },
        }
    }

    pub fn code(mut self, code: &'static str) -> Self {
        self.inner.code = Some(code);
        self
    }

    pub fn primary(mut self, span: Span, text: impl Into<String>) -> Self {
        self.inner.labels.push(Label {
            span,
            text: text.into(),
            primary: true,
        });
        self
    }

    pub fn secondary(mut self, span: Span, text: impl Into<String>) -> Self {
        self.inner.labels.push(Label {
            span,
            text: text.into(),
            primary: false,
        });
        self
    }

    pub fn help(mut self, help: impl Into<String>) -> Self {
        self.inner.help = Some(help.into());
        self
    }

    pub fn note(mut self, note: impl Into<String>) -> Self {
        self.inner.note = Some(note.into());
        self
    }

    pub fn build(self) -> Error {
        self.inner
    }

    pub fn emit(self, db: &mut MsgDB) {
        db.push(self.inner);
    }
}

pub struct MsgDB {
    errors: Vec<Error>,
}

impl Default for MsgDB {
    fn default() -> Self {
        Self::new()
    }
}

impl MsgDB {
    pub fn new() -> Self {
        Self { errors: Vec::new() }
    }

    pub fn push(&mut self, error: Error) {
        self.errors.push(error);
    }

    pub fn report(&mut self, error: CompileError) {
        self.push(error.into_error());
    }

    pub fn len(&self) -> usize {
        self.errors.len()
    }

    pub fn is_empty(&self) -> bool {
        self.errors.is_empty()
    }

    pub fn has_errors(&self) -> bool {
        self.errors.iter().any(|e| e.severity == Severity::Error)
    }

    pub fn render(&self, fm: &FileManager) -> String {
        let mut order: Vec<usize> = (0..self.errors.len()).collect();
        order.sort_by_key(|&i| {
            self.errors[i]
                .labels
                .first()
                .map(|l| (l.span.file.raw(), l.span.start))
                .unwrap_or((u32::MAX, u32::MAX))
        });
        let mut out = String::new();
        for &i in &order {
            render_one(&mut out, fm, &self.errors[i]);
        }
        out
    }
}

fn locate(src: &str, offset: u32) -> (usize, usize, &str) {
    let off = (offset as usize).min(src.len());
    let mut line_start = 0usize;
    let mut num = 1usize;
    for line in src.split_inclusive('\n') {
        let end = line_start + line.len();
        if off < end || end == src.len() {
            let text = line.strip_suffix('\n').unwrap_or(line);
            let text = text.strip_suffix('\r').unwrap_or(text);
            return (num, off - line_start + 1, text);
        }
        line_start = end;
        num += 1;
    }
    (num, 1, "")
}

fn render_one(out: &mut String, fm: &FileManager, e: &Error) {
    let _ = write!(out, "{}", e.severity.name());
    if let Some(code) = e.code {
        let _ = write!(out, "[{code}]");
    }
    let _ = writeln!(out, ": {}", e.msg);
    for label in &e.labels {
        render_label(out, fm, label);
    }
    if let Some(help) = &e.help {
        let _ = writeln!(out, " = help: {help}");
    }
    if let Some(note) = &e.note {
        let _ = writeln!(out, " = note: {note}");
    }
}

fn render_label(out: &mut String, fm: &FileManager, label: &Label) {
    let src = fm.text(label.span.file);
    let (num, col, text) = locate(src, label.span.start);
    let path = fm.name(label.span.file).display();
    let _ = writeln!(out, " --> {path}:{num}:{col}");
    let gutter = num.to_string().len();
    let pad = " ".repeat(gutter);
    let _ = writeln!(out, "{pad} |");
    let _ = writeln!(out, "{num} | {text}");
    let mark = if label.primary { '^' } else { '-' };
    let start0 = (col - 1).min(text.len());
    let avail = text.len().saturating_sub(start0).max(1);
    let width = (label.span.len as usize).clamp(1, avail);
    let mut markers = String::new();
    for _ in 0..start0 {
        markers.push(' ');
    }
    for _ in 0..width {
        markers.push(mark);
    }
    if label.text.is_empty() {
        let _ = writeln!(out, "{pad} | {markers}");
    } else {
        let _ = writeln!(out, "{pad} | {markers} {}", label.text);
    }
}
