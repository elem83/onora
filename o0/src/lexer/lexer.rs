use super::tokens::{Lexed, Token};
use crate::msg::LexerError;
use crate::span::{FileId, FileManager, Span, StringInterner};
use std::borrow::Cow;

pub struct Lexer<'a> {
    src: &'a str,
    file: FileId,
    interner: &'a mut StringInterner,
    pos: usize,
    errs: Vec<LexerError>,
}

impl<'a> Lexer<'a> {
    pub fn new(fm: &'a FileManager, interner: &'a mut StringInterner, file: FileId) -> Self {
        Self {
            src: fm.text(file),
            file,
            interner,
            pos: 0,
            errs: Vec::new(),
        }
    }

    pub fn lex_all(mut self) -> (Lexed, Vec<LexerError>) {
        let mut toks = Vec::with_capacity(self.src.len() / 4 + 16);
        let mut spans = Vec::with_capacity(self.src.len() / 4 + 16);
        let mut nls = Vec::with_capacity(self.src.len() / 4 + 16);
        loop {
            let nl = self.skip_ws_and_comments();
            let Some((tok, span)) = self.next_token_inner() else {
                break;
            };
            toks.push(tok);
            spans.push(span);
            nls.push(nl);
        }
        let end = self.src.len() as u32;
        let file = self.file;
        (Lexed::new(toks, spans, nls, file, end), self.errs)
    }

    fn span(&self, start: usize, end: usize) -> Span {
        Span::new(self.file, start as u32, (end - start) as u32)
    }

    fn peek(&self) -> Option<u8> {
        self.src.as_bytes().get(self.pos).copied()
    }

    fn peek_at(&self, off: usize) -> Option<u8> {
        self.src.as_bytes().get(self.pos + off).copied()
    }

    fn next_token(&mut self) -> Option<(Token, Span)> {
        self.skip_ws_and_comments();
        self.next_token_inner()
    }

    fn next_token_inner(&mut self) -> Option<(Token, Span)> {
        let start = self.pos;
        let b = self.peek()?;
        if b.is_ascii_digit() {
            return Some(self.lex_number(start));
        }
        if b.is_ascii_alphabetic() || b == b'_' {
            return Some(self.lex_ident_or_keyword(start));
        }
        match b {
            b'"' => Some(self.lex_string(start)),
            b'\'' => Some(self.lex_char_or_lifetime(start)),
            b'`' => Some(self.lex_raw_ident(start)),
            _ => Some(self.lex_op(start)),
        }
    }

    fn skip_ws_and_comments(&mut self) -> bool {
        let mut nl = false;
        loop {
            match self.peek() {
                Some(b' ') | Some(b'\t') => {
                    self.pos += 1;
                }
                Some(b'\n') | Some(b'\r') => {
                    nl = true;
                    self.pos += 1;
                }
                Some(b'/') if self.peek_at(1) == Some(b'/') => {
                    self.pos += 2;
                    while let Some(b) = self.peek() {
                        if b == b'\n' {
                            break;
                        }
                        self.pos += 1;
                    }
                }
                Some(b'/') if self.peek_at(1) == Some(b'*') => {
                    let start = self.pos;
                    self.pos += 2;
                    let mut depth = 1usize;
                    while depth > 0 {
                        match (self.peek(), self.peek_at(1)) {
                            (None, _) => {
                                self.errs.push(LexerError::UnterminatedComment {
                                    span: self.span(start, self.pos),
                                });
                                break;
                            }
                            (Some(b'/'), Some(b'*')) => {
                                depth += 1;
                                self.pos += 2;
                            }
                            (Some(b'*'), Some(b'/')) => {
                                depth -= 1;
                                self.pos += 2;
                            }
                            (Some(_), _) => {
                                let ch = self.src[self.pos..].chars().next().unwrap();
                                if ch == '\n' || ch == '\r' {
                                    nl = true;
                                }
                                self.pos += ch.len_utf8();
                            }
                        }
                    }
                }
                _ => break,
            }
        }
        nl
    }

    fn eat_dec_digits(&mut self, saw_us: &mut bool) {
        while let Some(b) = self.peek() {
            match b {
                b'0'..=b'9' => self.pos += 1,
                b'_' => {
                    *saw_us = true;
                    self.pos += 1;
                }
                _ => break,
            }
        }
    }

    fn number_text(&self, start: usize, saw_us: bool) -> Cow<'_, str> {
        let src = self.src;
        if saw_us {
            Cow::Owned(src[start..self.pos].chars().filter(|&c| c != '_').collect())
        } else {
            Cow::Borrowed(&src[start..self.pos])
        }
    }

    fn lex_number(&mut self, start: usize) -> (Token, Span) {
        let mut saw_us = false;
        self.eat_dec_digits(&mut saw_us);
        if self.peek() == Some(b'.') && self.peek_at(1).is_some_and(|b| b.is_ascii_digit()) {
            self.pos += 1;
            self.eat_dec_digits(&mut saw_us);
            let parsed = self.number_text(start, saw_us).parse::<f64>();
            match parsed {
                Ok(v) => (Token::Float(v), self.span(start, self.pos)),
                Err(_) => {
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::InvalidFloat { span });
                    (Token::Float(0.0), span)
                }
            }
        } else {
            let parsed = self.number_text(start, saw_us).parse::<i64>();
            match parsed {
                Ok(v) => (Token::Int(v), self.span(start, self.pos)),
                Err(_) => {
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::InvalidInt { span });
                    (Token::Int(0), span)
                }
            }
        }
    }

    fn lex_ident_or_keyword(&mut self, start: usize) -> (Token, Span) {
        while let Some(b) = self.peek() {
            if b.is_ascii_alphanumeric() || b == b'_' {
                self.pos += 1;
            } else {
                break;
            }
        }
        let word = &self.src[start..self.pos];
        let span = self.span(start, self.pos);
        let tok = match word {
            "true" => Token::Bool(true),
            "false" => Token::Bool(false),
            "fn" => Token::Fn,
            "return" => Token::Return,
            "let" => Token::Let,
            "mut" => Token::Mut,
            "if" => Token::If,
            "else" => Token::Else,
            "then" => Token::Then,
            "loop" => Token::Loop,
            "for" => Token::For,
            "in" => Token::In,
            "while" => Token::While,
            "do" => Token::Do,
            "break" => Token::Break,
            "continue" => Token::Continue,
            "struct" => Token::Struct,
            "enum" => Token::Enum,
            "use" => Token::Use,
            "as" => Token::As,
            "extern" => Token::Extern,
            "end" => Token::End,
            "self" => Token::SelfLower,
            "Self" => Token::SelfUpper,
            _ => Token::Ident(self.interner.intern(word)),
        };
        (tok, span)
    }

    fn lex_string(&mut self, start: usize) -> (Token, Span) {
        self.pos += 1;
        let content_start = self.pos;
        let src = self.src;
        let bytes = src.as_bytes();
        let len = bytes.len();
        let mut i = self.pos;
        while i < len {
            match bytes[i] {
                b'\\' => break,
                b'"' => {
                    let id = self.interner.intern(&src[content_start..i]);
                    self.pos = i + 1;
                    return (Token::String(id), self.span(start, self.pos));
                }
                b'\n' | b'\r' => {
                    self.pos = i;
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::UnterminatedString { span });
                    let id = self.interner.intern(&src[content_start..i]);
                    return (Token::String(id), span);
                }
                _ => i += 1,
            }
        }
        if i >= len {
            self.pos = len;
            let span = self.span(start, self.pos);
            self.errs.push(LexerError::UnterminatedString { span });
            let id = self.interner.intern(&src[content_start..len]);
            return (Token::String(id), span);
        }
        let mut buf = src[content_start..i].to_string();
        self.pos = i;
        loop {
            let rest = &self.src[self.pos..];
            let ch = match rest.chars().next() {
                Some(c) => c,
                None => {
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::UnterminatedString { span });
                    let id = self.interner.intern(&buf);
                    return (Token::String(id), span);
                }
            };
            match ch {
                '"' => {
                    self.pos += 1;
                    let id = self.interner.intern(&buf);
                    return (Token::String(id), self.span(start, self.pos));
                }
                '\n' | '\r' => {
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::UnterminatedString { span });
                    let id = self.interner.intern(&buf);
                    return (Token::String(id), span);
                }
                '\\' => {
                    let esc_start = self.pos;
                    self.pos += 1;
                    match self.src[self.pos..].chars().next() {
                        Some('n') => {
                            self.pos += 1;
                            buf.push('\n');
                        }
                        Some('t') => {
                            self.pos += 1;
                            buf.push('\t');
                        }
                        Some('r') => {
                            self.pos += 1;
                            buf.push('\r');
                        }
                        Some('0') => {
                            self.pos += 1;
                            buf.push('\0');
                        }
                        Some('\\') => {
                            self.pos += 1;
                            buf.push('\\');
                        }
                        Some('\'') => {
                            self.pos += 1;
                            buf.push('\'');
                        }
                        Some('"') => {
                            self.pos += 1;
                            buf.push('"');
                        }
                        Some('`') => {
                            self.pos += 1;
                            buf.push('`');
                        }
                        Some('u') => {
                            self.pos += 1;
                            if self.src[self.pos..].starts_with('{') {
                                self.pos += 1;
                                let hex_start = self.pos;
                                while let Some(c) = self.src[self.pos..].chars().next() {
                                    if c == '}' {
                                        break;
                                    }
                                    self.pos += c.len_utf8();
                                }
                                let hex = &self.src[hex_start..self.pos];
                                let valid =
                                    !hex.is_empty() && hex.chars().all(|c| c.is_ascii_hexdigit());
                                let cp = valid
                                    .then(|| u32::from_str_radix(hex, 16).ok())
                                    .flatten()
                                    .and_then(char::from_u32);
                                match (cp, self.src[self.pos..].chars().next()) {
                                    (Some(c), Some('}')) => {
                                        self.pos += 1;
                                        buf.push(c);
                                    }
                                    _ => {
                                        if self.src[self.pos..].starts_with('}') {
                                            self.pos += 1;
                                        }
                                        self.errs.push(LexerError::InvalidEscape {
                                            span: self.span(esc_start, self.pos),
                                            found: 'u',
                                        });
                                    }
                                }
                            } else {
                                self.errs.push(LexerError::InvalidEscape {
                                    span: self.span(esc_start, self.pos),
                                    found: 'u',
                                });
                            }
                        }
                        Some(found) => {
                            self.pos += found.len_utf8();
                            self.errs.push(LexerError::InvalidEscape {
                                span: self.span(esc_start, self.pos),
                                found,
                            });
                            buf.push(found);
                        }
                        None => {
                            let span = self.span(start, self.pos);
                            self.errs.push(LexerError::UnterminatedString { span });
                            let id = self.interner.intern(&buf);
                            return (Token::String(id), span);
                        }
                    }
                }
                c => {
                    self.pos += c.len_utf8();
                    buf.push(c);
                }
            }
        }
    }

    fn lex_char_or_lifetime(&mut self, start: usize) -> (Token, Span) {
        if let Some(id) = self.try_lex_lifetime(start) {
            return id;
        }
        self.pos += 1;
        match self.src[self.pos..].chars().next() {
            None => {
                let span = self.span(start, self.pos);
                self.errs.push(LexerError::UnterminatedChar { span });
                (Token::Char('\0'), span)
            }
            Some('\'') => {
                self.pos += 1;
                let span = self.span(start, self.pos);
                self.errs.push(LexerError::EmptyChar { span });
                (Token::Char('\0'), span)
            }
            Some(_) => {
                let mut count = 0u32;
                let mut value = '\0';
                loop {
                    let ch = match self.src[self.pos..].chars().next() {
                        Some(c) => c,
                        None => {
                            let span = self.span(start, self.pos);
                            self.errs.push(LexerError::UnterminatedChar { span });
                            return (Token::Char(value), span);
                        }
                    };
                    match ch {
                        '\'' => {
                            self.pos += 1;
                            let span = self.span(start, self.pos);
                            if count == 0 {
                                self.errs.push(LexerError::EmptyChar { span });
                            } else if count > 1 {
                                self.errs.push(LexerError::CharTooLong { span });
                            }
                            return (Token::Char(value), span);
                        }
                        '\n' | '\r' => {
                            let span = self.span(start, self.pos);
                            self.errs.push(LexerError::UnterminatedChar { span });
                            return (Token::Char(value), span);
                        }
                        '\\' => {
                            let esc_start = self.pos;
                            self.pos += 1;
                            match self.src[self.pos..].chars().next() {
                                Some('n') => {
                                    self.pos += 1;
                                    count += 1;
                                    value = '\n';
                                }
                                Some('t') => {
                                    self.pos += 1;
                                    count += 1;
                                    value = '\t';
                                }
                                Some('r') => {
                                    self.pos += 1;
                                    count += 1;
                                    value = '\r';
                                }
                                Some('0') => {
                                    self.pos += 1;
                                    count += 1;
                                    value = '\0';
                                }
                                Some('\\') => {
                                    self.pos += 1;
                                    count += 1;
                                    value = '\\';
                                }
                                Some('\'') => {
                                    self.pos += 1;
                                    count += 1;
                                    value = '\'';
                                }
                                Some('"') => {
                                    self.pos += 1;
                                    count += 1;
                                    value = '"';
                                }
                                Some(found) => {
                                    self.pos += found.len_utf8();
                                    self.errs.push(LexerError::InvalidEscape {
                                        span: self.span(esc_start, self.pos),
                                        found,
                                    });
                                    count += 1;
                                    value = found;
                                }
                                None => {
                                    let span = self.span(start, self.pos);
                                    self.errs.push(LexerError::UnterminatedChar { span });
                                    return (Token::Char(value), span);
                                }
                            }
                        }
                        c => {
                            self.pos += c.len_utf8();
                            count += 1;
                            value = c;
                        }
                    }
                }
            }
        }
    }

    fn try_lex_lifetime(&mut self, start: usize) -> Option<(Token, Span)> {
        let rest = &self.src[start + 1..];
        let mut chars = rest.chars();
        let first = chars.next()?;
        if !(first.is_ascii_alphabetic() || first == '_') {
            return None;
        }
        let mut end = start + 1 + first.len_utf8();
        while let Some(c) = self.src[end..].chars().next() {
            if c.is_ascii_alphanumeric() || c == '_' {
                end += c.len_utf8();
            } else {
                break;
            }
        }
        if self.src[end..].starts_with('\'') {
            return None;
        }
        let name = &self.src[start + 1..end];
        let id = self.interner.intern(name);
        self.pos = end;
        Some((Token::Lifetime(id), self.span(start, end)))
    }

    fn lex_raw_ident(&mut self, start: usize) -> (Token, Span) {
        self.pos += 1;
        let content_start = self.pos;
        let src = self.src;
        let bytes = src.as_bytes();
        let len = bytes.len();
        let mut i = self.pos;
        while i < len {
            match bytes[i] {
                b'\\' => break,
                b'`' => {
                    let id = self.interner.intern(&src[content_start..i]);
                    self.pos = i + 1;
                    return (Token::RawIdent(id), self.span(start, self.pos));
                }
                b'\n' | b'\r' => {
                    self.pos = i;
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::UnterminatedString { span });
                    let id = self.interner.intern(&src[content_start..i]);
                    return (Token::RawIdent(id), span);
                }
                _ => i += 1,
            }
        }
        if i >= len {
            self.pos = len;
            let span = self.span(start, self.pos);
            self.errs.push(LexerError::UnterminatedString { span });
            let id = self.interner.intern(&src[content_start..len]);
            return (Token::RawIdent(id), span);
        }
        let mut buf = src[content_start..i].to_string();
        self.pos = i;
        loop {
            match self.src[self.pos..].chars().next() {
                None => {
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::UnterminatedString { span });
                    let id = self.interner.intern(&buf);
                    return (Token::RawIdent(id), span);
                }
                Some('`') => {
                    self.pos += 1;
                    let id = self.interner.intern(&buf);
                    return (Token::RawIdent(id), self.span(start, self.pos));
                }
                Some('\n') | Some('\r') => {
                    let span = self.span(start, self.pos);
                    self.errs.push(LexerError::UnterminatedString { span });
                    let id = self.interner.intern(&buf);
                    return (Token::RawIdent(id), span);
                }
                Some('\\') => {
                    let esc_start = self.pos;
                    self.pos += 1;
                    match self.src[self.pos..].chars().next() {
                        Some('`') => {
                            self.pos += 1;
                            buf.push('`');
                        }
                        Some('n') => {
                            self.pos += 1;
                            buf.push('\n');
                        }
                        Some('t') => {
                            self.pos += 1;
                            buf.push('\t');
                        }
                        Some('r') => {
                            self.pos += 1;
                            buf.push('\r');
                        }
                        Some('0') => {
                            self.pos += 1;
                            buf.push('\0');
                        }
                        Some('\\') => {
                            self.pos += 1;
                            buf.push('\\');
                        }
                        Some('\'') => {
                            self.pos += 1;
                            buf.push('\'');
                        }
                        Some(found) => {
                            self.pos += found.len_utf8();
                            self.errs.push(LexerError::InvalidEscape {
                                span: self.span(esc_start, self.pos),
                                found,
                            });
                            buf.push(found);
                        }
                        None => {
                            let span = self.span(start, self.pos);
                            self.errs.push(LexerError::UnterminatedString { span });
                            let id = self.interner.intern(&buf);
                            return (Token::RawIdent(id), span);
                        }
                    }
                }
                Some(c) => {
                    self.pos += c.len_utf8();
                    buf.push(c);
                }
            }
        }
    }

    fn lex_op(&mut self, start: usize) -> (Token, Span) {
        let b = self.src.as_bytes()[start];
        let n1 = self.peek_at(1);
        let n2 = self.peek_at(2);
        macro_rules! tok {
            ($t:expr, $len:expr) => {{
                self.pos = start + $len;
                return ($t, self.span(start, self.pos));
            }};
        }
        match b {
            b'=' => {
                if n1 == Some(b'=') {
                    tok!(Token::Eq, 2);
                }
                tok!(Token::Assign, 1);
            }
            b'!' => {
                if n1 == Some(b'=') {
                    tok!(Token::NotEq, 2);
                }
                tok!(Token::Bang, 1);
            }
            b'<' => {
                if n1 == Some(b'=') {
                    tok!(Token::LtEq, 2);
                }
                tok!(Token::Lt, 1);
            }
            b'>' => {
                if n1 == Some(b'=') {
                    tok!(Token::GtEq, 2);
                }
                tok!(Token::Gt, 1);
            }
            b'+' => {
                if n1 == Some(b'=') {
                    tok!(Token::PlusAssign, 2);
                }
                tok!(Token::Plus, 1);
            }
            b'-' => {
                if n1 == Some(b'>') {
                    tok!(Token::Arrow, 2);
                }
                if n1 == Some(b'=') {
                    tok!(Token::MinusAssign, 2);
                }
                tok!(Token::Minus, 1);
            }
            b'*' => {
                if n1 == Some(b'=') {
                    tok!(Token::StarAssign, 2);
                }
                tok!(Token::Star, 1);
            }
            b'/' => {
                if n1 == Some(b'=') {
                    tok!(Token::SlashAssign, 2);
                }
                tok!(Token::Slash, 1);
            }
            b'%' => {
                if n1 == Some(b'=') {
                    tok!(Token::PercentAssign, 2);
                }
                tok!(Token::Percent, 1);
            }
            b'^' => {
                if n1 == Some(b'=') {
                    tok!(Token::CaretAssign, 2);
                }
                tok!(Token::Caret, 1);
            }
            b'&' => {
                if n1 == Some(b'&') {
                    tok!(Token::AmpAmp, 2);
                }
                if n1 == Some(b'=') {
                    tok!(Token::AmpAssign, 2);
                }
                tok!(Token::Amp, 1);
            }
            b'|' => {
                if n1 == Some(b'|') {
                    tok!(Token::PipePipe, 2);
                }
                if n1 == Some(b'>') {
                    tok!(Token::PipeForward, 2);
                }
                if n1 == Some(b'=') {
                    tok!(Token::PipeAssign, 2);
                }
                tok!(Token::Pipe, 1);
            }
            b':' => {
                if n1 == Some(b':') {
                    tok!(Token::ColonColon, 2);
                }
                tok!(Token::Colon, 1);
            }
            b'.' => {
                if n1 == Some(b'.') {
                    if n2 == Some(b'=') {
                        tok!(Token::DotDotEq, 3);
                    }
                    if n2 == Some(b'<') {
                        tok!(Token::DotDotLt, 3);
                    }
                    tok!(Token::DotDot, 2);
                }
                tok!(Token::Dot, 1);
            }
            b'(' => tok!(Token::LParen, 1),
            b')' => tok!(Token::RParen, 1),
            b'[' => tok!(Token::LBracket, 1),
            b']' => tok!(Token::RBracket, 1),
            b'{' => tok!(Token::LBrace, 1),
            b'}' => tok!(Token::RBrace, 1),
            b',' => tok!(Token::Comma, 1),
            b';' => tok!(Token::Semi, 1),
            b'@' => tok!(Token::At, 1),
            b'?' => tok!(Token::Question, 1),
            _ => {
                let ch = self.src[start..].chars().next().unwrap_or('\u{FFFD}');
                let len = ch.len_utf8();
                self.errs.push(LexerError::UnexpectedChar {
                    span: self.span(start, start + len),
                    found: ch,
                });
                self.pos = start + len;
                self.next_token()
                    .unwrap_or((Token::Bang, self.span(start, start)))
            }
        }
    }
}

pub fn lex_lexed(
    fm: &FileManager,
    interner: &mut StringInterner,
    file: FileId,
) -> (Lexed, Vec<LexerError>) {
    Lexer::new(fm, interner, file).lex_all()
}

pub fn lex(
    fm: &FileManager,
    interner: &mut StringInterner,
    file: FileId,
) -> (Lexed, Vec<LexerError>) {
    lex_lexed(fm, interner, file)
}
