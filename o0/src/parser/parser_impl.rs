use super::error::ParseError;
use crate::ast::*;
use crate::lexer::{Kind, Lexed, N_KINDS};
use crate::span::{FileId, Span, StringId};

const MAX_DEPTH: u32 = 200;
const MAX_ERRORS: usize = 32;

// lower number binds looser. 0 = not a binary operator.
static PREC: [u8; N_KINDS] = {
    let mut p = [0u8; N_KINDS];
    p[Kind::PipePipe as usize] = 1;
    p[Kind::AmpAmp as usize] = 2;
    p[Kind::Pipe as usize] = 3;
    p[Kind::PipeForward as usize] = 3;
    p[Kind::Amp as usize] = 5;
    p[Kind::Eq as usize] = 6;
    p[Kind::NotEq as usize] = 6;
    p[Kind::Lt as usize] = 7;
    p[Kind::Gt as usize] = 7;
    p[Kind::LtEq as usize] = 7;
    p[Kind::GtEq as usize] = 7;
    p[Kind::Plus as usize] = 8;
    p[Kind::Minus as usize] = 8;
    p[Kind::Star as usize] = 9;
    p[Kind::Slash as usize] = 9;
    p[Kind::Percent as usize] = 9;
    p[Kind::Caret as usize] = 10;
    p
};

static BINOP: [BinOp; N_KINDS] = {
    let mut b = [BinOp::Add; N_KINDS];
    b[Kind::PipePipe as usize] = BinOp::Or;
    b[Kind::AmpAmp as usize] = BinOp::And;
    b[Kind::Pipe as usize] = BinOp::Pipe;
    b[Kind::PipeForward as usize] = BinOp::Pipe;
    b[Kind::Amp as usize] = BinOp::BitAnd;
    b[Kind::Eq as usize] = BinOp::Eq;
    b[Kind::NotEq as usize] = BinOp::NotEq;
    b[Kind::Lt as usize] = BinOp::Lt;
    b[Kind::Gt as usize] = BinOp::Gt;
    b[Kind::LtEq as usize] = BinOp::LtEq;
    b[Kind::GtEq as usize] = BinOp::GtEq;
    b[Kind::Plus as usize] = BinOp::Add;
    b[Kind::Minus as usize] = BinOp::Sub;
    b[Kind::Star as usize] = BinOp::Mul;
    b[Kind::Slash as usize] = BinOp::Div;
    b[Kind::Percent as usize] = BinOp::Mod;
    b[Kind::Caret as usize] = BinOp::Pow;
    b
};

static RASSOC: [bool; N_KINDS] = {
    let mut r = [false; N_KINDS];
    r[Kind::Caret as usize] = true;
    r
};

const ITEM_SYNC: u128 = Kind::Fn.bit()
    | Kind::Struct.bit()
    | Kind::Enum.bit()
    | Kind::Extern.bit()
    | Kind::Use.bit()
    | Kind::Hashtag.bit()
    | Kind::Eof.bit();

const EXPR_SYNC: u128 = Kind::Semi.bit()
    | Kind::Comma.bit()
    | Kind::RParen.bit()
    | Kind::RBracket.bit()
    | Kind::RBrace.bit()
    | Kind::Else.bit()
    | Kind::Then.bit()
    | Kind::End.bit()
    | Kind::Eof.bit();

pub struct Scratch<'a> {
    exprs: Vec<Expr<'a>>,
    attrs: Vec<Attribute<'a>>,
    params: Vec<Param<'a>>,
    fields: Vec<Field<'a>>,
    tuple_fields: Vec<TupleField<'a>>,
    field_inits: Vec<FieldInit<'a>>,
    variants: Vec<Variant<'a>>,
    types: Vec<Type<'a>>,
    query_with_paths: Vec<Path<'a>>,
    query_without_paths: Vec<Path<'a>>,
    idents: Vec<Ident>,
    imports: Vec<UseImport>,
    items: Vec<ASTNode<'a>>,
    fns: Vec<Function<'a>>,
}

impl<'a> Scratch<'a> {
    fn new() -> Self {
        Self {
            exprs: Vec::new(),
            attrs: Vec::new(),
            params: Vec::new(),
            fields: Vec::new(),
            tuple_fields: Vec::new(),
            field_inits: Vec::new(),
            variants: Vec::new(),
            types: Vec::new(),
            query_with_paths: Vec::new(),
            query_without_paths: Vec::new(),
            idents: Vec::new(),
            imports: Vec::new(),
            items: Vec::new(),
            fns: Vec::new(),
        }
    }
}

pub struct Parser<'a> {
    lexed: &'a Lexed,
    pos: usize,
    file: FileId,
    bump: &'a Arena,
    scratch: Scratch<'a>,
    errs: Vec<ParseError>,
    depth: u32,
}

impl<'a> Parser<'a> {
    pub fn new(lexed: &'a Lexed, file: FileId, bump: &'a Arena) -> Self {
        Self {
            lexed,
            pos: 0,
            file,
            bump,
            scratch: Scratch::new(),
            errs: Vec::new(),
            depth: 0,
        }
    }

    pub fn into_errs(self) -> Vec<ParseError> {
        self.errs
    }

    #[inline]
    fn err(&mut self, e: ParseError) {
        if self.errs.len() < MAX_ERRORS {
            self.errs.push(e);
        }
    }

    #[inline(always)]
    fn k(&self) -> Kind {
        self.lexed.toks[self.pos].kind
    }

    #[inline(always)]
    fn k_at(&self, n: usize) -> Kind {
        self.lexed.toks[self.pos + n].kind
    }

    #[inline(always)]
    fn span_at(&self, n: usize) -> Span {
        self.lexed.spans[self.pos + n]
    }

    #[inline(always)]
    fn bump(&mut self) {
        self.pos += (self.k() != Kind::Eof) as usize;
    }

    #[inline(always)]
    fn eat(&mut self, k: Kind) -> bool {
        if self.k() == k {
            self.pos += 1;
            true
        } else {
            false
        }
    }

    #[inline]
    fn expect(&mut self, k: Kind) -> Span {
        let sp = self.lexed.spans[self.pos];
        if self.eat(k) { sp } else { self.expected(k) }
    }

    #[cold]
    #[inline(never)]
    fn expected(&mut self, k: Kind) -> Span {
        let sp = self.lexed.spans[self.pos];
        self.err(ParseError::expected(k, self.k(), sp));
        sp
    }

    #[cold]
    #[inline(never)]
    fn fail_expr(&mut self, e: ParseError) -> Expr<'a> {
        let sp = e.span;
        self.err(e);
        self.dummy(sp)
    }

    #[cold]
    #[inline(never)]
    fn fail_type(&mut self, e: ParseError) -> Type<'a> {
        let sp = e.span;
        self.err(e);
        Type {
            kind: TypeKind::Path {
                path: Path { segments: &[] },
                args: &[],
            },
            span: sp,
        }
    }

    fn dummy(&self, span: Span) -> Expr<'a> {
        Expr {
            span,
            kind: ExprKind::Var(Path { segments: &[] }),
            attributes: &[],
        }
    }

    fn span_since(&self, mark: usize) -> Span {
        if self.pos > mark {
            self.lexed.spans[mark].merge(self.lexed.spans[self.pos - 1])
        } else {
            let s = self.lexed.spans[self.pos];
            Span::new(self.file, s.start, 0)
        }
    }

    fn recover(&mut self, set: u128) {
        while (set >> (self.k() as u8)) & 1 == 0 {
            self.bump();
        }
    }

    #[inline(always)]
    fn alloc<T>(&self, v: T) -> &'a mut T {
        self.bump.alloc(v)
    }

    fn drain_exprs(&mut self, mark: usize) -> &'a [Expr<'a>] {
        let out = self.bump.alloc_slice_copy(&self.scratch.exprs[mark..]);
        self.scratch.exprs.truncate(mark);
        out
    }

    fn drain_attrs(&mut self, mark: usize) -> &'a [Attribute<'a>] {
        let out = self.bump.alloc_slice_copy(&self.scratch.attrs[mark..]);
        self.scratch.attrs.truncate(mark);
        out
    }

    fn drain_params(&mut self, mark: usize) -> &'a [Param<'a>] {
        let out = self.bump.alloc_slice_copy(&self.scratch.params[mark..]);
        self.scratch.params.truncate(mark);
        out
    }

    fn drain_fields(&mut self, mark: usize) -> &'a [Field<'a>] {
        let out = self.bump.alloc_slice_copy(&self.scratch.fields[mark..]);
        self.scratch.fields.truncate(mark);
        out
    }

    fn drain_field_inits(&mut self, mark: usize) -> &'a [FieldInit<'a>] {
        let out = self
            .bump
            .alloc_slice_copy(&self.scratch.field_inits[mark..]);
        self.scratch.field_inits.truncate(mark);
        out
    }

    fn drain_tuple_fields(&mut self, mark: usize) -> &'a [TupleField<'a>] {
        let out = self
            .bump
            .alloc_slice_copy(&self.scratch.tuple_fields[mark..]);
        self.scratch.tuple_fields.truncate(mark);
        out
    }

    fn drain_variants(&mut self, mark: usize) -> &'a [Variant<'a>] {
        let out = self.bump.alloc_slice_copy(&self.scratch.variants[mark..]);
        self.scratch.variants.truncate(mark);
        out
    }

    fn drain_types(&mut self, mark: usize) -> &'a [Type<'a>] {
        let out = self.bump.alloc_slice_copy(&self.scratch.types[mark..]);
        self.scratch.types.truncate(mark);
        out
    }

    fn drain_query_with_paths(&mut self, mark: usize) -> &'a [Path<'a>] {
        let out = self
            .bump
            .alloc_slice_copy(&self.scratch.query_with_paths[mark..]);
        self.scratch.query_with_paths.truncate(mark);
        out
    }

    fn drain_query_without_paths(&mut self, mark: usize) -> &'a [Path<'a>] {
        let out = self
            .bump
            .alloc_slice_copy(&self.scratch.query_without_paths[mark..]);
        self.scratch.query_without_paths.truncate(mark);
        out
    }

    fn drain_idents(&mut self, mark: usize) -> &'a [Ident] {
        let out = self.bump.alloc_slice_copy(&self.scratch.idents[mark..]);
        self.scratch.idents.truncate(mark);
        out
    }

    fn drain_imports(&mut self, mark: usize) -> &'a [UseImport] {
        let out = self.bump.alloc_slice_copy(&self.scratch.imports[mark..]);
        self.scratch.imports.truncate(mark);
        out
    }

    pub fn parse_program(&mut self) -> Program<'a> {
        let mark = self.pos;
        let smark = self.scratch.items.len();
        loop {
            while self.eat(Kind::Semi) {}
            let k = self.k();
            if k == Kind::Eof {
                break;
            }
            if k == Kind::End {
                let sp = self.span_at(0);
                self.err(ParseError::item(sp, k));
                self.bump();
                continue;
            }
            let attrs = self.attributes();
            if self.k() == Kind::Eof {
                if self.pos == mark {
                    break;
                }
                let sp = self.span_at(0);
                self.err(ParseError::item(sp, Kind::Eof));
                break;
            }
            let p0 = self.pos;
            let item = self.item(attrs);
            self.scratch.items.push(item);
            if self.pos == p0 {
                self.bump();
            }
        }
        let items = self.bump.alloc_slice_copy(&self.scratch.items[smark..]);
        self.scratch.items.truncate(smark);
        Program {
            items,
            span: self.span_since(mark),
        }
    }

    fn item(&mut self, attrs: &'a [Attribute<'a>]) -> ASTNode<'a> {
        let mark = self.pos;
        let k = self.k();
        let kind = match k {
            Kind::Fn => ASTNodeKind::Function(self.function(attrs)),
            Kind::Struct => ASTNodeKind::Struct(self.struct_def(attrs)),
            Kind::Enum => ASTNodeKind::Enum(self.enum_def(attrs)),
            Kind::Extern => ASTNodeKind::Extern(self.extern_def()),
            Kind::Use => ASTNodeKind::Use(self.use_def()),
            _ => {
                let sp = self.span_at(0);
                self.err(ParseError::item(sp, k));
                self.recover(ITEM_SYNC);
                ASTNodeKind::Extern(Extern {
                    name: Ident {
                        id: StringId::empty(),
                        span: sp,
                    },
                    params: &[],
                    ret: None,
                    span: sp,
                })
            }
        };
        ASTNode {
            span: self.span_since(mark),
            kind,
            attributes: attrs,
        }
    }

    fn attributes(&mut self) -> &'a [Attribute<'a>] {
        let mark = self.scratch.attrs.len();
        while self.eat(Kind::Hashtag) {
            self.expect(Kind::LBracket);
            let amark = self.pos - 1;
            let name = self.parse_ident_or_dummy();
            let args = if self.eat(Kind::LParen) {
                self.expr_list(Kind::RParen)
            } else {
                &[]
            };
            let attr = Attribute {
                name,
                args,
                span: self.span_since(amark),
            };
            self.scratch.attrs.push(attr);
            self.expect(Kind::RBracket);
        }
        self.drain_attrs(mark)
    }

    fn parse_ident_or_dummy(&mut self) -> Ident {
        let k = self.k();
        match k {
            Kind::Ident | Kind::RawIdent => {
                let id = Ident {
                    id: self.lexed.ident(self.pos),
                    span: self.span_at(0),
                };
                self.pos += 1;
                id
            }
            _ => {
                let sp = self.span_at(0);
                self.err(ParseError::ident(sp, k));
                Ident {
                    id: StringId::empty(),
                    span: Span::new(self.file, sp.start, 0),
                }
            }
        }
    }

    fn path_segment(&mut self) -> Ident {
        let k = self.k();
        match k {
            Kind::Ident | Kind::RawIdent => {
                let id = Ident {
                    id: self.lexed.ident(self.pos),
                    span: self.span_at(0),
                };
                self.pos += 1;
                id
            }
            Kind::SelfLower | Kind::SelfUpper => {
                let id = Ident {
                    id: StringId::empty(),
                    span: self.span_at(0),
                };
                self.pos += 1;
                id
            }
            _ => {
                let sp = self.span_at(0);
                self.err(ParseError::ident(sp, k));
                Ident {
                    id: StringId::empty(),
                    span: Span::new(self.file, sp.start, 0),
                }
            }
        }
    }

    fn parse_path(&mut self) -> Path<'a> {
        let mark = self.scratch.idents.len();
        let seg = self.path_segment();
        self.scratch.idents.push(seg);
        while self.eat(Kind::ColonColon) {
            let seg = self.path_segment();
            self.scratch.idents.push(seg);
        }
        Path {
            segments: self.drain_idents(mark),
        }
    }

    fn opt_generics(&mut self) -> &'a [Ident] {
        if !self.eat(Kind::LBracket) {
            return &[];
        }
        let mark = self.scratch.idents.len();
        loop {
            if self.eat(Kind::RBracket) {
                break;
            }
            let id = self.parse_ident_or_dummy();
            self.scratch.idents.push(id);
            if !self.eat(Kind::Comma) {
                self.expect(Kind::RBracket);
                break;
            }
        }
        self.drain_idents(mark)
    }

    fn function(&mut self, attrs: &'a [Attribute<'a>]) -> Function<'a> {
        let mark = self.pos;
        self.expect(Kind::Fn);
        let name = self.parse_ident_or_dummy();
        let generics = self.opt_generics();
        let params = self.params();
        let ret = if self.eat(Kind::Arrow) {
            let ty = self.parse_type();
            Some(&*self.alloc(ty) as &Type<'a>)
        } else {
            None
        };
        let body = self.block_expr();
        Function {
            name,
            generics,
            params,
            ret,
            body: &*self.alloc(body) as &Expr<'a>,
            attributes: attrs,
            span: self.span_since(mark),
        }
    }

    fn params(&mut self) -> &'a [Param<'a>] {
        self.expect(Kind::LParen);
        let mark = self.scratch.params.len();
        loop {
            if self.eat(Kind::RParen) {
                break;
            }
            let pmark = self.pos;
            let kind = if self.k() == Kind::SelfLower {
                self.pos += 1;
                ParamKind::Slf { mutable: false }
            } else if self.k() == Kind::Mut && self.k_at(1) == Kind::SelfLower {
                self.pos += 2;
                ParamKind::Slf { mutable: true }
            } else {
                let name = self.parse_ident_or_dummy();
                self.expect(Kind::Colon);
                let ty = self.parse_type();
                ParamKind::Named {
                    name,
                    ty: &*self.alloc(ty) as &Type<'a>,
                }
            };
            self.scratch.params.push(Param {
                kind,
                span: self.span_since(pmark),
            });
            if !self.eat(Kind::Comma) {
                self.expect(Kind::RParen);
                break;
            }
        }
        self.drain_params(mark)
    }

    fn struct_def(&mut self, attrs: &'a [Attribute<'a>]) -> Struct<'a> {
        let _ = attrs;
        let mark = self.pos;
        self.expect(Kind::Struct);
        let name = self.parse_ident_or_dummy();
        let generics = self.opt_generics();
        self.expect(Kind::LBrace);
        let fmark = self.scratch.fields.len();
        let mmark = self.scratch.fns.len();
        loop {
            let k = self.k();
            if k == Kind::RBrace {
                self.pos += 1;
                break;
            }
            if k == Kind::Eof {
                self.expect(Kind::RBrace);
                break;
            }
            if k == Kind::Comma || k == Kind::Semi {
                self.pos += 1;
                continue;
            }
            let p0 = self.pos;
            let fattrs = self.attributes();
            if self.k() == Kind::Fn {
                let f = self.function(fattrs);
                self.scratch.fns.push(f);
            } else {
                let fmark0 = self.pos;
                let fname = self.parse_ident_or_dummy();
                self.expect(Kind::Colon);
                let ty = self.parse_type();
                self.scratch.fields.push(Field {
                    name: fname,
                    ty: &*self.alloc(ty) as &Type<'a>,
                    attributes: fattrs,
                    span: self.span_since(fmark0),
                });
                if !(self.eat(Kind::Comma) || matches!(self.k(), Kind::RBrace | Kind::Eof)) {
                    self.expected(Kind::Comma);
                }
            }
            if self.pos == p0 {
                self.bump();
            }
        }
        let fields = self.drain_fields(fmark);
        let methods = self.bump.alloc_slice_copy(&self.scratch.fns[mmark..]);
        self.scratch.fns.truncate(mmark);
        Struct {
            name,
            generics,
            fields,
            methods,
            span: self.span_since(mark),
        }
    }

    fn enum_def(&mut self, attrs: &'a [Attribute<'a>]) -> Enum<'a> {
        let _ = attrs;
        let mark = self.pos;
        self.expect(Kind::Enum);
        let name = self.parse_ident_or_dummy();
        let generics = self.opt_generics();
        let vmark = self.scratch.variants.len();
        self.expect(Kind::LBrace);
        loop {
            let k = self.k();
            match k {
                Kind::RBrace => {
                    self.pos += 1;
                    break;
                }
                Kind::Eof => {
                    self.expect(Kind::End);
                    break;
                }
                Kind::Comma => {
                    self.pos += 1;
                    continue;
                }
                _ => {}
            }

            let p0 = self.pos;
            let vattrs = self.attributes();
            if self.k() == Kind::RBrace || self.k() == Kind::Eof {
                continue;
            }
            let vmark0 = self.pos;
            let vname = self.parse_ident_or_dummy();
            let fields = if self.eat(Kind::LParen) {
                let fmark = self.scratch.fields.len();
                loop {
                    if self.eat(Kind::RParen) {
                        break;
                    }
                    let fmark0 = self.pos;
                    let ty = self.parse_type();
                    self.scratch.tuple_fields.push(TupleField {
                        ty: &*self.alloc(ty) as &Type<'a>,
                        attributes: &[],
                        span: self.span_since(fmark0),
                    });
                    if !self.eat(Kind::Comma) {
                        self.expect(Kind::RParen);
                        break;
                    }
                }
                self.drain_tuple_fields(fmark)
            } else {
                &[]
            };
            self.scratch.variants.push(Variant {
                name: vname,
                fields,
                attributes: vattrs,
                span: self.span_since(vmark0),
            });
            if !(self.eat(Kind::Comma) || matches!(self.k(), Kind::RBrace | Kind::Eof)) {
                self.expected(Kind::Comma);
            }
            if self.pos == p0 {
                self.bump();
            }
        }
        let variants = self.drain_variants(vmark);
        Enum {
            name,
            generics,
            variants,
            span: self.span_since(mark),
        }
    }

    fn extern_def(&mut self) -> Extern<'a> {
        let mark = self.pos;
        self.expect(Kind::Extern);
        let name = self.parse_ident_or_dummy();
        self.expect(Kind::LParen);
        let tmark = self.scratch.types.len();
        loop {
            if self.eat(Kind::RParen) {
                break;
            }
            let ty = self.parse_type();
            self.scratch.types.push(ty);
            if !self.eat(Kind::Comma) {
                self.expect(Kind::RParen);
                break;
            }
        }
        let params = self.drain_types(tmark);
        let ret = if self.eat(Kind::Arrow) {
            let ty = self.parse_type();
            Some(&*self.alloc(ty) as &Type<'a>)
        } else {
            None
        };
        Extern {
            name,
            params,
            ret,
            span: self.span_since(mark),
        }
    }

    fn use_def(&mut self) -> Use<'a> {
        let mark = self.pos;
        self.expect(Kind::Use);
        let source = if self.k() == Kind::String {
            let id = self.lexed.string(self.pos);
            self.pos += 1;
            id
        } else {
            let sp = self.span_at(0);
            self.err(ParseError::expected(Kind::String, self.k(), sp));
            StringId::empty()
        };
        let imports = if self.eat(Kind::LParen) {
            let imark = self.scratch.imports.len();
            loop {
                if self.eat(Kind::RParen) {
                    break;
                }
                let nmark = self.pos;
                let name = self.parse_ident_or_dummy();
                let alias = if self.eat(Kind::As) {
                    Some(self.parse_ident_or_dummy())
                } else {
                    None
                };
                self.scratch.imports.push(UseImport {
                    name,
                    alias,
                    span: self.span_since(nmark),
                });
                if !self.eat(Kind::Comma) {
                    self.expect(Kind::RParen);
                    break;
                }
            }
            self.drain_imports(imark)
        } else {
            &[]
        };
        Use {
            source,
            imports,
            span: self.span_since(mark),
        }
    }

    fn parse_type(&mut self) -> Type<'a> {
        if self.depth >= MAX_DEPTH {
            let sp = self.span_at(0);
            return self.fail_type(ParseError::deep(sp));
        }
        self.depth += 1;
        let t = self.parse_type_inner();
        self.depth -= 1;
        t
    }

    fn parse_type_inner(&mut self) -> Type<'a> {
        let mark = self.pos;
        let k = self.k();
        let kind = match k {
            Kind::Bang => {
                self.pos += 1;
                TypeKind::Never
            }
            Kind::LBracket => {
                self.pos += 1;
                let elem = self.parse_type();
                let len = if self.eat(Kind::Semi) {
                    if self.k() == Kind::Int {
                        let v = self.lexed.int(self.pos) as u64;
                        self.pos += 1;
                        Some(v)
                    } else {
                        let sp = self.span_at(0);
                        self.err(ParseError::expected(Kind::Int, self.k(), sp));
                        Some(0)
                    }
                } else {
                    None
                };
                self.expect(Kind::RBracket);
                TypeKind::Array {
                    elem: self.alloc(elem),
                    len,
                }
            }
            Kind::Amp => {
                self.pos += 1;
                let mutable = self.eat(Kind::Mut);
                let elem = self.parse_type_inner();
                TypeKind::Ref {
                    elem: self.alloc(elem),
                    mutable,
                }
            }
            Kind::Query => {
                self.pos += 1;
                self.expect(Kind::LParen);

                let tmark = self.scratch.types.len();
                let wmark = self.scratch.query_with_paths.len();
                let womark = self.scratch.query_without_paths.len();
                loop {
                    if self.eat(Kind::RParen) {
                        break;
                    } else if self.eat(Kind::Eof) {
                        self.expect(Kind::RParen);
                        break;
                    }

                    match self.k() {
                        Kind::Plus => {
                            self.pos += 1;
                            let p = self.parse_path_or_dummy_type();
                            self.scratch.query_with_paths.push(p);
                        }
                        Kind::Minus => {
                            self.pos += 1;
                            let p = self.parse_path_or_dummy_type();
                            self.scratch.query_without_paths.push(p);
                        }
                        _ => {
                            let t = self.parse_type();
                            self.scratch.types.push(t);
                        }
                    }

                    if !(self.eat(Kind::Comma) || matches!(self.k(), Kind::RParen | Kind::Eof)) {
                        self.expect(Kind::Comma);
                    }
                }

                let qty = QueryType {
                    components: self.drain_types(tmark),
                    with: self.drain_query_with_paths(wmark),
                    without: self.drain_query_without_paths(womark),
                };
                TypeKind::Query(self.alloc(qty))
            }
            _ => {
                let path = self.parse_path_or_dummy_type();
                let args = if self.eat(Kind::LBracket) {
                    let tmark = self.scratch.types.len();
                    loop {
                        if self.eat(Kind::RBracket) {
                            break;
                        }
                        let ty = self.parse_type();
                        self.scratch.types.push(ty);
                        if !self.eat(Kind::Comma) {
                            self.expect(Kind::RBracket);
                            break;
                        }
                    }
                    self.drain_types(tmark)
                } else {
                    &[]
                };
                TypeKind::Path { path, args }
            }
        };
        Type {
            kind,
            span: self.span_since(mark),
        }
    }

    fn parse_path_or_dummy_type(&mut self) -> Path<'a> {
        match self.k() {
            Kind::Ident | Kind::RawIdent | Kind::SelfLower | Kind::SelfUpper => self.parse_path(),
            k => {
                let sp = self.span_at(0);
                self.err(ParseError::ty(sp, k));
                Path { segments: &[] }
            }
        }
    }

    fn expr(&mut self) -> Expr<'a> {
        if self.depth >= MAX_DEPTH {
            let sp = self.span_at(0);
            return self.fail_expr(ParseError::deep(sp));
        }
        self.depth += 1;
        let e = self.expr_inner();
        self.depth -= 1;
        e
    }

    fn expr_inner(&mut self) -> Expr<'a> {
        let attrs = self.attributes();
        let k = self.k();
        let e = match k {
            Kind::Let => self.let_expr(),
            Kind::Return => self.return_expr(),
            Kind::Break => self.break_expr(),
            Kind::Continue => self.continue_expr(),
            _ => self.parse_assign(),
        };
        if attrs.is_empty() {
            e
        } else {
            Expr {
                span: e.span,
                kind: e.kind,
                attributes: attrs,
            }
        }
    }

    fn parse_assign(&mut self) -> Expr<'a> {
        let mark = self.pos;
        let lhs = self.expr_prec(1);
        let k = self.k();
        let op = match k {
            Kind::Assign => {
                self.pos += 1;
                let rhs = self.parse_assign();
                return Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Assign {
                        target: &*self.alloc(lhs) as &Expr<'a>,
                        value: &*self.alloc(rhs) as &Expr<'a>,
                    },
                    attributes: &[],
                };
            }
            Kind::PlusAssign => BinOp::Add,
            Kind::MinusAssign => BinOp::Sub,
            Kind::StarAssign => BinOp::Mul,
            Kind::SlashAssign => BinOp::Div,
            Kind::PercentAssign => BinOp::Mod,
            Kind::AmpAssign => BinOp::BitAnd,
            Kind::PipeAssign => BinOp::Pipe,
            Kind::CaretAssign => BinOp::Pow,
            _ => {
                if k == Kind::DotDot || k == Kind::DotDotEq || k == Kind::DotDotLt {
                    self.pos += 1;
                    let rhs = self.expr_prec(1);
                    let end = if k == Kind::DotDotEq {
                        RangeEnd::Inclusive
                    } else {
                        RangeEnd::Exclusive
                    };
                    return Expr {
                        span: self.span_since(mark),
                        kind: ExprKind::Range {
                            lo: &*self.alloc(lhs) as &Expr<'a>,
                            hi: &*self.alloc(rhs) as &Expr<'a>,
                            end,
                        },
                        attributes: &[],
                    };
                }
                return lhs;
            }
        };
        self.pos += 1;
        let rhs = self.parse_assign();
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::AssignOp {
                op,
                target: &*self.alloc(lhs) as &Expr<'a>,
                value: &*self.alloc(rhs) as &Expr<'a>,
            },
            attributes: &[],
        }
    }

    fn expr_prec(&mut self, min_prec: u8) -> Expr<'a> {
        if self.depth >= MAX_DEPTH {
            let sp = self.span_at(0);
            return self.fail_expr(ParseError::deep(sp));
        }
        self.depth += 1;
        let e = self.expr_prec_inner(min_prec);
        self.depth -= 1;
        e
    }

    fn expr_prec_inner(&mut self, min_prec: u8) -> Expr<'a> {
        let start = self.pos;
        let mut lhs = self.unary();
        loop {
            let k = self.k();
            let p = PREC[k as usize];
            if p < min_prec {
                return lhs;
            }
            let op = BINOP[k as usize];
            self.pos += 1;
            let next = if RASSOC[k as usize] { p } else { p + 1 };
            let rhs = self.expr_prec(next);
            lhs = Expr {
                span: self.span_since(start),
                kind: ExprKind::Binary {
                    op,
                    lhs: &*self.alloc(lhs) as &Expr<'a>,
                    rhs: &*self.alloc(rhs) as &Expr<'a>,
                },
                attributes: &[],
            };
        }
    }

    fn unary(&mut self) -> Expr<'a> {
        let mark = self.pos;
        let k = self.k();
        match k {
            Kind::Minus => {
                self.pos += 1;
                let e = self.unary();
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Unary {
                        op: UnOp::Neg,
                        expr: &*self.alloc(e) as &Expr<'a>,
                    },
                    attributes: &[],
                }
            }
            Kind::Bang => {
                self.pos += 1;
                let e = self.unary();
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Unary {
                        op: UnOp::Not,
                        expr: &*self.alloc(e) as &Expr<'a>,
                    },
                    attributes: &[],
                }
            }
            _ => self.postfix(),
        }
    }

    fn postfix(&mut self) -> Expr<'a> {
        let mark = self.pos;
        let mut e = self.primary();
        loop {
            let k = self.k();
            match k {
                Kind::LParen => {
                    self.pos += 1;
                    let args = self.expr_list(Kind::RParen);
                    e = Expr {
                        span: self.span_since(mark),
                        kind: ExprKind::Call {
                            func: &*self.alloc(e) as &Expr<'a>,
                            args,
                        },
                        attributes: &[],
                    };
                }
                Kind::Dot => {
                    self.pos += 1;
                    let kind = if self.eat(Kind::Amp) {
                        AccessKind::Dirty
                    } else {
                        AccessKind::Clean
                    };

                    let base = self.alloc(e);
                    let ekind = match self.k() {
                        Kind::LBracket => {
                            self.pos += 1;
                            let index = self.expr();
                            self.expect(Kind::RBracket);
                            let index = self.alloc(index);
                            ExprKind::Index { base, index, kind }
                        }
                        Kind::Int if self.lexed.int(self.pos) >= 0 => {
                            let index = self.lexed.int(self.pos) as u64;
                            self.pos += 1;
                            ExprKind::TupleIndex { base, index, kind }
                        }
                        _ => {
                            let field = self.parse_ident_or_dummy();
                            ExprKind::Access { base, kind, field }
                        }
                    };
                    e = Expr {
                        span: self.span_since(mark),
                        kind: ekind,
                        attributes: &[],
                    };
                }
                Kind::Question => {
                    self.pos += 1;
                    e = Expr {
                        span: self.span_since(mark),
                        kind: ExprKind::Try(&*self.alloc(e) as &Expr<'a>),
                        attributes: &[],
                    };
                }
                Kind::As => {
                    self.pos += 1;
                    let ty = self.parse_type();
                    e = Expr {
                        span: self.span_since(mark),
                        kind: ExprKind::Cast {
                            expr: &*self.alloc(e) as &Expr<'a>,
                            ty: &*self.alloc(ty) as &Type<'a>,
                        },
                        attributes: &[],
                    };
                }
                _ => return e,
            }
        }
    }

    fn primary(&mut self) -> Expr<'a> {
        if self.k() == Kind::Lifetime
            && self.k_at(1) == Kind::Colon
            && matches!(self.k_at(2), Kind::While | Kind::Loop | Kind::For)
        {
            let id = Lifetime {
                id: self.lexed.lifetime(self.pos),
                span: self.span_at(0),
            };
            self.pos += 2;
            let k = self.k();
            return match k {
                Kind::While => self.while_expr(Some(id)),
                Kind::Loop => self.loop_expr(Some(id)),
                _ => self.for_expr(Some(id)),
            };
        }
        let mark = self.pos;
        let k = self.k();
        match k {
            Kind::Int => {
                let v = self.lexed.int(self.pos);
                self.pos += 1;
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Lit(Literal::Int(v)),
                    attributes: &[],
                }
            }
            Kind::Float => {
                let v = self.lexed.float(self.pos);
                self.pos += 1;
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Lit(Literal::Float(v)),
                    attributes: &[],
                }
            }
            Kind::String => {
                let id = self.lexed.string(self.pos);
                self.pos += 1;
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Lit(Literal::String(id)),
                    attributes: &[],
                }
            }
            Kind::Char => {
                let v = self.lexed.char(self.pos);
                self.pos += 1;
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Lit(Literal::Char(v)),
                    attributes: &[],
                }
            }
            Kind::True => {
                self.pos += 1;
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Lit(Literal::Bool(true)),
                    attributes: &[],
                }
            }
            Kind::False => {
                self.pos += 1;
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Lit(Literal::Bool(false)),
                    attributes: &[],
                }
            }
            Kind::Ident | Kind::RawIdent | Kind::SelfLower | Kind::SelfUpper => {
                let path = self.parse_path();
                if self.eat(Kind::LBrace) {
                    let fmark = self.scratch.field_inits.len();
                    loop {
                        if self.eat(Kind::RBrace) {
                            break;
                        }
                        let nmark = self.pos;
                        let name = self.parse_ident_or_dummy();
                        let value = if self.eat(Kind::Colon) {
                            self.expr()
                        } else {
                            Expr {
                                span: name.span,
                                kind: ExprKind::Var(Path {
                                    segments: self.bump.alloc_slice_copy(&[name]),
                                }),
                                attributes: &[],
                            }
                        };
                        self.scratch.field_inits.push(FieldInit {
                            name,
                            value: &*self.alloc(value) as &Expr<'a>,
                            span: self.span_since(nmark),
                        });
                        if !self.eat(Kind::Comma) {
                            self.expect(Kind::RBrace);
                            break;
                        }
                    }
                    let fields = self.drain_field_inits(fmark);
                    Expr {
                        span: self.span_since(mark),
                        kind: ExprKind::StructLit(
                            &*self.alloc(StructLit { path, fields }) as &StructLit<'a>
                        ),
                        attributes: &[],
                    }
                } else {
                    Expr {
                        span: self.span_since(mark),
                        kind: ExprKind::Var(path),
                        attributes: &[],
                    }
                }
            }
            Kind::LParen => {
                self.pos += 1;
                let e = self.expr();
                self.expect(Kind::RParen);
                Expr {
                    span: self.span_since(mark),
                    kind: e.kind,
                    attributes: e.attributes,
                }
            }
            Kind::LBracket => {
                self.pos += 1;
                let elems = self.expr_list(Kind::RBracket);
                Expr {
                    span: self.span_since(mark),
                    kind: ExprKind::Array(elems),
                    attributes: &[],
                }
            }
            Kind::LBrace => self.block_expr(),
            Kind::If => self.if_expr(),
            Kind::While => self.while_expr(None),
            Kind::Loop => self.loop_expr(None),
            Kind::For => self.for_expr(None),
            Kind::Do => self.do_block_expr(),
            _ => {
                let sp = self.span_at(0);
                let e = self.fail_expr(ParseError::expr(sp, k));
                self.recover(EXPR_SYNC);
                e
            }
        }
    }

    fn expr_list(&mut self, close: Kind) -> &'a [Expr<'a>] {
        let mark = self.scratch.exprs.len();
        loop {
            if self.eat(close) {
                break;
            }
            if self.k() == Kind::Eof {
                self.expect(close);
                break;
            }
            let e = self.expr();
            self.scratch.exprs.push(e);
            if !self.eat(Kind::Comma) {
                self.expect(close);
                break;
            }
        }
        self.drain_exprs(mark)
    }

    fn block_expr(&mut self) -> Expr<'a> {
        let b = self.brace_block_inner();
        Expr {
            span: b.span,
            kind: ExprKind::Block(b),
            attributes: &[],
        }
    }

    fn brace_block_inner(&mut self) -> &'a Block<'a> {
        let mark = self.pos;
        self.expect(Kind::LBrace);

        let expr_mark = self.scratch.exprs.len();
        loop {
            while self.eat(Kind::Semi) {}
            let k = self.k();
            if matches!(k, Kind::RBrace | Kind::Eof) {
                break;
            }
            let p0 = self.pos;
            let e = self.expr();
            self.scratch.exprs.push(e);
            if !(self.eat(Kind::Semi)
                || matches!(self.k(), Kind::RBrace | Kind::Eof)
                || is_block_like(&e))
            {
                self.expected(Kind::Semi);
                if self.pos == p0 {
                    self.bump();
                }
            }
        }
        let exprs = self.drain_exprs(expr_mark);

        self.expect(Kind::RBrace);
        &*self.alloc(Block {
            exprs,
            span: self.span_since(mark),
        }) as &Block<'a>
    }

    fn do_block_expr(&mut self) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::Do);
        let body = self.brace_block_inner();
        self.expect(Kind::While);

        let cond = self.parse_cond();
        let span = self.span_since(mark);
        Expr {
            span,
            kind: ExprKind::While(&*self.alloc(WhileExpr {
                label: None,
                cond: &*self.alloc(cond) as &Expr<'a>,
                body,
                do_first: true,
            }) as &WhileExpr<'a>),
            attributes: &[],
        }
    }

    fn parse_cond(&mut self) -> Expr<'a> {
        self.expect(Kind::LParen);
        let e = self.expr();
        self.expect(Kind::RParen);
        e
    }

    fn body_block(&mut self) -> &'a Block<'a> {
        let k = self.k();
        match k {
            Kind::LBrace => self.brace_block_inner(),
            _ => {
                let e = self.expr();
                &*self.alloc(Block {
                    exprs: self.bump.alloc_slice_copy(&[e]),
                    span: e.span,
                }) as &Block<'a>
            }
        }
    }

    fn if_expr(&mut self) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::If);
        let cond = self.parse_cond();
        let then_branch = self.expr();
        let else_branch = if self.eat(Kind::Else) {
            let b = self.expr();
            Some(&*self.alloc(b) as &Expr<'a>)
        } else {
            None
        };
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::If(&*self.alloc(IfExpr {
                cond: &*self.alloc(cond) as &Expr<'a>,
                then_branch: &*self.alloc(then_branch) as &Expr<'a>,
                else_branch,
            }) as &IfExpr<'a>),
            attributes: &[],
        }
    }

    fn while_expr(&mut self, label: Option<Lifetime>) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::While);
        let cond = self.parse_cond();
        let body = self.body_block();
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::While(&*self.alloc(WhileExpr {
                label,
                cond: &*self.alloc(cond) as &Expr<'a>,
                body,
                do_first: false,
            }) as &WhileExpr<'a>),
            attributes: &[],
        }
    }

    fn loop_expr(&mut self, label: Option<Lifetime>) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::Loop);
        let body = self.body_block();
        let span = self.span_since(mark);
        let cond = Expr {
            span: body.span,
            kind: ExprKind::Lit(Literal::Bool(true)),
            attributes: &[],
        };
        Expr {
            span,
            kind: ExprKind::While(&*self.alloc(WhileExpr {
                label,
                cond: &*self.alloc(cond) as &Expr<'a>,
                body,
                do_first: false,
            }) as &WhileExpr<'a>),
            attributes: &[],
        }
    }

    fn for_expr(&mut self, label: Option<Lifetime>) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::For);
        let paren = self.eat(Kind::LParen);
        let var = self.parse_ident_or_dummy();
        self.expect(Kind::In);
        let iter = self.parse_assign();
        if paren {
            self.expect(Kind::RParen);
        }
        let body = self.body_block();
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::For(&*self.alloc(ForExpr {
                label,
                var,
                iter: &*self.alloc(iter) as &Expr<'a>,
                body,
            }) as &ForExpr<'a>),
            attributes: &[],
        }
    }

    fn let_expr(&mut self) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::Let);
        let mutable = self.eat(Kind::Mut);
        let name = self.parse_ident_or_dummy();
        let ty = if self.eat(Kind::Colon) {
            let ty = self.parse_type();
            Some(&*self.alloc(ty) as &Type<'a>)
        } else {
            None
        };
        self.expect(Kind::Assign);
        let value = self.expr();
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::Let(&*self.alloc(LetExpr {
                mutable,
                name,
                ty,
                value: &*self.alloc(value) as &Expr<'a>,
            }) as &LetExpr<'a>),
            attributes: &[],
        }
    }

    fn break_expr(&mut self) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::Break);
        let label = if self.k() == Kind::Lifetime {
            let id = Lifetime {
                id: self.lexed.lifetime(self.pos),
                span: self.span_at(0),
            };
            self.pos += 1;
            Some(id)
        } else {
            None
        };
        let value = if can_start_expr(self.k()) {
            let v = self.expr();
            Some(&*self.alloc(v) as &Expr<'a>)
        } else {
            None
        };
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::Break { label, value },
            attributes: &[],
        }
    }

    fn continue_expr(&mut self) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::Continue);
        let label = if self.k() == Kind::Lifetime {
            let id = Lifetime {
                id: self.lexed.lifetime(self.pos),
                span: self.span_at(0),
            };
            self.pos += 1;
            Some(id)
        } else {
            None
        };
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::Continue { label },
            attributes: &[],
        }
    }

    fn return_expr(&mut self) -> Expr<'a> {
        let mark = self.pos;
        self.expect(Kind::Return);
        let value = if can_start_expr(self.k()) {
            let v = self.expr();
            Some(&*self.alloc(v) as &Expr<'a>)
        } else {
            None
        };
        Expr {
            span: self.span_since(mark),
            kind: ExprKind::Return(value),
            attributes: &[],
        }
    }
}

fn is_block_like(e: &Expr<'_>) -> bool {
    matches!(
        e.kind,
        ExprKind::If(_) | ExprKind::Block(_) | ExprKind::While(_) | ExprKind::For(_)
    )
}

fn can_start_expr(k: Kind) -> bool {
    !matches!(
        k,
        Kind::Semi
            | Kind::Comma
            | Kind::RParen
            | Kind::RBracket
            | Kind::RBrace
            | Kind::End
            | Kind::Else
            | Kind::Then
            | Kind::Eof
    )
}

pub fn parse<'a>(
    lexed: &'a Lexed,
    file: FileId,
    bump: &'a Arena,
) -> (Program<'a>, Vec<ParseError>) {
    let mut p = Parser::new(lexed, file, bump);
    let prog = p.parse_program();
    (prog, p.into_errs())
}
