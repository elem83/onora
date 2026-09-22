use crate::lexer::Kind;
use crate::msg::Error;
use crate::span::Span;

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
#[repr(u8)]
pub enum ErrorKind {
    Expected,
    ExpectedExpr,
    ExpectedType,
    ExpectedItem,
    ExpectedIdent,
    TooDeep,
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub struct ParseError {
    pub kind: ErrorKind,
    pub want: Kind,
    pub found: Kind,
    pub span: Span,
}

impl ParseError {
    #[inline]
    pub fn expected(want: Kind, found: Kind, span: Span) -> Self {
        Self {
            kind: ErrorKind::Expected,
            want,
            found,
            span,
        }
    }

    #[inline]
    pub fn expr(span: Span, found: Kind) -> Self {
        Self {
            kind: ErrorKind::ExpectedExpr,
            want: Kind::Eof,
            found,
            span,
        }
    }

    #[inline]
    pub fn ty(span: Span, found: Kind) -> Self {
        Self {
            kind: ErrorKind::ExpectedType,
            want: Kind::Eof,
            found,
            span,
        }
    }

    #[inline]
    pub fn item(span: Span, found: Kind) -> Self {
        Self {
            kind: ErrorKind::ExpectedItem,
            want: Kind::Eof,
            found,
            span,
        }
    }

    #[inline]
    pub fn ident(span: Span, found: Kind) -> Self {
        Self {
            kind: ErrorKind::ExpectedIdent,
            want: Kind::Eof,
            found,
            span,
        }
    }

    #[inline]
    pub fn deep(span: Span) -> Self {
        Self {
            kind: ErrorKind::TooDeep,
            want: Kind::Eof,
            found: Kind::Eof,
            span,
        }
    }

    pub fn code(self) -> &'static str {
        match self.kind {
            ErrorKind::Expected => "E2001",
            ErrorKind::ExpectedExpr => "E2002",
            ErrorKind::ExpectedType => "E2003",
            ErrorKind::ExpectedItem => "E2004",
            ErrorKind::ExpectedIdent => "E2006",
            ErrorKind::TooDeep => "E2005",
        }
    }

    pub fn message(self) -> String {
        match self.kind {
            ErrorKind::Expected => {
                let mut out = String::from("expected ");
                out.push_str(kind_name(self.want));
                out.push_str(", found ");
                out.push_str(kind_name(self.found));
                out
            }
            ErrorKind::ExpectedExpr => String::from("expected expression"),
            ErrorKind::ExpectedType => String::from("expected type"),
            ErrorKind::ExpectedItem => String::from("expected item"),
            ErrorKind::ExpectedIdent => String::from("expected identifier"),
            ErrorKind::TooDeep => String::from("parser recursion limit exceeded"),
        }
    }

    fn label(self) -> &'static str {
        match self.kind {
            ErrorKind::Expected => "expected here",
            ErrorKind::ExpectedExpr => "expected expression here",
            ErrorKind::ExpectedType => "expected type here",
            ErrorKind::ExpectedItem => "expected item here",
            ErrorKind::ExpectedIdent => "expected identifier here",
            ErrorKind::TooDeep => "nesting too deep here",
        }
    }

    pub fn into_error(self) -> Error {
        let mut b = Error::error(self.message())
            .code(self.code())
            .primary(self.span, self.label());
        if self.kind == ErrorKind::TooDeep {
            b = b.help("try reducing nesting depth");
        }
        b.build()
    }
}

pub fn kind_name(k: Kind) -> &'static str {
    match k {
        Kind::Ident => "identifier",
        Kind::RawIdent => "raw identifier",
        Kind::Int => "integer",
        Kind::Float => "float",
        Kind::String => "string",
        Kind::Char => "character",
        Kind::True => "`true`",
        Kind::False => "`false`",
        Kind::Fn => "`fn`",
        Kind::Return => "`return`",
        Kind::Let => "`let`",
        Kind::Mut => "`mut`",
        Kind::If => "`if`",
        Kind::Else => "`else`",
        Kind::Then => "`then`",
        Kind::Loop => "`loop`",
        Kind::For => "`for`",
        Kind::In => "`in`",
        Kind::While => "`while`",
        Kind::Do => "`do`",
        Kind::Break => "`break`",
        Kind::Continue => "`continue`",
        Kind::Struct => "`struct`",
        Kind::Enum => "`enum`",
        Kind::Use => "`use`",
        Kind::As => "`as`",
        Kind::Extern => "`extern`",
        Kind::End => "`end`",
        Kind::SelfLower => "`self`",
        Kind::SelfUpper => "`Self`",
        Kind::Query => "`query`",
        Kind::Assign => "`=`",
        Kind::Eq => "`==`",
        Kind::Bang => "`!`",
        Kind::NotEq => "`!=`",
        Kind::Lt => "`<`",
        Kind::Gt => "`>`",
        Kind::LtEq => "`<=`",
        Kind::GtEq => "`>=`",
        Kind::Plus => "`+`",
        Kind::Minus => "`-`",
        Kind::Star => "`*`",
        Kind::Slash => "`/`",
        Kind::Percent => "`%`",
        Kind::Caret => "`^`",
        Kind::Amp => "`&`",
        Kind::Pipe => "`|`",
        Kind::AmpAmp => "`&&`",
        Kind::PipePipe => "`||`",
        Kind::PipeForward => "`|>`",
        Kind::PlusAssign => "`+=`",
        Kind::MinusAssign => "`-=`",
        Kind::StarAssign => "`*=`",
        Kind::SlashAssign => "`/=`",
        Kind::PercentAssign => "`%=`",
        Kind::AmpAssign => "`&=`",
        Kind::PipeAssign => "`|=`",
        Kind::CaretAssign => "`^=`",
        Kind::Arrow => "`->`",
        Kind::Colon => "`:`",
        Kind::ColonColon => "`::`",
        Kind::Comma => "`,`",
        Kind::Semi => "`;`",
        Kind::Dot => "`.`",
        Kind::DotDot => "`..`",
        Kind::DotDotEq => "`..=`",
        Kind::DotDotLt => "`..<`",
        Kind::LParen => "`(`",
        Kind::RParen => "`)`",
        Kind::LBracket => "`[`",
        Kind::RBracket => "`]`",
        Kind::LBrace => "`{`",
        Kind::RBrace => "`}`",
        Kind::Hashtag => "`#`",
        Kind::Question => "`?`",
        Kind::Lifetime => "lifetime",
        Kind::Eof => "end of file",
    }
}
