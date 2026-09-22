use crate::span::{Span, StringId};
use std::hash::{Hash, Hasher};

pub use bumpalo::Bump as Arena;

#[derive(Clone, Copy, Debug)]
pub struct Ident {
    pub id: StringId,
    pub span: Span,
}

impl PartialEq for Ident {
    fn eq(&self, other: &Self) -> bool {
        self.id == other.id
    }
}

impl Eq for Ident {}

impl Hash for Ident {
    fn hash<H: Hasher>(&self, state: &mut H) {
        self.id.hash(state);
    }
}

#[derive(Clone, Copy, Debug)]
pub struct Lifetime {
    pub id: StringId,
    pub span: Span,
}

impl PartialEq for Lifetime {
    fn eq(&self, other: &Self) -> bool {
        self.id == other.id
    }
}

impl Eq for Lifetime {}

impl Hash for Lifetime {
    fn hash<H: Hasher>(&self, state: &mut H) {
        self.id.hash(state);
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub struct Path<'a> {
    pub segments: &'a [Ident],
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum TypeKind<'a> {
    Never,
    Ref {
        elem: &'a Type<'a>,
        mutable: bool,
    },
    Path {
        path: Path<'a>,
        args: &'a [Type<'a>],
    },
    Array {
        elem: &'a Type<'a>,
        len: Option<u64>,
    },
    Query(&'a QueryType<'a>),
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct QueryType<'a> {
    /// components that are captured (`Entity` is a component trust)
    pub components: &'a [Type<'a>],
    /// components that must be on the entity for this query to capture it, but aren't being captured (`with <ty>`)
    pub with: &'a [Path<'a>],
    /// components that must not be on the entity for this query to capture it (`without <ty>`)
    pub without: &'a [Path<'a>],
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Type<'a> {
    pub kind: TypeKind<'a>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Literal {
    Int(i64),
    Float(f64),
    String(StringId),
    Char(char),
    Bool(bool),
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub enum BinOp {
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Pow,
    BitAnd,
    BitOr,
    Eq,
    NotEq,
    Lt,
    Gt,
    LtEq,
    GtEq,
    And,
    Or,
    Pipe,
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub enum UnOp {
    Neg,
    Not,
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub enum AccessKind {
    Clean,
    Dirty,
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub enum RangeEnd {
    Exclusive,
    Inclusive,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum ExprKind<'a> {
    Lit(Literal),
    Var(Path<'a>),
    Binary {
        op: BinOp,
        lhs: &'a Expr<'a>,
        rhs: &'a Expr<'a>,
    },
    Assign {
        target: &'a Expr<'a>,
        value: &'a Expr<'a>,
    },
    AssignOp {
        op: BinOp,
        target: &'a Expr<'a>,
        value: &'a Expr<'a>,
    },
    Call {
        func: &'a Expr<'a>,
        args: &'a [Expr<'a>],
    },
    Access {
        base: &'a Expr<'a>,
        kind: AccessKind,
        field: Ident,
    },
    Unary {
        op: UnOp,
        expr: &'a Expr<'a>,
    },
    Cast {
        expr: &'a Expr<'a>,
        ty: &'a Type<'a>,
    },
    Try(&'a Expr<'a>),
    Index {
        base: &'a Expr<'a>,
        index: &'a Expr<'a>,
        kind: AccessKind,
    },
    TupleIndex {
        base: &'a Expr<'a>,
        index: u64,
        kind: AccessKind,
    },
    Array(&'a [Expr<'a>]),
    StructLit(&'a StructLit<'a>),
    Match {
        scrutinee: &'a Expr<'a>,
        arms: &'a [MatchArm<'a>],
    },
    If(&'a IfExpr<'a>),
    Block(&'a Block<'a>),
    While(&'a WhileExpr<'a>),
    For(&'a ForExpr<'a>),
    Range {
        lo: &'a Expr<'a>,
        hi: &'a Expr<'a>,
        end: RangeEnd,
    },
    Break {
        label: Option<Lifetime>,
        value: Option<&'a Expr<'a>>,
    },
    Continue {
        label: Option<Lifetime>,
    },
    Return(Option<&'a Expr<'a>>),
    Let(&'a LetExpr<'a>),
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Expr<'a> {
    pub span: Span,
    pub kind: ExprKind<'a>,
    pub attributes: &'a [Attribute<'a>],
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct IfExpr<'a> {
    pub cond: &'a Expr<'a>,
    pub then_branch: &'a Expr<'a>,
    pub else_branch: Option<&'a Expr<'a>>,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct WhileExpr<'a> {
    pub label: Option<Lifetime>,
    pub cond: &'a Expr<'a>,
    pub body: &'a Block<'a>,
    pub do_first: bool,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct ForExpr<'a> {
    pub label: Option<Lifetime>,
    pub var: Ident,
    pub iter: &'a Expr<'a>,
    pub body: &'a Block<'a>,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct LetExpr<'a> {
    pub mutable: bool,
    pub name: Ident,
    pub ty: Option<&'a Type<'a>>,
    pub value: &'a Expr<'a>,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct StructLit<'a> {
    pub path: Path<'a>,
    pub fields: &'a [FieldInit<'a>],
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct FieldInit<'a> {
    pub name: Ident,
    pub value: &'a Expr<'a>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum PatternKind<'a> {
    Wildcard,
    Lit(Literal),
    Neg(Literal),
    Range {
        lo: &'a Pattern<'a>,
        hi: &'a Pattern<'a>,
        end: RangeEnd,
    },
    Bind(Ident),
    Variant {
        path: Path<'a>,
        fields: &'a [FieldPat<'a>],
    },
    Or(&'a [Pattern<'a>]),
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct FieldPat<'a> {
    pub name: Ident,
    pub pattern: &'a Pattern<'a>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Pattern<'a> {
    pub kind: PatternKind<'a>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct MatchArm<'a> {
    pub pattern: &'a Pattern<'a>,
    pub guard: Option<&'a Expr<'a>>,
    pub body: &'a Expr<'a>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Block<'a> {
    pub exprs: &'a [Expr<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Attribute<'a> {
    pub name: Ident,
    pub args: &'a [Expr<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum ParamKind<'a> {
    Slf { mutable: bool },
    Named { name: Ident, ty: &'a Type<'a> },
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Param<'a> {
    pub kind: ParamKind<'a>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Field<'a> {
    pub name: Ident,
    pub ty: &'a Type<'a>,
    pub attributes: &'a [Attribute<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct TupleField<'a> {
    pub ty: &'a Type<'a>,
    pub attributes: &'a [Attribute<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Variant<'a> {
    pub name: Ident,
    pub fields: &'a [TupleField<'a>],
    pub attributes: &'a [Attribute<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct UseImport {
    pub name: Ident,
    pub alias: Option<Ident>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Function<'a> {
    pub name: Ident,
    pub generics: &'a [Ident],
    pub params: &'a [Param<'a>],
    pub ret: Option<&'a Type<'a>>,
    pub body: &'a Expr<'a>,
    pub attributes: &'a [Attribute<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Struct<'a> {
    pub name: Ident,
    pub generics: &'a [Ident],
    pub fields: &'a [Field<'a>],
    pub methods: &'a [Function<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Enum<'a> {
    pub name: Ident,
    pub generics: &'a [Ident],
    pub variants: &'a [Variant<'a>],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Extern<'a> {
    pub name: Ident,
    pub params: &'a [Type<'a>],
    pub ret: Option<&'a Type<'a>>,
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Use<'a> {
    pub source: StringId,
    pub imports: &'a [UseImport],
    pub span: Span,
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum ASTNodeKind<'a> {
    Function(Function<'a>),
    Enum(Enum<'a>),
    Struct(Struct<'a>),
    Extern(Extern<'a>),
    Use(Use<'a>),
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct ASTNode<'a> {
    pub span: Span,
    pub kind: ASTNodeKind<'a>,
    pub attributes: &'a [Attribute<'a>],
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Program<'a> {
    pub items: &'a [ASTNode<'a>],
    pub span: Span,
}
