use o0::ast::*;
use o0::msg::MsgDB;
use o0::span::{FileManager, StringInterner};

fn print_sizes() {
    macro_rules! sizes {
        ($($t:ty),*) => {
            println!("size align type");
            $(
                println!(
                    "{:>4} {:>5} {}",
                    std::mem::size_of::<$t>(),
                    std::mem::align_of::<$t>(),
                    stringify!($t)
                );
            )*
        };
    }
    sizes!(
        Arena,
        Ident,
        Lifetime,
        Path<'_>,
        TypeKind<'_>,
        Type<'_>,
        Literal,
        BinOp,
        UnOp,
        AccessKind,
        RangeEnd,
        ExprKind<'_>,
        Expr<'_>,
        IfExpr<'_>,
        WhileExpr<'_>,
        ForExpr<'_>,
        LetExpr<'_>,
        StructLit<'_>,
        FieldInit<'_>,
        PatternKind<'_>,
        Pattern<'_>,
        FieldPat<'_>,
        MatchArm<'_>,
        Block<'_>,
        Attribute<'_>,
        ParamKind<'_>,
        Param<'_>,
        Field<'_>,
        Variant<'_>,
        UseImport,
        Function<'_>,
        Struct<'_>,
        Enum<'_>,
        Extern<'_>,
        Use<'_>,
        ASTNodeKind<'_>,
        ASTNode<'_>,
        Program<'_>
    );
}

fn main() {
    let path = std::env::args().nth(1).unwrap_or_else(|| {
        eprintln!("usage: o0 <file.o0>");
        std::process::exit(2);
    });
    if path == "--sizes" {
        print_sizes();
        return;
    }
    let mut fm = FileManager::new();
    let file = fm.load(&path).unwrap_or_else(|e| {
        eprintln!("{path}: {e}");
        std::process::exit(1);
    });
    let mut interner = StringInterner::new();
    let mut db = MsgDB::new();
    let (lexed, lex_errs) = o0::lexer::lex(&fm, &mut interner, file);
    for e in lex_errs {
        db.push(e.into_error());
    }
    if db.has_errors() {
        eprint!("{}", db.render(&fm));
        std::process::exit(1);
    }
    let bump = Arena::new();
    let (prog, parse_errs) = o0::parser::parse(&lexed, file, &bump);
    for e in parse_errs {
        db.push(e.into_error());
    }
    if db.has_errors() {
        eprint!("{}", db.render(&fm));
        std::process::exit(1);
    }
    println!("{prog:#?}");
}
