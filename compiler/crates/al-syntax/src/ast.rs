use crate::diag::Span;

/// The two mutually exclusive source-file kinds. `trivia.end` on the file
/// carries comments that have no following declaration.
pub type Program = Node<FileKind>;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum FileKind {
    Program(Vec<Item>),
    Patch(Patch),
}

/// Equality is structural; locations refer to the spelling that was parsed.
#[derive(Debug, Clone)]
pub struct Node<T> {
    pub kind: T,
    pub span: Span,
    pub trivia: Trivia,
}

impl<T: PartialEq> PartialEq for Node<T> {
    fn eq(&self, other: &Self) -> bool {
        self.kind == other.kind && self.trivia == other.trivia
    }
}

impl<T: Eq> Eq for Node<T> {}

impl<T> Node<T> {
    pub(crate) fn new(kind: T, span: Span) -> Self {
        Self { kind, span, trivia: Trivia::default() }
    }
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Trivia {
    pub leading: Vec<Comment>,
    pub trailing: Option<Comment>,
    pub end: Vec<Comment>,
}

/// The exact text after the marker, with documentation explicitly tagged so
/// trivia retains both its kind and its original order.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Comment {
    Line(String),
    Doc(String),
}

pub type Item = Node<ItemKind>;
pub type Field = Node<(String, Type)>;
pub type Variant = Node<String>;
pub type CellMember = Node<CellMemberKind>;
pub type Patch = Node<PatchDecl>;
pub type PatchItem = Node<PatchItemKind>;
pub type Type = Node<TypeKind>;
pub type Block = Node<Vec<Stmt>>;
pub type Stmt = Node<StmtKind>;
pub type MatchArm = Node<(Pattern, Box<Block>)>;
pub type Expr = Node<ExprKind>;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ItemKind {
    Struct(StructDecl),
    Enum(EnumDecl),
    Cell { name: String, members: Vec<CellMember> },
    Function(Function),
    Extern(Extern),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct StructDecl {
    pub name: String,
    pub fields: Vec<Field>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct EnumDecl {
    pub name: String,
    pub variants: Vec<Variant>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum CellMemberKind {
    State(String),
    Caps(Vec<String>),
    Invariant(Expr),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QName {
    pub name: String,
    pub member: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Signature {
    pub name: QName,
    pub params: Vec<Param>,
    pub caps: Option<Vec<String>>,
    pub ret: Option<Type>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Function {
    pub signature: Signature,
    pub body: Box<Block>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Extern {
    pub abi: String,
    pub signature: Signature,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Mode {
    Value,
    In,
    InOut,
    Move,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Param {
    pub mode: Mode,
    pub name: String,
    pub ty: Type,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PatchDecl {
    pub name: String,
    pub base: String,
    pub items: Vec<PatchItem>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum PatchItemKind {
    Struct(StructDecl),
    Enum(EnumDecl),
    Function(Function),
    Extern(Extern),
    Member(CellMemberKind),
    Migrate { old: NamedType, new: String, binding: String, body: Box<Block> },
    Remove(Removal),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Removal {
    Function(QName),
    Struct(String),
    Enum(String),
    Extern(String),
    Invariants,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Primitive {
    Bool,
    I8,
    I16,
    I32,
    I64,
    U8,
    U16,
    U32,
    U64,
    Usize,
    F32,
    F64,
}

impl Primitive {
    pub fn spelling(self) -> &'static str {
        use Primitive::*;
        match self {
            Bool => "bool", I8 => "i8", I16 => "i16", I32 => "i32", I64 => "i64",
            U8 => "u8", U16 => "u16", U32 => "u32", U64 => "u64", Usize => "usize",
            F32 => "f32", F64 => "f64",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct NamedType {
    pub name: String,
    /// A lowercase prefix without `#`.
    pub hash: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum TypeKind {
    Primitive(Primitive),
    Str,
    Named(NamedType),
    Array(Box<Type>, IntegerLiteral),
    Arena(Box<Type>),
    Handle(Box<Type>),
    Option(Box<Type>),
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Radix {
    Binary,
    Decimal,
    Hex,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct IntegerLiteral {
    /// Normalized digits with neither prefix, suffix nor separators. No size
    /// limit is imposed by syntax; the selected type sets the valid range.
    pub digits: String,
    pub radix: Radix,
    pub suffix: Option<Primitive>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FloatLiteral {
    /// Normalized decimal without suffix, including a decimal point or exponent.
    pub decimal: String,
    pub suffix: Option<Primitive>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum StmtKind {
    Let { mutable: bool, name: String, ty: Option<Box<Type>>, value: Box<Expr> },
    Assign { place: Box<Expr>, op: AssignOp, value: Box<Expr> },
    If { cond: Box<Expr>, then: Box<Block>, otherwise: Option<Else> },
    While { cond: Box<Expr>, body: Box<Block> },
    For { name: String, iter: ForIter, body: Box<Block> },
    Match { value: Box<Expr>, arms: Box<Node<Vec<MatchArm>>> },
    Return(Option<Box<Expr>>),
    Break,
    Continue,
    Assert(Box<Expr>),
    Call(Box<Expr>),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Else {
    If(Box<Stmt>),
    Block(Box<Block>),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ForIter {
    Range(Box<Expr>, Box<Expr>),
    Handles(Box<Expr>),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Pattern {
    Variant(NamedType, String),
    Some(String),
    None,
    Wildcard,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum AssignOp {
    Set,
    Compound(BinaryOp),
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum UnaryOp {
    Neg,
    Not,
    BitNot,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BinaryOp {
    Or, And, Eq, Ne, Lt, Le, Gt, Ge, BitOr, BitXor, BitAnd, Shl, Shr,
    Add, Sub, Mul, Div, Rem,
}

impl BinaryOp {
    pub(crate) fn precedence(self) -> u8 {
        use BinaryOp::*;
        match self {
            Or => 1, And => 2, Eq | Ne | Lt | Le | Gt | Ge => 3,
            BitOr => 4, BitXor => 5, BitAnd => 6, Shl | Shr => 7,
            Add | Sub => 8, Mul | Div | Rem => 9,
        }
    }

    pub(crate) fn is_comparison(self) -> bool { self.precedence() == 3 }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ExprKind {
    Integer(IntegerLiteral),
    Float(FloatLiteral),
    String(String),
    Bool(bool),
    Name(String),
    Call(QName, Vec<Arg>),
    Variant(NamedType, String),
    Struct { name: String, fields: Vec<(String, Expr)>, rest: Option<String> },
    Array(Vec<Expr>),
    Repeat(Box<Expr>, IntegerLiteral),
    Cast { truncate: bool, ty: Box<Type>, value: Box<Expr> },
    Some(Box<Expr>),
    None,
    Migrate(Box<Expr>),
    Field(Box<Expr>, String),
    Index(Box<Expr>, Box<Expr>),
    Move(Box<Expr>),
    Unary(UnaryOp, Box<Expr>),
    Binary(BinaryOp, Box<Expr>, Box<Expr>),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Arg {
    pub mode: Mode,
    pub value: Box<Expr>,
}
