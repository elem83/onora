use crate::span::{FileId, Span, StringId};

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Token {
    Ident(StringId),    // [A-Za-z_][A-Za-z0-9_]*
    RawIdent(StringId), // `([^`\\\r\n]|\\.)*`
    Int(i64),           // [0-9][0-9_]*
    Float(f64),         // [0-9][0-9_]*\.[0-9][0-9_]*
    String(StringId),   // "([^"\\\r\n]|\\.)*"
    Char(char),         // '([^'\\\r\n]|\\.)'
    Bool(bool),         // true|false
    Fn,                 // fn\b
    Return,             // return\b
    Let,                // let\b
    Mut,                // mut\b
    If,                 // if\b
    Else,               // else\b
    Then,               // then\b
    Loop,               // loop\b
    For,                // for\b
    In,                 // in\b
    While,              // while\b
    Do,                 // do\b
    Break,              // break\b
    Continue,           // continue\b
    Struct,             // struct\b
    Enum,               // enum\b
    Use,                // use\b
    As,                 // as\b
    Extern,             // extern\b
    End,                // end\b
    SelfLower,          // self\b
    SelfUpper,          // Self\b
    Assign,             // =
    Eq,                 // ==
    Bang,               // !
    NotEq,              // !=
    Lt,                 // <
    Gt,                 // >
    LtEq,               // <=
    GtEq,               // >=
    Plus,               // \+
    Minus,              // -
    Star,               // \*
    Slash,              // /
    Percent,            // %
    Caret,              // \^
    Amp,                // &
    Pipe,               // \|
    AmpAmp,             // &&
    PipePipe,           // \|\|
    PipeForward,        // \|>
    PlusAssign,         // \+=
    MinusAssign,        // -=
    StarAssign,         // \*=
    SlashAssign,        // /=
    PercentAssign,      // %=
    AmpAssign,          // &=
    PipeAssign,         // \|=
    CaretAssign,        // \^=
    Arrow,              // ->
    Colon,              // :
    ColonColon,         // ::
    Comma,              // ,
    Semi,               // ;
    Dot,                // \.
    DotDot,             // \.\.
    DotDotEq,           // \.\.=
    DotDotLt,           // \.\.<
    LParen,             // \(
    RParen,             // \)
    LBracket,           // \[
    RBracket,           // \]
    LBrace,             // \{
    RBrace,             // \}
    At,                 // @
    Question,           // \?
    Lifetime(StringId), // '[A-Za-z_][A-Za-z0-9_]* (not followed by ')
}

// Flat kind tag for the parser fast path. Discriminants index the
// Pratt tables, so Eof MUST stay last.
#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
#[repr(u8)]
pub enum Kind {
    Ident,
    RawIdent,
    Int,
    Float,
    String,
    Char,
    True,
    False,
    Fn,
    Return,
    Let,
    Mut,
    If,
    Else,
    Then,
    Loop,
    For,
    In,
    While,
    Do,
    Break,
    Continue,
    Struct,
    Enum,
    Use,
    As,
    Extern,
    End,
    SelfLower,
    SelfUpper,
    Assign,
    Eq,
    Bang,
    NotEq,
    Lt,
    Gt,
    LtEq,
    GtEq,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Caret,
    Amp,
    Pipe,
    AmpAmp,
    PipePipe,
    PipeForward,
    PlusAssign,
    MinusAssign,
    StarAssign,
    SlashAssign,
    PercentAssign,
    AmpAssign,
    PipeAssign,
    CaretAssign,
    Arrow,
    Colon,
    ColonColon,
    Comma,
    Semi,
    Dot,
    DotDot,
    DotDotEq,
    DotDotLt,
    LParen,
    RParen,
    LBracket,
    RBracket,
    LBrace,
    RBrace,
    At,
    Question,
    Lifetime,
    Eof,
}

pub const N_KINDS: usize = Kind::Eof as usize + 1;
const _: () = assert!(N_KINDS <= 128, "Kind no longer fits in a u128 sync set");

impl Kind {
    #[inline(always)]
    pub const fn bit(self) -> u128 {
        1u128 << (self as u8)
    }
}

impl Token {
    #[inline]
    pub fn kind(&self) -> Kind {
        match self {
            Token::Ident(_) => Kind::Ident,
            Token::RawIdent(_) => Kind::RawIdent,
            Token::Int(_) => Kind::Int,
            Token::Float(_) => Kind::Float,
            Token::String(_) => Kind::String,
            Token::Char(_) => Kind::Char,
            Token::Bool(true) => Kind::True,
            Token::Bool(false) => Kind::False,
            Token::Fn => Kind::Fn,
            Token::Return => Kind::Return,
            Token::Let => Kind::Let,
            Token::Mut => Kind::Mut,
            Token::If => Kind::If,
            Token::Else => Kind::Else,
            Token::Then => Kind::Then,
            Token::Loop => Kind::Loop,
            Token::For => Kind::For,
            Token::In => Kind::In,
            Token::While => Kind::While,
            Token::Do => Kind::Do,
            Token::Break => Kind::Break,
            Token::Continue => Kind::Continue,
            Token::Struct => Kind::Struct,
            Token::Enum => Kind::Enum,
            Token::Use => Kind::Use,
            Token::As => Kind::As,
            Token::Extern => Kind::Extern,
            Token::End => Kind::End,
            Token::SelfLower => Kind::SelfLower,
            Token::SelfUpper => Kind::SelfUpper,
            Token::Assign => Kind::Assign,
            Token::Eq => Kind::Eq,
            Token::Bang => Kind::Bang,
            Token::NotEq => Kind::NotEq,
            Token::Lt => Kind::Lt,
            Token::Gt => Kind::Gt,
            Token::LtEq => Kind::LtEq,
            Token::GtEq => Kind::GtEq,
            Token::Plus => Kind::Plus,
            Token::Minus => Kind::Minus,
            Token::Star => Kind::Star,
            Token::Slash => Kind::Slash,
            Token::Percent => Kind::Percent,
            Token::Caret => Kind::Caret,
            Token::Amp => Kind::Amp,
            Token::Pipe => Kind::Pipe,
            Token::AmpAmp => Kind::AmpAmp,
            Token::PipePipe => Kind::PipePipe,
            Token::PipeForward => Kind::PipeForward,
            Token::PlusAssign => Kind::PlusAssign,
            Token::MinusAssign => Kind::MinusAssign,
            Token::StarAssign => Kind::StarAssign,
            Token::SlashAssign => Kind::SlashAssign,
            Token::PercentAssign => Kind::PercentAssign,
            Token::AmpAssign => Kind::AmpAssign,
            Token::PipeAssign => Kind::PipeAssign,
            Token::CaretAssign => Kind::CaretAssign,
            Token::Arrow => Kind::Arrow,
            Token::Colon => Kind::Colon,
            Token::ColonColon => Kind::ColonColon,
            Token::Comma => Kind::Comma,
            Token::Semi => Kind::Semi,
            Token::Dot => Kind::Dot,
            Token::DotDot => Kind::DotDot,
            Token::DotDotEq => Kind::DotDotEq,
            Token::DotDotLt => Kind::DotDotLt,
            Token::LParen => Kind::LParen,
            Token::RParen => Kind::RParen,
            Token::LBracket => Kind::LBracket,
            Token::RBracket => Kind::RBracket,
            Token::LBrace => Kind::LBrace,
            Token::RBrace => Kind::RBrace,
            Token::At => Kind::At,
            Token::Question => Kind::Question,
            Token::Lifetime(_) => Kind::Lifetime,
        }
    }

    #[inline]
    pub fn payload(&self) -> u64 {
        match self {
            Token::Ident(id) | Token::RawIdent(id) | Token::String(id) | Token::Lifetime(id) => {
                id.raw() as u64
            }
            Token::Int(v) => *v as u64,
            Token::Float(v) => v.to_bits(),
            Token::Char(c) => *c as u64,
            _ => 0,
        }
    }
}

// One byte on the hot path; payload lives in the Lexed side table.
#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub struct Tok {
    pub kind: Kind,
}

impl Tok {
    #[inline(always)]
    pub fn new(kind: Kind) -> Self {
        Self { kind }
    }
}

pub const N_SENTINEL: usize = 8;

// Sentinel-terminated token stream. Every k_at(n) with n < 8 is
// in-bounds, so the parser never checks lengths or Options.
pub struct Lexed {
    pub toks: Box<[Tok]>,
    pub spans: Box<[Span]>,
    pub nums: Box<[u64]>,
    pub nl: Box<[bool]>,
}

impl Lexed {
    pub fn new(
        mut toks: Vec<Token>,
        mut spans: Vec<Span>,
        mut nls: Vec<bool>,
        file: FileId,
        end: u32,
    ) -> Self {
        debug_assert_eq!(toks.len(), spans.len());
        debug_assert_eq!(toks.len(), nls.len());
        let n = toks.len();
        let mut kinds = Vec::with_capacity(n + N_SENTINEL);
        let mut nums = Vec::with_capacity(n + N_SENTINEL);
        let mut out_spans = Vec::with_capacity(n + N_SENTINEL);
        let mut out_nl = Vec::with_capacity(n + N_SENTINEL);
        for ((t, sp), nl) in toks.drain(..).zip(spans.drain(..)).zip(nls.drain(..)) {
            kinds.push(Tok::new(t.kind()));
            nums.push(t.payload());
            out_spans.push(sp);
            out_nl.push(nl);
        }
        let eof = Span::new(file, end, 0);
        for _ in 0..N_SENTINEL {
            kinds.push(Tok::new(Kind::Eof));
            nums.push(0);
            out_spans.push(eof);
            out_nl.push(false);
        }
        Self {
            toks: kinds.into_boxed_slice(),
            spans: out_spans.into_boxed_slice(),
            nums: nums.into_boxed_slice(),
            nl: out_nl.into_boxed_slice(),
        }
    }

    #[inline(always)]
    pub fn len(&self) -> usize {
        self.spans.len()
    }

    #[inline(always)]
    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    #[inline(always)]
    pub fn kind(&self, pos: usize) -> Kind {
        self.toks[pos].kind
    }

    #[inline(always)]
    pub fn span(&self, pos: usize) -> Span {
        self.spans[pos]
    }

    #[inline(always)]
    pub fn num(&self, pos: usize) -> u64 {
        self.nums[pos]
    }

    #[inline]
    pub fn ident(&self, pos: usize) -> StringId {
        StringId::from_raw(self.nums[pos] as u32)
    }

    #[inline]
    pub fn int(&self, pos: usize) -> i64 {
        self.nums[pos] as i64
    }

    #[inline]
    pub fn float(&self, pos: usize) -> f64 {
        f64::from_bits(self.nums[pos])
    }

    #[inline]
    pub fn char(&self, pos: usize) -> char {
        char::from_u32(self.nums[pos] as u32).unwrap_or('\u{FFFD}')
    }

    #[inline]
    pub fn string(&self, pos: usize) -> StringId {
        StringId::from_raw(self.nums[pos] as u32)
    }

    #[inline]
    pub fn lifetime(&self, pos: usize) -> StringId {
        StringId::from_raw(self.nums[pos] as u32)
    }
}
