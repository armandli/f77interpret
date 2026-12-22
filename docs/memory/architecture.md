# Architecture

This file contains the mermaid class diagram describing the architecture of this project.
Update this diagram when making structural changes (new classes, interfaces, relationships, method signatures).
Changes here drive source code updates via the agent-memory-v2 skill (Path C).

```mermaid
classDiagram
    namespace f77i {
        class Config {
            +string source_file
            +vector~string~ include_paths
            +Codepoint codepoint
            +int SCSrcCol
            +int SCMaxCol
            +bool debug_tokenizer
            +bool debug_parser
        }
        class TT {
            <<enumeration>>
            INTEGER REAL DOUBLE COMPLEX LOGICAL CHARACTER
            IF THEN ELSE ELSEIF ENDIF
            DO ENDDO CONTINUE GOTO STOP PAUSE END
            PROGRAM SUBROUTINE FUNCTION BLOCKDATA DATA
            READ WRITE PRINT TYPE
            OPEN CLOSE REWIND BACKSPACE ENDFILE
            FORMAT COMMON EQUIVALENCE EXTERNAL INTRINSIC
            SAVE PARAMETER IMPLICIT DIMENSION NONE
            ENTRY INCLUDE CALL RETURN INTERFACE
            DBLPREC ASSIGN TO INQUIRE WHILE PRECISION
            PLUS MINUS STAR SLASH DSTAR DSLASH
            EQUALS
            EQ NE LT LE GT GE
            AND OR NOT EQV NEQV
            TRUE FALSE
            LPAREN RPAREN COMMA COLON SEMICOLON SQUOTE DQUOTE
            INT_LITERAL DBL_LITERAL RL_LITERAL CMPX_LITERAL CHR_LITERAL
            HOLLERITH FORMAT_SPEC
            LABEL IDENTIFIER NEWLINE END_OF_FILE UNKNOWN
        }
        class Token {
            +TT type
            +int lno
            +int llno
            +string_view value
        }
        class Lexer {
            -Config mConf
            +Lexer(conf Config)
            +tokenize(source_code string, start_lno int) vector~Token~
            +count_lines(source_code string) int
            +count_logical_lines(source_code string) int
            +append_eof(tokens vector~Token~) void
            #isCommentLine(line string) bool
            #isContinuationLine(line string) bool
            #label_tab_pos(line string) size_t
            #tokenizeCode(tokens vector~Token~, code string, lno int, llno int) size_t
            #tokenize_format_spec(tokens vector~Token~, code string, i size_t, depth int, lno int, llno int) int
            #tryParseComplexLiteral(code string, i size_t) size_t
            #tryParseSignedNumber(code string, i size_t) size_t
            #parseDotToken(out_end size_t, code string, i size_t) TT
        }
        class SourceBase {
            <<abstract>>
            #Config mConf
            #vector~Token~ mTokens
            +SourceBase(conf Config)
            +tokens() vector~Token~
            +content() string*
        }
        class SourceFile {
            -path mPath
            -string mContent
            +SourceFile(path path, conf Config)
            +SourceFile(other SourceFile)
            +filename() path
            +content() string
            -tokenize()
        }
        class TY {
            <<enumeration>>
            INTEGER REAL DOUBLE COMPLEX CHARACTER LOGICAL VOID UNKNOWN
        }
        class VT {
            <<enumeration>>
            VARLEN UNKNOWN
        }
        class BOP {
            <<enumeration>>
            ADD SUB MUL DIV POW EQ NE GT GE LT LE AND OR NOT EQV NEQV CAT UNKNOWN
        }
        class UOP {
            <<enumeration>>
            NEG POS NOT UNKNOWN
        }
        class ASTNode {
            <<abstract>>
            +int label
            +ASTNode()
            +ASTNode(label int)
            +~ASTNode() virtual
        }
        class CmpStmt {
            +vector~ASTNode*~ stmts
            +CmpStmt()
            +CmpStmt(other CmpStmt)
            +~CmpStmt() override
        }
        class Sub {
            +string_view name
            +vector~string_view~ parameters
            +CmpStmt body
            +SymbolTable symbols
            +Sub(name string_view, parameters vector, body CmpStmt&&)
            +~Sub() override
        }
        class Prog {
            +string_view name
            +CmpStmt body
            +SymbolTable symbols
            +Prog(name string_view, body CmpStmt&&)
            +~Prog() override
        }
        class If {
            +ASTNode* condition
            +ASTNode* else_block
            +CmpStmt body
            +If()
            +If(condition ASTNode*, else_block ASTNode*, body CmpStmt&&)
            +~If() override
        }
        class Do {
            +ASTNode* init
            +ASTNode* fin
            +ASTNode* step
            +CmpStmt body
            +Do()
            +Do(init ASTNode*, fin ASTNode*, body CmpStmt&&, label int)
            +Do(init ASTNode*, fin ASTNode*, step ASTNode*, body CmpStmt&&, label int)
            +~Do() override
        }
        class fun_type_h {
            <<free functions>>
            +default_size(type TY) size_t
        }
        class FunType {
            +size_t size
            +TY type
            +bool varlen
            +FunType(type TY, vt VT)
            +FunType(type TY, size size_t)
        }
        class Function {
            +string_view name
            +vector~string_view~ parameters
            +FunType return_type
            +CmpStmt body
            +SymbolTable symbols
            +Function(name string_view, parameters vector, return_type FunType, body CmpStmt&&, label int)
            +~Function() override
        }
        class BinaryOp {
            +BOP op
            +ASTNode* left
            +ASTNode* right
            +FunType rtype
            +BinaryOp(op BOP, left ASTNode*, right ASTNode*, rtype FunType, label int)
            +~BinaryOp() override
        }
        class Var {
            +string_view name
            +FunType rtype
            +Var(name string_view, rtype FunType, label int)
            +~Var() override
        }
        class UnaryOp {
            +UOP op
            +ASTNode* expr
            +FunType rtype
            +UnaryOp(op UOP, expr ASTNode*, rtype FunType, label int)
            +~UnaryOp() override
        }
        class Call {
            +string_view name
            +vector~ASTNode*~ arguments
            +FunType rtype
            +Call(name string_view, arguments vector~ASTNode*~, rtype FunType, label int)
            +~Call() override
        }
        class Star {
            +Star(label int)
            +~Star() override
        }
        class Implicit {
            +Implicit(label int)
            +~Implicit() override
        }
        class Goto {
            +ASTNode* var
            +vector~int~ labels
            +Goto(var ASTNode*, labels vector~int~, label int)
            +~Goto() override
        }
        class Format {
            +vector~string_view~ specification
            +Format(specification vector~string_view~, label int)
            +~Format() override
        }
        class Data {
            +vector~string_view~ variables
            +vector~ASTNode*~ values
            +Data(variables vector~string_view~, values vector~ASTNode*~, label int)
            +~Data() override
        }
        class Common {
            +string_view name
            +vector~string_view~ variables
            +Common(name string_view, variables vector~string_view~, label int)
            +~Common() override
        }
        class External {
            +vector~string_view~ procedures
            +External(procedures vector~string_view~, label int)
            +~External() override
        }
        class Dimension {
            +string_view variable
            +vector~ASTNode*~ dimensions
            +Dimension(variable string_view, dimensions vector~ASTNode*~, label int)
            +~Dimension() override
        }
        class Stop {
            +ASTNode* message
            +Stop(message ASTNode*, label int)
            +~Stop() override
        }
        class Pause {
            +ASTNode* message
            +Pause(message ASTNode*, label int)
            +~Pause() override
        }
        class Entry {
            +string_view name
            +vector~string_view~ parameters
            +Entry(name string_view, parameters vector~string_view~, label int)
            +~Entry() override
        }
        class Interface {
            +string_view name
            +vector~string_view~ parameters
            +Interface(name string_view, parameters vector~string_view~, label int)
            +~Interface() override
        }
        class Equivalence {
            +vector~string_view~ group
            +Equivalence(group vector~string_view~, label int)
            +~Equivalence() override
        }
        class Intrinsic {
            +vector~string_view~ functions
            +Intrinsic(functions vector~string_view~, label int)
            +~Intrinsic() override
        }
        class Param {
            +string_view name
            +ASTNode* value
            +Param(name string_view, value ASTNode*, label int)
            +~Param() override
        }
        class Save {
            +vector~string_view~ variables
            +Save(variables vector~string_view~, label int)
            +~Save() override
        }
        class Close {
            +ASTNode* unit
            +ASTNode* status
            +Close(unit ASTNode*, status ASTNode*, label int)
            +~Close() override
        }
        class Open {
            +ASTNode* unit
            +ASTNode* file
            +ASTNode* status
            +ASTNode* access
            +ASTNode* form
            +ASTNode* recl
            +ASTNode* blank
            +Open(unit ASTNode*, file ASTNode*, status ASTNode*, access ASTNode*, form ASTNode*, recl ASTNode*, blank ASTNode*, label int)
            +~Open() override
        }
        class Read {
            +ASTNode* unit
            +ASTNode* format
            +vector~ASTNode*~ variables
            +Read(unit ASTNode*, format ASTNode*, variables vector~ASTNode*~, label int)
            +~Read() override
        }
        class Write {
            +ASTNode* unit
            +ASTNode* format
            +vector~ASTNode*~ variables
            +Write(unit ASTNode*, format ASTNode*, variables vector~ASTNode*~, label int)
            +~Write() override
        }
        class Print {
            +ASTNode* format
            +vector~ASTNode*~ variables
            +Print(format ASTNode*, variables vector~ASTNode*~, label int)
            +~Print() override
        }
        class Continue {
            +Continue(label int)
            +~Continue() override
        }
        class Return {
            +ASTNode* expr
            +FunType rtype
            +Return(expr ASTNode*, label int)
            +~Return() override
        }
        class Lit {
            +FunType type
            +string_view value
            +Lit(type FunType, value string_view, label int)
            +~Lit() override
        }
        class Indexing {
            +Var* variable
            +IndexList* indexes
            +FunType rtype
            +Indexing(variable Var*, indexes IndexList*, rtype FunType, label int)
            +~Indexing() override
        }
        class Decl {
            +FunType type
            +string_view name
            +IndexList* sizes
            +Decl(type FunType, name string_view, sizes IndexList*, label int)
            +~Decl() override
        }
        class IndexList {
            +vector~ASTNode*~ indexes
            +IndexList(indexes vector~ASTNode*~, label int)
            +~IndexList() override
        }
        class TransUnit {
            +vector~ASTNode*~ units
            +TransUnit()
            +~TransUnit() override
        }
        class BlockData {
            +string_view name
            +CmpStmt body
            +SymbolTable symbols
            +BlockData(name string_view, body CmpStmt&&, label int)
            +~BlockData() override
        }
        class Substring {
            +ASTNode* target
            +ASTNode* first
            +ASTNode* last
            +FunType rtype
            +Substring(target ASTNode*, first ASTNode*, last ASTNode*, rtype FunType, label int)
            +~Substring() override
        }
        class StmtFunc {
            +string_view name
            +vector~string_view~ parameters
            +ASTNode* expr
            +FunType rtype
            +StmtFunc(name string_view, parameters vector~string_view~, expr ASTNode*, rtype FunType, label int)
            +~StmtFunc() override
        }
        class Symbol {
            +is_array() bool
            +const vector~ASTNode*~* dims
            +FunType type
            +bool typed
            +bool stmt_func
        }
        class SymbolTable {
            -umap~Symbol~ mSymbols
            -optional~FunType~[26] mImplicit
            +SymbolTable()
            +find(name string_view) optional~reference_wrapper~const Symbol~~
            +declare(name string_view) Symbol&
            +type_of(name string_view) FunType
            +type_of(name string_view, sym optional~reference_wrapper~const Symbol~~) FunType
            +is_array(name string_view) bool
            +implicit_type(name string_view) FunType
            +set_implicit(first char, last char, type optional~FunType~) void
            +size() size_t
            +key(name string_view)$ string
        }
        class Expr {
            +unique_ptr~ASTNode~ node
            +FunType type
        }
        class NameInfo {
            +FunType type
            +bool is_array
            +bool typed
            +bool stmt_func
        }
        class Parser {
            -vector~Token~& mTokens
            -SymbolTable* mSymbols
            -size_t mPos
            -size_t mEnd
            -Token mEof
            -int mLabel
            -bool mExecutable
            +Parser(tokens const vector~Token~&)
            +Parser(tokens vector~Token~&&) deleted
            +parse() unique_ptr~TransUnit~
            #tok(i size_t) Token
            #peek() Token
            #at(type TT) bool
            #accept(type TT) bool
            #expect(type TT, what string_view) Token
            #expect_name(what string_view) string_view
            #matching_paren(lparen size_t) size_t
            #group_has_colon(lparen size_t) bool
            #has_top_level(type TT, from size_t) bool
            #error(t Token, msg string_view) void
            #unexpected(t Token) void
            #unsupported(t Token) void
            #parse_label(t Token) int
            #classify() StmtKind
            #next_statement() bool
            #begin_statement() void
            #end_statement() void
            #parse_unit() unique_ptr~ASTNode~
            #parse_program() unique_ptr~ASTNode~
            #parse_subroutine() unique_ptr~ASTNode~
            #parse_function() unique_ptr~ASTNode~
            #parse_block_data() unique_ptr~ASTNode~
            #parse_implicit_main() unique_ptr~ASTNode~
            #parse_body(body CmpStmt, header bool) void
            #parse_dummy_args() vector~string_view~
            #is_function_header() bool
            #resolve(name string_view) NameInfo
            #parse_statement(body CmpStmt) void
            #parse_keyword_statement() unique_ptr~ASTNode~
            #parse_assignment() unique_ptr~ASTNode~
            #parse_stmt_func(name string_view, type FunType) unique_ptr~ASTNode~
            #parse_type_decl(body CmpStmt) void
            #parse_type_spec() FunType
            #parse_length(type TY) FunType
            #parse_dim_list() unique_ptr~IndexList~
            #parse_call() unique_ptr~ASTNode~
            #parse_return() unique_ptr~ASTNode~
            #parse_stop() unique_ptr~ASTNode~
            #parse_continue() unique_ptr~ASTNode~
            #parse_expr() Expr
            #parse_or() Expr
            #parse_and() Expr
            #parse_not() Expr
            #parse_relational() Expr
            #parse_concat() Expr
            #parse_additive() Expr
            #parse_signed_term() Expr
            #parse_term() Expr
            #parse_operand_after_op() Expr
            #parse_factor() Expr
            #parse_primary() Expr
            #parse_literal() Expr
            #parse_name_ref() Expr
            #parse_array_element(name string_view, type FunType) Expr
            #parse_substring(target Expr) Expr
            #parse_arg_list() vector~unique_ptr~ASTNode~~
        }
        class ASTPrinter {
            +print(out ostream, root ASTNode*) ostream
            +print(out ostream, stmt CmpStmt) ostream
        }
        class TokenDebugPrinter {
            +print(token Token) void
        }
        class InteractiveSourceFile {
            -deque~string~ mLines
            -int mNextLno
            +InteractiveSourceFile(conf Config)
            +append(text string)
            +lineCount() int
            +content() string
        }
    }
    class main {
        <<entrypoint>>
        +main(argc int, argv string[]) int
    }
    main --> Config : creates
    main --> Parser : uses (--debug-parser)
    main --> ASTPrinter : uses (--debug-parser)
    Parser --> Token : consumes
    Parser --> TransUnit : produces
    Parser --> SymbolTable : fills
    Parser --> Expr : builds
    Parser --> NameInfo : resolves
    ASTPrinter --> ASTNode : inspects
    TransUnit --|> ASTNode : extends
    TransUnit --> ASTNode : owns units
    BlockData --|> ASTNode : extends
    BlockData --> CmpStmt : owns
    BlockData --> SymbolTable : owns
    Prog --> SymbolTable : owns
    Sub --> SymbolTable : owns
    Function --> SymbolTable : owns
    SymbolTable --> Symbol : owns
    Symbol --> FunType : type
    Symbol ..> IndexList : dims (non-owning)
    Substring --|> ASTNode : extends
    Substring --> FunType : rtype
    StmtFunc --|> ASTNode : extends
    StmtFunc --> FunType : rtype
    Expr --> ASTNode : owns
    TokenDebugPrinter --> Token : inspects
    Token --> TT : uses
    Lexer --> Config : owns
    Lexer --> Token : produces
    SourceBase --> Config : references
    SourceBase --> Token : owns
    SourceFile --|> SourceBase : extends
    SourceFile --> Lexer : uses
    InteractiveSourceFile --|> SourceBase : extends
    InteractiveSourceFile --> Lexer : uses
    CmpStmt --|> ASTNode : extends
    Sub --|> ASTNode : extends
    Prog --|> ASTNode : extends
    If --|> ASTNode : extends
    Sub --> CmpStmt : owns
    Prog --> CmpStmt : owns
    If --> CmpStmt : owns
    If --> ASTNode : condition
    If --> ASTNode : else_block
    Do --|> ASTNode : extends
    Do --> CmpStmt : owns
    Do --> ASTNode : init
    Do --> ASTNode : fin
    Do --> ASTNode : step
    IndexList --|> ASTNode : extends
    Function --|> ASTNode : extends
    Function --> CmpStmt : owns
    Function --> FunType : return_type
    Var --|> ASTNode : extends
    Var --> FunType : rtype
    UnaryOp --|> ASTNode : extends
    UnaryOp --> UOP : op
    UnaryOp --> FunType : rtype
    BinaryOp --|> ASTNode : extends
    BinaryOp --> BOP : op
    BinaryOp --> FunType : rtype
    Call --|> ASTNode : extends
    Call --> FunType : rtype
    Star --|> ASTNode : extends
    Implicit --|> ASTNode : extends
    Format --|> ASTNode : extends
    Data --|> ASTNode : extends
    Common --|> ASTNode : extends
    External --|> ASTNode : extends
    Dimension --|> ASTNode : extends
    Stop --|> ASTNode : extends
    Pause --|> ASTNode : extends
    Entry --|> ASTNode : extends
    Interface --|> ASTNode : extends
    Equivalence --|> ASTNode : extends
    Intrinsic --|> ASTNode : extends
    Param --|> ASTNode : extends
    Save --|> ASTNode : extends
    Close --|> ASTNode : extends
    Open --|> ASTNode : extends
    Read --|> ASTNode : extends
    Write --|> ASTNode : extends
    Print --|> ASTNode : extends
    Goto --|> ASTNode : extends
    Continue --|> ASTNode : extends
    Return --|> ASTNode : extends
    Return --> FunType : rtype
    Lit --|> ASTNode : extends
    Lit --> FunType : type
    Indexing --|> ASTNode : extends
    Indexing --> Var : variable
    Indexing --> IndexList : indexes
    Indexing --> FunType : rtype
    Decl --|> ASTNode : extends
    Decl --> FunType : type
    Decl --> IndexList : sizes
    FunType --> TY : uses
    FunType --> fun_type_h : size from default_size
    FunType --> VT : uses
```
