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
            +vector~string~ arguments
            +Codepoint codepoint
            +int SCSrcCol
            +int SCMaxCol
            +bool line_limit
            +bool debug_tokenizer
            +bool debug_parser
            +bool debug_bytecode
            +bool debug_trace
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
            LPAREN RPAREN LBRACKET RBRACKET COMMA COLON SEMICOLON SQUOTE DQUOTE
            INT_LITERAL DBL_LITERAL RL_LITERAL CMPX_LITERAL CHR_LITERAL
            HOLLERITH BOZ_LITERAL FORMAT_SPEC
            LABEL IDENTIFIER NEWLINE END_OF_FILE UNKNOWN
        }
        class Token {
            +TT type
            +int lno
            +int llno
            +string_view value
        }
        class OpenLiteral {
            +TT type
            +string text
            +size_t shown
            +size_t left
            +char delim
            +bool format
            +int lno
            +int llno
        }
        class Squeezed {
            +string text
            +vector~Token~ lits
            +vector~int~ lnos
            +size_t placed
            +int llno
            +int stop_quote_lno
            +bool unit_start
            +bool quote_seen
            +bool stop_quote_inside
        }
        class FormatScan {
            +size_t count
            +int depth
            +bool counting
            +bool after_name
        }
        class Lexer {
            -Config mConf
            -const SourceMap* mMap
            -list~string~ mTexts
            +Lexer(conf Config, map const SourceMap*)
            +tokenize(source_code string, start_lno int, unit_start bool) vector~Token~
            +include_name(line string_view) optional~string~
            +count_lines(source_code string) int
            +count_logical_lines(source_code string) int
            +append_eof(tokens vector~Token~) void
            +take_texts() list~string~
            #isCommentLine(line string) bool
            #is_blank_line(line string_view) bool
            #stray_comment(line string_view) bool
            #isContinuationLine(line string) bool
            #label_tab_pos(line string) size_t
            #squeeze(st Squeezed, code string_view, lno int, open OpenLiteral) size_t
            #start_hollerith(st Squeezed, code string_view, h size_t, digits size_t, open OpenLiteral) size_t
            #start_boz(st Squeezed, code string_view, q size_t, open OpenLiteral) size_t
            #flush(tokens vector~Token~, st Squeezed) void
            #scan(tokens vector~Token~, st Squeezed, text string_view, from size_t, int_only bool) void
            #split_statement(tokens vector~Token~, first size_t, st Squeezed, text string_view) void
            #split_keywords(tokens vector~Token~, first size_t, st Squeezed, text string_view) size_t
            #split_type(tokens vector~Token~, first size_t, st Squeezed, text string_view) void
            #split(tokens vector~Token~, at size_t, length size_t, type TT, st Squeezed, text string_view, int_only bool) void
            #rescan(tokens vector~Token~, at size_t, st Squeezed, text string_view) void
            #split_stop_code(tokens vector~Token~, at size_t, st Squeezed, text string_view) void
            #tokenize_format_spec(tokens vector~Token~, code string, i size_t, fs FormatScan, lno int, llno int, open OpenLiteral) FormatScan
            #resume_literal(tokens vector~Token~, code string_view, open OpenLiteral) size_t
            #close_literal(tokens vector~Token~, open OpenLiteral) void
            #check_boz(text string_view, lno int) void
            #check_postfix_boz(st Squeezed, code string_view, i size_t, lno int) void
            #note_stop_quote(st Squeezed, code string_view, i size_t, lno int) void
            #check_stop_code(st Squeezed, open OpenLiteral) void
            #padding(code string_view) size_t
            #keep(text string) string_view
            #emit(tokens vector~Token~, open OpenLiteral) void
            #tryParseComplexLiteral(code string, i size_t) size_t
            #tryParseSignedNumber(code string, i size_t) size_t
            #parseDotToken(out_end size_t, code string, i size_t) TT
            #where(lno int) string
            #line_msg(lno int, msg string) string
        }
        class LineOrigin {
            +uint32_t file
            +uint32_t line
        }
        class SourceMap {
            +vector~string~ files
            +vector~LineOrigin~ lines
            +where(lno int) string
            +where(origin LineOrigin) string
            +line_text(map SourceMap*, line int)$ string
        }
        class SourceBase {
            <<abstract>>
            #Config mConf
            #vector~Token~ mTokens
            #list~string~ mTexts
            +SourceBase(conf Config)
            +tokens() vector~Token~
            +content() string*
        }
        class SourceFile {
            -path mPath
            -string mContent
            -SourceMap mMap
            +SourceFile(path path, conf Config)
            +SourceFile(other SourceFile)
            +filename() path
            +content() string
            +source_map() const SourceMap&
            -tokenize()
            -splice() void
            -find_include(name string) path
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
            NEG POS NOT PAREN UNKNOWN
        }
        class ASTNode {
            <<abstract>>
            +int label
            +int line
            +ASTNode()
            +ASTNode(label int)
            +~ASTNode() virtual
            +take_children(out vector~ASTNode*~) void virtual
            +is_triplet() bool virtual
            +is_constructor() bool virtual
            +may_index_arrays() bool virtual
            #delete_children() void
            #take(out vector~ASTNode*~, child T*)$ void
            #take_all(out vector~ASTNode*~, list vector~ASTNode*~)$ void
        }
        class CmpStmt {
            +vector~ASTNode*~ stmts
            +CmpStmt()
            +CmpStmt(other CmpStmt)
            +~CmpStmt() override
            +take_children(out vector~ASTNode*~) void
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
            +vector~ASTNode*~ conditions
            +vector~CmpStmt~ blocks
            +If(condition ASTNode*, label int)
            +~If() override
        }
        class Do {
            +ASTNode* variable
            +ASTNode* first
            +ASTNode* last
            +ASTNode* step
            +CmpStmt body
            +int terminal
            +Do(variable ASTNode*, first ASTNode*, last ASTNode*, step ASTNode*, terminal int, label int)
            +~Do() override
        }
        class DoWhile {
            +ASTNode* condition
            +CmpStmt body
            +int terminal
            +DoWhile(condition ASTNode*, terminal int, label int)
            +~DoWhile() override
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
            +ASTNode* length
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
            +unique_ptr~const ConstantValue~ known
            +FunType rtype
            +Call(name string_view, arguments vector~ASTNode*~, rtype FunType, label int)
            +~Call() override
        }
        class Star {
            +Star(label int)
            +~Star() override
        }
        class ImplicitSpec {
            +FunType type
            +char first
            +char last
        }
        class Implicit {
            +vector~ImplicitSpec~ specs
            +vector~ASTNode*~ lengths
            +bool none
            +Implicit(specs vector~ImplicitSpec~, none bool, label int)
            +~Implicit() override
        }
        class Goto {
            +ASTNode* var
            +vector~int~ labels
            +Goto(var ASTNode*, labels vector~int~, label int)
            +~Goto() override
        }
        class ComputedGoto {
            +vector~int~ labels
            +ASTNode* index
            +ComputedGoto(labels vector~int~, index ASTNode*, label int)
            +~ComputedGoto() override
        }
        class ArithIf {
            +ASTNode* expr
            +array~int,3~ labels
            +ArithIf(expr ASTNode*, labels array~int,3~, label int)
            +~ArithIf() override
        }
        class AssignLabel {
            +ASTNode* variable
            +int target
            +AssignLabel(variable ASTNode*, target int, label int)
            +~AssignLabel() override
        }
        class AltReturn {
            +int target
            +AltReturn(target int)
            +~AltReturn() override
        }
        class Format {
            +string text
            +vector~FormatItem~ items
            +Format(text string, items vector~FormatItem~, label int)
            +~Format() override
        }
        class FD {
            <<enumeration>>
            GROUP I B O Z F E EN ES D G L A X T TL TR
            SLASH COLON S SP SS P BN BZ DOLLAR TEXT HOLLERITH
        }
        class FormatSource {
            <<enumeration>>
            STATEMENT CONSTANT RUN_TIME
        }
        class FormatItem {
            +int32_t repeat
            +int32_t width
            +int32_t digits
            +int32_t exponent
            +uint32_t offset
            +uint32_t length
            +FD kind
        }
        class format_h {
            <<free functions>>
            +parse_format(text string_view, source FormatSource, length size_t*) expected~vector~FormatItem~, string~
            +format_items_text(spec string_view, items span~const FormatItem~) string
        }
        class FormatParser {
            <<format.cpp internal>>
            -vector~FormatItem~ mItems
            -vector~size_t~ mGroups
            -string_view mText
            -size_t mPos
            +FormatParser(text string_view, source FormatSource)
            +parse() vector~FormatItem~
            +position() size_t
            -FormatSource mSource
            #next() char
            #number() optional~int32_t~
            #parse_item(prev Prev) Prev
            #parse_letters(item FormatItem) void
            #parse_width_digits(item FormatItem) void
            #parse_exponent(item FormatItem) void
            #parse_text(item FormatItem) void
            #parse_hollerith(item FormatItem, count int32_t) void
        }
        class Data {
            +vector~ASTNode*~ variables
            +vector~ASTNode*~ values
            +Data(variables vector~ASTNode*~, values vector~ASTNode*~, label int)
            +~Data() override
        }
        class Repeat {
            +ASTNode* count
            +ASTNode* value
            +Repeat(count ASTNode*, value ASTNode*, label int)
            +~Repeat() override
        }
        class ImpliedDo {
            +vector~ASTNode*~ items
            +ASTNode* variable
            +ASTNode* first
            +ASTNode* last
            +ASTNode* step
            +ImpliedDo(items vector~ASTNode*~, variable ASTNode*, first ASTNode*, last ASTNode*, step ASTNode*, label int)
            +~ImpliedDo() override
        }
        class Bound {
            +ASTNode* lower
            +ASTNode* upper
            +Bound(lower ASTNode*, upper ASTNode*, label int)
            +~Bound() override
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
            +FunType rtype
            +Entry(name string_view, parameters vector~string_view~, label int)
            +~Entry() override
        }
        class Interface {
            +string_view name
            +vector~ASTNode*~ bodies
            +Interface(name string_view, label int)
            +~Interface() override
        }
        class Equivalence {
            +vector~ASTNode*~ items
            +Equivalence(items vector~ASTNode*~, label int)
            +~Equivalence() override
        }
        class Intrinsic {
            +vector~string_view~ functions
            +Intrinsic(functions vector~string_view~, label int)
            +~Intrinsic() override
        }
        class ConstantValue {
            +FunType type
            +int64_t integer
            +double re
            +double im
            +string text
        }
        class ConstantArray {
            +vector~Dim~ dims
            +vector~char~ bytes
            +size_t count
            +FunType type
        }
        class Param {
            +string_view name
            +ASTNode* value
            +optional~long long~ int_value
            +optional~double~ real_value
            +optional~double~ imag_value
            +unique_ptr~const ConstantValue~ known
            +shared_ptr~const ConstantArray~ array
            +FunType type
            +bool any_kind
            +Param(name string_view, value ASTNode*, type FunType, label int)
            +~Param() override
        }
        class Save {
            +vector~string_view~ variables
            +vector~string_view~ blocks
            +Save(variables vector~string_view~, blocks vector~string_view~, label int)
            +~Save() override
        }
        class IOS {
            <<enumeration>>
            UNIT FMT REC IOSTAT ERR END FILE STATUS ACCESS FORM RECL BLANK
            EXIST OPENED NUMBER NAMED NAME SEQUENTIAL DIRECT FORMATTED
            UNFORMATTED NEXTREC ACTION POSITION
        }
        class IoSpec {
            +ASTNode* value
            +int target
            +IOS kind
        }
        class IoStmt {
            +vector~IoSpec~ specs
            +vector~ASTNode*~ items
            +Format* format
            +IoStmt(label int)
            +~IoStmt() override
            +spec(kind IOS) const IoSpec*
        }
        class Read {
            +Read(label int)
        }
        class Write {
            +Write(label int)
        }
        class Print {
            +Print(label int)
        }
        class Open {
            +Open(label int)
        }
        class Close {
            +Close(label int)
        }
        class Inquire {
            +Inquire(label int)
        }
        class Rewind {
            +Rewind(label int)
        }
        class Backspace {
            +Backspace(label int)
        }
        class Endfile {
            +Endfile(label int)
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
            +bool arrays
            +bool constructs
            +bool constant
            +Indexing(variable Var*, indexes IndexList*, rtype FunType, label int)
            +~Indexing() override
            +may_index_arrays() bool override
            +is_param_element() bool override
        }
        class Decl {
            +FunType type
            +string_view name
            +IndexList* sizes
            +ASTNode* length
            +Decl(type FunType, name string_view, sizes IndexList*, label int)
            +~Decl() override
        }
        class IndexList {
            +vector~ASTNode*~ indexes
            +IndexList(indexes vector~ASTNode*~, label int)
            +~IndexList() override
        }
        class Triplet {
            +ASTNode* first
            +ASTNode* last
            +ASTNode* step
            +Triplet(first ASTNode*, last ASTNode*, step ASTNode*, label int)
            +~Triplet() override
            +is_triplet() bool override
        }
        class ArrayConstructor {
            +vector~ASTNode*~ items
            +ASTNode* length
            +FunType rtype
            +bool typed
            +ArrayConstructor()
            +~ArrayConstructor() override
            +is_constructor() bool override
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
            +is_param() bool
            +is_variable() bool
            +is_procedure() bool
            +const vector~ASTNode*~* dims
            +const Param* param
            +FunType type
            +bool typed
            +bool stmt_func
            +bool external
            +bool intrinsic
            +bool dummy
            +bool in_common
            +bool saved
            +bool initialized
            +bool equivalenced
            +bool used
            +bool exec_used
            +bool value_arg
            +bool inquired
            +bool called
            +bool func_ref
            +bool sub_ref
            +bool overloaded
            +bool passed
            +bool header
            +bool explicit_length
        }
        class SymbolTable {
            -unordered_map~string, Symbol, KeyHash, equal_to~ mSymbols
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
            +is_key(name string_view)$ bool
        }
        class Expr {
            +unique_ptr~ASTNode~ node
            +FunType type
            +int depth
        }
        class NameInfo {
            +FunType type
            +bool is_array
            +bool stmt_func
            +bool param
            +bool procedure
            +bool subroutine
            +bool may_be_intrinsic
        }
        class ConstEnv {
            <<alias of vector of pairs>>
            +string_view name
            +optional~long long~ value
        }
        class DataRun {
            +long long count
            +const ASTNode* value
            +size_t size
            +TY type
            +bool hollerith
            +bool boz
        }
        class FoldTask {
            +const ASTNode* node
            +size_t operands
            +bool ready
            +bool reads
        }
        class Folded {
            +optional~long long~ n
            +optional~double~ x
            +bool constant
            +bool called
            +optional~complex~double~~ z
            +real() optional~double~
            +complex() optional~complex~double~~
        }
        class DK {
            <<enumeration>>
            BOUND_VAR ASSUMED_LENGTH SAVED_BLOCK ASSIGNED_GOTO ASSIGNED_FORMAT
            BLOCK_DATA_COMMON LENGTH_VAR AUTOMATIC ASSUMED_FUNCTION ENTRY_DUMMY
            UNTYPED_ARG BOUND_ARG UNTYPED_NAME ASSUMED_SIZE SAVED_NAME
        }
        class LR {
            <<enumeration>>
            BRANCH ERR END FMT ASSIGN DO
        }
        class LK {
            <<enumeration>>
            TARGET FORMAT ELSE ELSE_IF ENTRY NOT_EXECUTABLE
        }
        class Block {
            +const char* what
            +int line
            +int parent
            +int enter
            +int exit
        }
        class LabelDef {
            +int line
            +int block
            +int shared
            +LK kind
        }
        class LabelRef {
            +const Token* at
            +int label
            +int block
            +LR kind
        }
        class GlobalRef {
            +const Token* at
            +FunType type
            +bool call
            +bool gnu_intrinsic
        }
        class GlobalName {
            +string_view name
            +const Token* at
            +const char* kind
        }
        class UK {
            <<enumeration>>
            MAIN SUBROUTINE FUNCTION BLOCK_DATA
        }
        class CK {
            <<enumeration>>
            IF DO DO_WHILE
        }
        class IOK {
            <<enumeration>>
            READ WRITE PRINT OPEN CLOSE INQUIRE REWIND BACKSPACE ENDFILE
        }
        class Construct {
            +CmpStmt* body
            +ASTNode* node
            +const Token* at
            +string_view var
            +int terminal
            +int block
            +int outer
            +CK kind
        }
        class PendingEntry {
            +const Token* at
            +Entry* node
        }
        class PendingEquivalence {
            +Token at
            +Equivalence* node
        }
        class Deferred {
            +const Token* at
            +string_view name
            +DK kind
        }
        class UnitState {
            +vector~Deferred~ deferred
            +vector~Construct~ constructs
            +vector~PendingEntry~ entries
            +vector~Block~ blocks
            +vector~LabelRef~ label_refs
            +vector~PendingEquivalence~ equivalences
            +vector~string_view~ implicit_params
            +uset~string~ common_blocks
            +uset~string~ entry_names
            +uset~string~ assigned
            +uset~string~ do_vars
            +umap~int,int~ do_terminals
            +umap~int,LabelDef~ labels
            +umap~string,const StmtFunc*~ stmt_funcs
            +string_view name
            +string_view function
            +CmpStmt* body
            +long long data_steps
            +uint32_t implicit_letters
            +size_t first_ref
            +int clock
            +UK kind
            +bool executable
            +bool implicit_open
            +bool implicit_none
            +bool interface
            +bool storage_changed
        }
        class typing_h {
            <<free functions>>
            +is_numeric(type TY) bool
            +assignable(to TY, from TY) bool
            +type_keyword(type TY) const char*
            +type_text(type FunType) string
            +arith_type(left FunType, right FunType) FunType
            +logical_type(left FunType, right FunType) FunType
            +concat_type(left FunType, right FunType) FunType
            +sign_type(operand FunType) FunType
            +sized_type(type TY, len size_t) optional~FunType~
            +real_of_size(size size_t) FunType
            +storage_alignment(type FunType) size_t
            +find_intrinsic(name string_view) optional~reference_wrapper~const IntrinsicInfo~~
            +find_gnu_intrinsic(name string_view) optional~reference_wrapper~const IntrinsicInfo~~
            +array_dummies(name string_view) span~const DummyInfo~
            +find_intrinsic_subroutine(name string_view) optional~reference_wrapper~const SubroutineInfo~~
            +is_gnu_intrinsic_subroutine(name string_view) bool
            +dummy_text(dummy DummyInfo) string
            +intrinsic_accepts(info IntrinsicInfo, type FunType, i size_t, count size_t) bool
            +accepts_any(info IntrinsicInfo, i size_t, count size_t) bool
            +intrinsic_domain_text(info IntrinsicInfo, i size_t, count size_t) string
            +same_type_args(info IntrinsicInfo, args span~const FunType~) bool
            +intrinsic_result(info IntrinsicInfo, args span~const FunType~) FunType
            +model_value(name string_view, type FunType) optional~double~
            +model_number(name string_view, type FunType) optional~long long~
        }
        class DU {
            <<enumeration>>
            VALUE VARIABLE INPUT RESULT
        }
        class DummyInfo {
            +string_view name
            +uint8_t domain
            +uint8_t kinds
            +uint8_t elements
            +DU use
            +bool optional
            +bool any_shape
            +int8_t missing
            +accepts(type FunType) bool
        }
        class SubroutineInfo {
            +string_view name
            +DummyInfo[5] dummies
            +arguments() span~const DummyInfo~
        }
        class BareArg {
            <<enumeration>>
            NONE VALUE EXTERNAL PROCEDURE
        }
        class IR {
            <<enumeration>>
            FIXED SAME ABS PART FIRST LAST PROMOTE OTHER
        }
        class IntrinsicInfo {
            +FunType fixed
            +IR rule
            +uint8_t domain
            +uint8_t domain2
            +uint8_t domain3
            +uint8_t min_args
            +uint8_t max_args
            +uint8_t kind_index
            +uint8_t arg_size
            +uint8_t checked
            +uint8_t same_kind
            +BareArg bare_arg
            +bool passable
            +bool declarable
            +bool array
            +bool constant
            +bool inquiry
            +bool model
        }
        class parser_util_h {
            <<free functions>>
            +is_name(type TT) bool
            +leading_number(text string_view) size_t
            +append(list vector~ASTNode*~, node unique_ptr~ASTNode~) void
            +release_all(nodes vector~unique_ptr~ASTNode~~) vector~ASTNode*~
            +release_all(exprs vector~Expr~) vector~ASTNode*~
            +make_unary(op UOP, operand Expr, type FunType) Expr
            +make_var(name string_view, type FunType) Expr
            +fits_integer_kind(v long long, size size_t) bool
            +truncated(d double, size size_t) optional~long long~
            +to_float(d double) double
            +real_text(text string_view) double
            +extent(lo long long, hi long long) optional~long long~
            +operands(node ASTNode*) vector~const ASTNode*~
            +same_name(a string_view, b string_view) bool
            +quoted(name string_view) string
            +subscripts(item ASTNode*) vector~const ASTNode*~
            +real_or_integer(type TY) bool
            +is_hollerith(node ASTNode*) bool
            +is_boz(node ASTNode*) bool
            +boz_bits(text string_view) unsigned long long
            +hollerith_bits(text string_view, size size_t) unsigned long long
            +sign_extended(bits unsigned long long, size size_t) long long
            +boz_arguments(name string_view) size_t
            +node_type(node ASTNode*) FunType
            +fold_left_chain(node ASTNode*, follow Follow, leaf Leaf, step Step) auto
            +same_type(a FunType, b FunType) bool
        }
        class BoundCache {
            +umap~const ASTNode*, BoundInfo~ bounds
            +umap~string, vector~const ASTNode*~~ names
            +vector~const ASTNode*~ hidden
        }
        class BoundInfo {
            +vector~const ASTNode*~ users
            +optional~long long~ value
            +bool folded
        }
        class Pending {
            +Expr left
            +const Token* at
            +const Token* start
            +int level
        }
        class NestingGuard {
            +Parser& parser
            +NestingGuard(parser Parser, at Token, what string_view)
            +~NestingGuard()
        }
        class Parser {
            +MAX_NESTING$ int
            +MAX_BOUND_CHAIN$ int
            +MAX_FOLDED_BUCKETS$ size_t
            -vector~Token~& mTokens
            -const SourceMap* mMap
            -SymbolTable* mSymbols
            -UnitState mUnit
            -unique_ptr~Prog~ mSession
            -unique_ptr~TransUnit~ mSessionUnits
            -UnitState mSessionState
            -optional~SessionBefore~ mBefore
            -size_t mUnitsBefore
            -vector~string_view~ mStmtArgs
            -vector~GlobalRef~ mGlobalRefs
            -vector~GlobalName~ mGlobalNames
            -vector~size_t~ mMatch
            -vector~string_view~ mLoopVars
            -vector~Pending~ mPending
            -umap~const Param*, optional~string~~ mParamChars
            -BoundCache mBounds
            -umap~const ASTNode*, FunType~ mTriedTypes
            -bool mAnyKind
            -umap~const ASTNode*, Folded~ mFolded
            -vector~Folded~ mFoldValues
            -vector~FoldTask~ mFoldTasks
            -const ASTNode* mBoundCut
            -const ASTNode* mBoundUser
            -string_view mStmtName
            -size_t mMatchBase
            -size_t mPos
            -size_t mEnd
            -Token mEof
            -size_t mExprDepth
            -bool mParamValue
            -long long mDataBudget
            -umap~const ASTNode*, DataSubscripts~ mDataVectors
            -size_t mArrays
            -size_t mConstantArrays
            -size_t mLengthAt
            -int mLabel
            -int mBoundChain
            -int mNesting
            -int mOpenConstructors
            -int mSlashLists
            -int mItemDepth
            -bool mInterface
            -bool mBoundsKept
            -bool mExecStmt
            -BareArg mBareArg
            +Parser(tokens const vector~Token~&, map const SourceMap*)
            +Parser(tokens vector~Token~&&, map const SourceMap*) deleted
            +parse() unique_ptr~TransUnit~
            +parse_block(first size_t) vector~const ASTNode*~
            +discard_block() void
            +session() const Prog*
            #tok(i size_t) Token
            #peek() Token
            #at(type TT) bool
            #accept(type TT) bool
            #expect(type TT, what string_view) Token
            #expect_name(what string_view) string_view
            #matching_paren(lparen size_t) size_t
            #group_has_colon(lparen size_t) bool
            #has_top_level(type TT, from size_t) bool
            #where(line int) string
            #error(t Token, msg string_view) void
            #unexpected(t Token) void
            #unsupported(t Token) void
            #label_value(text string_view)$ int
            #parse_label(t Token) int
            #parse_label_ref(kind LR) int
            #add_label_ref(t Token, value int, kind LR) void
            #parse_label_list(kind LR) vector~int~
            #define_label(label int, line int, block int, shared int, kind LK) void
            #define_header_label(label int, line int) void
            #check_labels() void
            #check_label_ref(ref LabelRef, def LabelDef) void
            #label_kind_name(kind LK)$ const char*
            #label_ref_name(kind LR)$ const char*
            #open_block(what const char*, line int, parent int) int
            #close_block(block int) void
            #contains(a int, b int) bool
            #current_block() int
            #classify() StmtKind
            #subprogram() bool
            #next_statement() bool
            #begin_statement() void
            #end_statement() void
            #begin_unit(table SymbolTable, dummies vector~string_view~, function string_view, kind UK) void
            #finish_unit() void
            #check_unit() void
            #finish_entries() void
            #retype_equivalenced() void
            #check_equivalenced(item ASTNode, at Token) void
            #assumed_size_error(name Token) void
            #equivalent_to_common() uset~string~
            #check_storage() void
            #storage_size(name string_view, at Token) optional~long long~
            #storage_offset(item ASTNode*, at Token) optional~long long~
            #at_unit_header() bool
            #check_unit_name(name Token, what string_view, result bool) void
            #check_order(start Token) void
            #note_use(name string_view) void
            #note_value_arg(name string_view) void
            #note_storage(sym Symbol) void
            #note_untyped(at Token, name string_view) void
            #note_specified(at Token, name string_view) void
            #note_arg_use(name string_view) void
            #check_recursion(name Token) void
            #note_call(name Token) void
            #check_call(name Token) void
            #check_function_ref(name Token) void
            #note_passed(name Token, info NameInfo) void
            #check_passed(name Token, intrinsic optional~reference_wrapper~const IntrinsicInfo~~) void
            #add_global_ref(name Token, type FunType, call bool) void
            #check_global_refs(root TransUnit) void
            #add_global_name(name string_view, at Token, kind const char*) void
            #check_global_names() void
            #check_typed(name Token, type FunType, function bool) void
            #parse_unit() unique_ptr~ASTNode~
            #parse_unit_kind() unique_ptr~ASTNode~
            #parse_program() unique_ptr~ASTNode~
            #parse_subroutine() unique_ptr~ASTNode~
            #parse_function() unique_ptr~ASTNode~
            #parse_block_data() unique_ptr~ASTNode~
            #parse_implicit_main() unique_ptr~ASTNode~
            #parse_session_units() vector~const ASTNode*~
            #parse_session_statements() vector~const ASTNode*~
            #parse_body(body CmpStmt, header bool) void
            #at_end_statement() bool
            #check_end_statement() void
            #parse_dummy_args(alt_returns bool) vector~string_view~
            #is_function_header() bool
            #type_keyword_end(i size_t) size_t
            #resolve(name string_view) NameInfo
            #is_stmt_arg(name string_view) bool
            #intrinsic_of(name string_view, info NameInfo) optional~reference_wrapper~const IntrinsicInfo~~
            #any_intrinsic_of(name string_view, info NameInfo) optional~reference_wrapper~const IntrinsicInfo~~
            #parse_statement() void
            #parse_keyword_statement() unique_ptr~ASTNode~
            #parse_consequent() unique_ptr~ASTNode~
            #parse_assignment() unique_ptr~ASTNode~
            #parse_stmt_func(name string_view, type FunType) unique_ptr~ASTNode~
            #parse_specification(body CmpStmt) bool
            #parse_type_decl(body CmpStmt) void
            #parse_type_spec(auto_length bool) FunType
            #parse_length(type TY, auto_length bool) FunType
            #reparse_length(first size_t) unique_ptr~ASTNode~
            #parse_bounds(name Token, common bool) vector~unique_ptr~ASTNode~~
            #check_bound(bound ASTNode*, name Token, common bool) void
            #check_spec_expr(expr ASTNode*, at Token, own DK, argument DK) void
            #set_dims(name Token, dims vector~ASTNode*~) void
            #parse_dimension(body CmpStmt) void
            #parse_interface(body CmpStmt) void
            #declare_interface(node Interface, at Token) void
            #parse_common(body CmpStmt) void
            #parse_parameter(body CmpStmt) void
            #parse_equivalence(body CmpStmt) void
            #parse_data(body CmpStmt) void
            #check_storage_name(name Token, stmt string_view) void
            #parse_data_values(variables vector~unique_ptr~ASTNode~~, start Token, label int) unique_ptr~ASTNode~
            #parse_data_object() unique_ptr~ASTNode~
            #parse_data_constant() unique_ptr~ASTNode~
            #parse_implied_do(item member-fn, list LL) unique_ptr~ASTNode~
            #parse_constructor() Expr
            #empty_constructor(open Token) void
            #at_constructor_end(slashes bool) bool
            #keyword_ahead(name string_view) bool
            #constructor_type_ahead() bool
            #parse_constructor_type(node ArrayConstructor) void
            #parse_constructor_kind() size_t
            #parse_constructor_length(node ArrayConstructor) void
            #parse_constructor_item() unique_ptr~ASTNode~
            #check_loop_var(var Token, first size_t) void
            #check_constructor_items(node ArrayConstructor, at Token) void
            #parse_designator(data bool) Expr
            #parse_implicit() unique_ptr~ASTNode~
            #parse_external() unique_ptr~ASTNode~
            #parse_intrinsic() unique_ptr~ASTNode~
            #parse_save() unique_ptr~ASTNode~
            #non_constant(node ASTNode*, env ConstEnv) ASTNode*
            #non_constant_reason(node ASTNode*) string
            #constructor_reason(expr ASTNode*)$ string
            #not_constant(node ASTNode*, at Token, env ConstEnv) ASTNode*
            #uses_arrays(expr ASTNode) bool
            #find_value(call Call, loops ConstEnv) bool
            #forget_values(bound ASTNode*)$ void
            #const_int(node ASTNode*, at Token, env ConstEnv) optional~long long~
            #int_operation(op BinaryOp, l optional~long long~, r optional~long long~, at Token) optional~long long~
            #const_real(node ASTNode*, at Token) optional~double~
            #fold_real_intrinsic(call Call, at Token) optional~double~
            #real_intrinsic_value(call Call, x span~const double~, at Token) optional~double~
            #real_operation(op BinaryOp, l optional~double~, r optional~double~, at Token) optional~double~
            #const_complex(node ASTNode*, at Token) optional~complex~double~~
            #complex_operation(op BinaryOp, l optional~complex~double~~, r optional~complex~double~~) optional~complex~double~~
            #constant_inquiry(call Call, intrinsic IntrinsicInfo) bool
            #inquiry(call Call, intrinsic IntrinsicInfo) optional~long long~
            #type_inquiry(call Call, intrinsic IntrinsicInfo) optional~long long~
            #dimension_inquiry(call Call, k long long) optional~long long~
            #fold_char_inquiry(call Call) optional~long long~
            #int_intrinsic_value(call Call, values span~const long long~, at Token) optional~long long~
            #fold_intrinsic(call Call, at Token, env ConstEnv) optional~long long~
            #bound_value(bound ASTNode*, at Token) optional~long long~
            #fold_bound_chain(bound ASTNode*, at Token) optional~long long~
            #fold_bound(bound ASTNode*, at Token) optional~long long~
            #keep_bound(bound ASTNode*, value optional~long long~) void
            #scan_bound(bound ASTNode*) int
            #forget_bounds(name string_view) void
            #forget_hidden_bounds() void
            #array_size(sym Symbol, at Token) optional~long long~
            #check_data_item(item ASTNode*, active ConstEnv, at Token) void
            #check_data_element(element Indexing, env ConstEnv, at Token) void
            #check_constants(root ASTNode*, at Token, strict bool) void
            #fold_node(node ASTNode*, parts span~const Folded~, at Token, strict bool) Folded
            #fold_leaf(node ASTNode*, at Token) Folded
            #set_value(out Folded, node ASTNode*, at Token) void
            #folded(node ASTNode*) optional~reference_wrapper~const Folded~~
            #check_operation(op BinaryOp, l Folded, r Folded, at Token, strict bool) Folded
            #check_const_range(value ASTNode*, target FunType, at Token, what string_view) void
            #check_data_bounds(item ASTNode*, env ConstEnv, at Token, corners bool) void
            #data_runs(item ASTNode*, env ConstEnv, at Token) optional~vector~DataRun~~
            #data_vector(index ASTNode*, at Token) optional~vector~long long~~
            #data_subscripts(index ASTNode*, bound Bound, env ConstEnv, at Token) optional~DataSubscripts~
            #data_count(element Indexing, env ConstEnv, at Token) optional~long long~
            #parse_subscript() Expr
            #check_no_section(node ASTNode*, at Token, what string_view) void
            #check_data_lists(variables vector~unique_ptr~ASTNode~~, values vector~unique_ptr~ASTNode~~, at Token) void
            #current_body() CmpStmt
            #ends_do_loop() bool
            #check_terminal(t Token, stmt string_view) void
            #add_statement(node unique_ptr~ASTNode~, start Token) void
            #end_do_loops(t Token) void
            #close_construct() void
            #describe(c Construct) string
            #check_unclosed(end Token) void
            #parse_condition() Expr
            #check_logical(cond Expr, at Token, stmt string_view) void
            #parse_if() void
            #parse_arith_if(cond Expr, start Token) unique_ptr~ASTNode~
            #parse_else_if() void
            #parse_else() void
            #parse_end_if() void
            #parse_do() void
            #parse_do_while() void
            #open_loop(loop unique_ptr~ASTNode~, body CmpStmt, at Token, var string_view, terminal int) void
            #parse_end_do() void
            #parse_goto() unique_ptr~ASTNode~
            #parse_assign() unique_ptr~ASTNode~
            #parse_entry() unique_ptr~ASTNode~
            #parse_call() unique_ptr~ASTNode~
            #parse_return() unique_ptr~ASTNode~
            #parse_stop() unique_ptr~ASTNode~
            #parse_continue() unique_ptr~ASTNode~
            #parse_io_statement() unique_ptr~ASTNode~
            #parse_format_stmt() unique_ptr~ASTNode~
            #parse_control_list(node IoStmt, stmt IOK) void
            #parse_spec(node IoStmt, stmt IOK, kind IOS, at Token) void
            #parse_unit(stmt IOK) unique_ptr~ASTNode~
            #parse_format_id(node IoStmt) void
            #check_control_list(node IoStmt, stmt IOK, at Token) void
            #check_open_close(node IoStmt, stmt IOK, at Token) void
            #spec_text(node IoStmt, kind IOS) optional~string~
            #const_chars(node ASTNode*) optional~string~
            #parse_io_list(node IoStmt, input bool) void
            #implied_do_ahead() bool
            #parse_input_item() unique_ptr~ASTNode~
            #parse_output_item() unique_ptr~ASTNode~
            #check_variable(node ASTNode*, at Token, what string_view, scalar bool) void
            #assumed_size(name string_view) bool
            #check_not_do_var(name string_view, at Token, what string_view) void
            #param_chars(param Param) optional~string~
            #parse_expr() Expr
            #push_operator(start Token, left Expr, level int) void
            #apply_operator(right Expr) Expr
            #logical_operands(op_tok Token, op BOP, left Expr, right Expr) FunType
            #check_comparison(op_tok Token, op BOP, left Expr, right Expr) void
            #check_operands(op_tok Token, left Expr, right Expr, concat bool) void
            #check_sign(sign Token, operand Expr) void
            #parse_primary() Expr
            #no_operand() void
            #parse_literal(negative bool) Expr
            #literal_kind(at Token, text string_view) optional~size_t~
            #integer_literal_kind(at Token, text string_view, negative bool) size_t
            #check_integer_part(at Token, part string_view) void
            #real_literal_type(at Token, text string_view) FunType
            #skip_char_kind() bool
            #known_scalar(node ASTNode*) bool
            #parse_name_ref() Expr
            #bare_name(name Token) Expr
            #check_name_ref(name Token) NameInfo
            #check_not_subroutine(name Token, info NameInfo) void
            #parse_function_ref(name Token, info NameInfo) Expr
            #check_function(name Token, info NameInfo) optional~reference_wrapper~const IntrinsicInfo~~
            #function_ref(name Token, info NameInfo, intrinsic optional~reference_wrapper~const IntrinsicInfo~~, args vector~Expr~) Expr
            #parse_array_element(name string_view, type FunType) Expr
            #parse_substring(target Expr, unchecked bool) Expr
            #check_index(index Expr, open Token, which string) void
            #make_substring(open Token, target Expr, first Expr, last Expr, unchecked bool) Expr
            #check_substring(sub Substring, whole FunType, at Token, equivalence bool) SubstringBounds
            #parse_arg_list(name Token, rules ArgRules) vector~Expr~
            #check_extreme_keywords(name Token, positional size_t, keywords vector~const Token*~) void
            #place_mask(args vector~Expr~, positional size_t, dummies span~const DummyInfo~) void
            #begin_keyword_arg(name Token, args vector~Expr~, dummies span~const DummyInfo~) size_t
            #parse_alternate_return(allowed bool) Expr
            #check_stmt_func_args(name Token, args vector~Expr~) void
            #call_type(name Token, info NameInfo, intrinsic optional~reference_wrapper~const IntrinsicInfo~~, args vector~Expr~) FunType
            #declared_differs(name Token, info NameInfo, in IntrinsicInfo, own FunType, args vector~Expr~) bool
            #check_intrinsic_args(name Token, in IntrinsicInfo, args vector~Expr~, typed size_t) void
            #kind_result(name Token, kind Expr, type TY, result FunType) FunType
            #kind_type(node ASTNode*) FunType
            #open_nodes(node ASTNode*) vector~const ASTNode*~
            #kind_argument(call Call) const ASTNode*
            #tried_type(node ASTNode*, size size_t) FunType
            #same_kinds(node ASTNode*) bool
            #fold_bounds(var Var, at Token) void
            #kind_free_int(node ASTNode*, at Token) optional~long long~
        }
        class ASTPrinter {
            +print(out ostream, root ASTNode*) ostream
            +print(out ostream, stmt CmpStmt) ostream
            #run(out ostream, first Task) ostream
            #indent(out ostream, depth int) ostream
            #print_node(out ostream, node ASTNode*, depth int) Tasks
            #print_cmpstmt(out ostream, stmt CmpStmt, depth int) Tasks
            #print_triplet(out ostream, node Triplet, depth int) Tasks
            #print_constructor(out ostream, node ArrayConstructor, depth int) Tasks
            #node_task(node ASTNode*, depth int)$ Task
            #block_task(block CmpStmt, depth int)$ Task
            #line_task(text string, depth int)$ Task
        }
        class Task {
            +string text
            +const ASTNode* node
            +const CmpStmt* block
            +int depth
            +PK kind
        }
        class PK {
            <<enumeration>>
            NODE BLOCK LINE
        }
        class TokenDebugPrinter {
            +print(token Token) void
        }
        class InteractiveSourceFile {
            -deque~string~ mLines
            -int mNextLno
            +InteractiveSourceFile(conf Config)
            +append(text string)
            +skip_to(count int) void
            +lineCount() int
            +content() string
            -reject_include(text string_view, start int) void
        }
    }
    class main {
        <<entrypoint>>
        +main(argc int, argv string[]) int
    }
    class repl_h {
        <<free functions>>
        +repl_line(line string_view) string
        +run_repl(in istream, out ostream, err ostream, config Config) int
    }
    class run_file_h {
        +int RUNTIME_ERROR_STATUS$
        +run_file(in istream, out ostream, err ostream, config Config) int
    }
    class DescriptorInput {
        +DescriptorInput(descriptor int)
        #underflow() int
        #seekoff(offset int64_t, from seekdir, mode openmode) int64_t
    }
    class compile_error {
        +string msg
    }
    class constant_error {
        a constant expression without a valid value
    }
    class execution_error {
        +string msg
    }
    class Op {
        <<enumeration>>
        CONST_x LOAD_x STORE_x ELEM LOADX_x STOREX_x
        REF_S SUBSTR CONCAT COMPARE_S STORE_S FREE_TEMPS
        typed arithmetic, conversions and comparisons
        AND OR JUMP_x SIGN_JUMP_x DO_x NEXT_x
        UNIT INTERNAL_x IOSTAT FORMAT_x OUT_x JUMP_ERROR
        HALT STOP_x PAUSE_x
        LOADA_x STOREA_x REFA_S REFAX_S REF_TEXT FIT_S
        ARG_x RESULT_x CALL CALL_REF RETURN CALL_FUNC RETURN_FUNC
        LENGTH SET_LENGTH SET_TEXT ALLOCATE SHAPE BIND
        MOD_I ABS_x SQRT_x MAX_x MIN_x AND_I OR_I XOR_I NATIVE
        BOUND ARRAY_DATA FLUSH EXIT ABORT
    }
    class OpInfo {
        +string_view name
        +int operands
        +int pops
        +int pushes
        +op_info(op Op)$ const OpInfo&
    }
    class ArrayDim {
        +declared() uint64_t
        +int64_t lower
        +int64_t upper
        +uint64_t extent
        +uint64_t stride
    }
    class Ref {
        +Slot address
        +uint32_t extent
        +uint32_t length
    }
    class StorageLayout {
        +add_block(text string_view) uint32_t
        +add_name(text string_view, size uint64_t, align uint64_t) uint32_t
        +add_member(block uint32_t, name uint32_t) void
        +add_group() void
        +add_item(name uint32_t, offset int64_t) void
        +lay_out() optional~Error~
        +name(id uint32_t) const Name&
        +sizes() const vector~int64_t~&
        #lay_out_block(block uint32_t) optional~Error~
        #grow() optional~Error~
        #join(at Key, group uint32_t) optional~Error~
        #align_segment() pair~int64_t, optional~Error~~
        -vector~Name~ mNames
        -vector~Item~ mItems
        -vector~Group~ mGroups
        -vector~Block~ mBlocks
        -vector~int64_t~ mSizes
        -set~Key~ mSegment
        -set~Key~ mWaiting
        -uint32_t mArea
    }
    class UnitDesc {
        +string name
        +FunType result
        +uint32_t entry
        +uint32_t refs
        +uint32_t params
        +uint32_t cell
        +uint32_t owner
        +uint32_t dummies
        +uint32_t results
        +uint32_t dummy_count
        +uint32_t arrays
        +uint32_t array_count
    }
    class FunctionDesc {
        +string name
        +uint32_t entry
    }
    class LineRun {
        +uint32_t start
        +int line
    }
    class ArrayDesc {
        +string name
        +vector~ArrayDim~ dims
        +uint64_t count
        +FunType type
        +uint32_t base
        +uint32_t extent
        +uint32_t ref
        +uint32_t adjustable
        +bool automatic
        +bool assumed
        +bool open
        +bool temporary
        +bool section
        +shared_ptr~const ConstantArray~ constant
    }
    class View {
        +at(i uint64_t) unsigned char*
        +const unsigned char* data
        +uint64_t count
        +const ArrayDim* dims
        +uint32_t size
        +uint32_t rank
    }
    class Factor {
        +unsigned char* data
        +ptrdiff_t row
        +ptrdiff_t column
        +bool vector
        +at~T~(i size_t, j size_t) T
    }
    class Fused {
        +multiply~T~(a Factor, b Factor, m size_t, k size_t, n size_t, store Store)$ void
        +norm~T~(count size_t, value Value)$ T
        +times~T~(a Complex~T~, b Complex~T~)$ Complex~T~
    }
    class ElementCells {
        +uint32_t STEP$
        +uint32_t CURSOR$
        +cursor(cells uint32_t, i size_t) uint32_t$
    }
    class TripCells {
        +uint32_t COUNT$
        +uint32_t MARK$
        +uint32_t SIZE$
    }
    class Variable {
        +string name
        +uint64_t size
        +FunType type
        +uint32_t offset
    }
    class InitialData {
        +uint32_t offset
        +uint32_t data
        +uint32_t size
        +uint32_t count
        +uint32_t stride
        +uint32_t element
        +TY type
    }
    class LabelTarget {
        +int label
        +uint32_t target
        +uint32_t enter
        +uint32_t exit
    }
    class Chunk {
        +vector~uint32_t~ code
        +vector~Slot~ constants
        +string text
        +vector~ArrayDesc~ arrays
        +vector~Variable~ variables
        +vector~InitialData~ initials
        +string data
        +vector~string~ names
        +vector~UnitDesc~ units
        +vector~FunctionDesc~ functions
        +vector~string~ refs
        +vector~LabelTarget~ labels
        +vector~IntList~ label_lists
        +vector~FormatCode~ formats
        +vector~FormatLabel~ format_labels
        +vector~LineRun~ lines
        +vector~StorageMove~ moves
        +uint64_t storage_size
        +uint32_t format_sites
        +size_t stack_size
        +uint32_t revision
        +line_at(offset size_t) int
        +instruction_size(offset size_t) size_t
        +extent() Extent
        +cut(to Extent) void
    }
    class Extent {
        +size_t code and one for each other table of Chunk
    }
    class StorageMove {
        +uint32_t from
        +uint32_t to
        +uint32_t size
    }
    class Constant {
        +Int128 integer
        +double re
        +double im
        +uint32_t text
        +uint32_t length
    }
    class const_fold_h {
        +real_constant(text string, size size_t) double
        +integer_constant(text string) optional~Int128~
        +convert_constant(value Constant, from FunType, to FunType) Constant
        +fold_arithmetic(op BOP, type FunType, left Constant, right Constant, int_power bool) optional~Constant~
        +fold_comparison(op BOP, type FunType, left Constant, right Constant) bool
        +negated(value Constant, type FunType) Constant
        +append_value(out string, value Constant, type FunType) void
        +stored_value(at char*, type FunType) Constant
    }
    class const_math_h {
        +fold_intrinsic(f IF, type FunType, x span~const Constant~) optional~Constant~
    }
    class Wide {
        +double hi
        +double lo
    }
    class Scaled {
        +Wide value
        +Int128 exponent
    }
    class ComplexOf~T~ {
        +T re
        +T im
    }
    class IF {
        <<enumeration>>
        ABS ACOS AINT and one for each other behaviour
        ARGUMENT_COUNT CONVERT INQUIRY SIZE SIZEOF LBOUND UBOUND
        CSHIFT EOSHIFT MATMUL PACK RESHAPE SHAPE SPREAD TRANSPOSE UNPACK TRANSFER
    }
    class NativeEnv {
        <<interface>>
        +uint64_t RANDOM_START$
        +native_text(size size_t)* char*
        +native_error(message string_view)* void
        +native_calls()* string
        +uint64_t random
        +double[2] last_time
        +SystemState* system
    }
    class Target {
        +uint8_t* data
        +int64_t count
        +int64_t size
        +integer(i int64_t) int64_t
        +set_integer(value int64_t, i int64_t) void
        +set_integers(values span~const int64_t~) void
        +set_text(text string_view) void
    }
    class SystemState {
        +UnitTable& files
        +ostream& err
        +vector~string~ arguments
        +umap~int64_t, unique_ptr~void~~ blocks
        +vector~pid_t~ children
        +RandomState generator
        +SignalQueue signals
        +int error
        +note_error(number int) void
    }
    class SignalQueue {
        +int64_t FIRST_UNIT$
        +function~bool()~ run
        +SignalQueue(session bool)
        +~SignalQueue()
        +admit(handler int64_t) void
        +accepts(handler int64_t) bool
        +set(number int, handler int64_t) optional~int64_t~
        +take(ready function~bool(int64_t)~) optional~Caught~
        -Entry[NSIG] mEntries
        -uset~int64_t~ mHandlers
        -bool mSession
    }
    class signal_queue_h {
        <<functions>>
        +sig_atomic_t signals_pending
        +await_input(descriptor int) void
        +await_seconds(seconds unsigned) void
    }
    class constant_value_h {
        <<function>>
        +constant_value(node ASTNode, env ConstantEnv) optional~ConstantValue~
        +constant_array(node ASTNode, env ConstantEnv, type FunType) optional~ConstantArray~
        +element_value(array ConstantArray, i size_t) ConstantValue
    }
    class exact_h {
        <<functions>>
        +fits_integer(value Int128, size size_t) bool
        +fits_truncated(value double, size size_t) bool
        +range_error(size size_t) string
        +exceeded_size(op Op, top Slot*) size_t
        +exceeded_size(native Native, args Slot*) size_t
        +constant_fault(native Native, args Slot*) string
    }
    class ExactSum {
        +add(product Int128) void
        +value() Int128
        -Int128 mLow
        -Int128 mHigh
    }
    class ConstantEnv {
        +const SymbolTable& symbols
        +function bound
        +function loop
    }
    class Evaluation {
        +int MAX_DEPTH$
        +const ConstantEnv& env
        +umap values
        +uint64_t* trips
        +int depth
    }
    class RandomState {
        +next() uint64_t
        +put_seed(seed Target) void
        +get_seed(seed Target) void
        +restart() void
        +randomize() void
        -uint64_t[4] mState
        -bool mStarted
    }
    class system_calls_h {
        <<natives>>
        files, processes, commands, memory
        arguments, environment, unit characters
    }
    class calendar_h {
        <<natives>>
        dates and times
    }
    class special_functions_h {
        +scaled_erfc(x double) double
        +sine_pi(x double) double
        +cosine_pi(x double) double
        +tangent_pi(x double) double
        +half_turns(angle double) double
        +is_out_of_range(x double, size int64_t, rounded bool) bool
    }
    class Native {
        +call(env NativeEnv, at Slot*) void
        +FunType type
        +FunType result
        +Op op
        +uint8_t pops
        +uint8_t pushes
        +IF function
    }
    class intrinsics_h {
        +intrinsic_function(name string_view) optional~IF~
        +natives() span~const Native~
        +find_native(f IF, type FunType, result FunType) optional~uint32_t~
        +native_name(native Native) string
    }
    class arith_h {
        +wrap_add wrap_sub wrap_mul wrap_div wrap_mod wrap_pow
        +ordered(a Real, b Real, result bool) bool
        +to_integer~Int~(v Real) Int
        +pow_int4 pow_int8 pow_int pow_small pow_complex
        +load_as store_as load_int store_int
        +compare_text(a string, b string) int
    }
    class Compiler {
        +uint64_t MAX_STORAGE$
        +uint64_t MAX_CHECK_TRIPS$
        +Compiler(map SourceMap*)
        +compile(file TransUnit) Chunk
        +constant_value(node ASTNode, env ConstantEnv)$ optional~ConstantValue~
        +constant_array(node ASTNode, env ConstantEnv, type FunType, trips uint64_t*)$ optional~ConstantArray~
        +begin_session(storage uint64_t) void
        +chunk() const Chunk&
        +define_units(units vector~const ASTNode*~, main Prog) void
        +compile_block(main Prog) optional~uint32_t~
        +pass_over() void
        #Compiler(evaluation Evaluation&)
        #compile_file(file TransUnit) Chunk
        #value_of(node ASTNode*) ConstantValue
        #known_integers(node ASTNode*) optional~vector~int64_t~~
        #use_polls() void
        #emit_poll() void
        -Evaluation* mEvaluation
        -bool mPolls
        #begin_block() void
        #finish_block() void
        #undo_block() void
        #touch(index uint32_t) void
        #note_callee(unit uint32_t) void
        #add_definition(source Source) void
        #check_interface(unit uint32_t, source Source) void
        #check_late_data(first size_t) void
        #grow_areas() void
        #move_storage(move StorageMove) void
        #compile_statements(main Prog) uint32_t
        #compile_main(main Prog) uint32_t
        #compile_reached() void
        #replace_unit(index uint32_t, from size_t) void
        #run_tasks(base size_t) void
        #compile_body(body vector~ASTNode*~, first size_t) void
        #cell(name string, type FunType) const Cell&
        #resolve_labels() void
        #io_statement(node IoStmt) void
        #file_statement(node IoStmt, op Op) void
        #check_spec(kind IOS, value Constant) void
        #handled_errors(node IoStmt) uint32_t
        #io_unit(unit ASTNode*, standard int) bool
        #io_format(node IoStmt, spec IoSpec) void
        #io_item(node IoStmt, item ASTNode*) void
        #input_item(item ASTNode*) void
        #error_jumps(node IoStmt) void
        #compile_ref(variable ASTNode*) void
        #resolve_formats() void
        #io_end(node IoStmt) void
        #output_item(item ASTNode*) void
        -vector~ExprTask~ mTasks
        -vector~Operand~ mOperands
        -vector~Elements~ mElements
        -vector~StmtTask~ mWork
        -vector~Loop~ mLoops
        #compile_unit(index size_t) void
        #compile_entry(body uint32_t) uint32_t
        #compile_entries(index size_t) void
        #add_dummies(index size_t) void
        #step_needs(step EntryStep) StepNeeds
        #skip_step(step EntryStep) void
        #call_statement(node Call) void
        #check_alternates(node Call, unit uint32_t) void
        #return_statement(index ASTNode*) void
        #compile_functions() void
        #visit_call(node Call) void
        #argument(node ASTNode*) void
        #measure_areas(first size_t) void
        #lay_out_areas() void
        #area_member(name string) optional~Member~
        #check_shared(runs span~const Run~) void
        #check_window(window SharedWindow, order vector~const Run*~, hits vector~uint32_t~) void
        #initialize_unit(first size_t) void
        #initialize_lists(lists vector~const Data*~) void
        #initialize_others() void
        #uses_common(body CmpStmt, wanted Wanted) bool
        #initializes(list Data, wanted Wanted) bool
        #add_values(variable uint32_t, offset uint64_t, count uint64_t) void
        #store_area(area Area) void
        #place_inquired(name string) void
        #is_elemental(node Call) bool
        #parts(node ASTNode*) vector~Part~
        #element_operands(node ASTNode*) vector~const ASTNode*~
        #first_array(node ASTNode*) uint32_t
        #element_array(node ASTNode*) uint32_t
        #conform(loop Elements, index uint32_t) void
        #add_operands(loop Elements, node ASTNode*, shared vector~const ASTNode*~) bool
        #open_elements(loop Elements) void
        #finish_when() void
        #begin_loop() void
        #end_loop() void
        #visit_element(node ASTNode*) bool
        #make_array(task ExprTask) void
        #push_array(node ASTNode*, type FunType, dense bool) uint32_t
        #add_temporary(type FunType, rank size_t) uint32_t
        #assign_array(variable ASTNode*, value ASTNode*) void
        #no_array(node Call, i size_t) void
        #reduction_type(f IF, node Call) FunType
        #visit_reduction(f IF, node Call, result FunType) void
        #array_function(node ASTNode*) optional~IF~
        #product_array(node ASTNode*) uint32_t
        #describe(node Call, f IF) uint32_t
        #value_extents(node Call, f IF) vector~uint64_t~
        #shape_array(node Call, i size_t, runs bool) uint32_t
        #visit_product(node Call) void
        #push_reduction(node Call, f IF, product Product, arrays array~uint32_t~) void
        #transposed(node ASTNode*, type FunType) const ASTNode*
        #finish_product(node Call) void
        #check_bounds(node Call, f IF) void
        #constant_integer(node ASTNode*) optional~int64_t~
        #describe_section(node ASTNode*) uint32_t
        #check_subscript(node ASTNode*) void
        #is_section(node ASTNode*) bool
        #has_vectors(node ASTNode*) bool
        #vectors_of(node Indexing) Vectors
        #tree_rank(node ASTNode*) size_t
        #find_array(node ASTNode*) Found
        #function_rank(node Call, f IF) size_t
        #tree_count(node ASTNode*) optional~uint64_t~
        #count_trips(first ASTNode*, last ASTNode*, step ASTNode*) optional~uint64_t~
        #plain_integer(node ASTNode*) optional~int64_t~
        #number_arrays(node Indexing) void
        #constant_vector(index ASTNode*) optional~vector~int64_t~~
        #integers_in(array ConstantArray)$ vector~int64_t~
        #check_vector(index ASTNode*) void
        #check_vector_target(node ASTNode*) void
        #push_vector_gather(node ASTNode*) void
        #data_vector(index ASTNode*) vector~int64_t~
        #data_env() ConstantEnv
        #is_product(node ASTNode*) bool
        #describe_constructor(node ArrayConstructor) uint32_t
        #item_count(node ArrayConstructor, type FunType) uint64_t
        #trip_count(loop ImpliedDo) uint64_t
        #check_item(node ArrayConstructor, type FunType, item ASTNode*) void
        #push_constructor(node ArrayConstructor) void
        #push_items(items vector~ASTNode*~) void
        #begin_build(node ArrayConstructor) void
        #finish_build() void
        #append_item(item ASTNode*) void
        #append_scalar() void
        #append_array(source uint32_t) void
        #open_trips(loop ImpliedDo) void
        #close_trips(loop ImpliedDo) void
        #push_section(node ASTNode*) void
        #push_section_place(node ASTNode*) void
        #finish_section(node ASTNode*) void
        #finish_section_place(node ASTNode*) void
        #push_gathered(node ASTNode*, copies bool) uint32_t
        #push_scatter(node ASTNode*) void
        #compile_section(node ASTNode*, reads bool) uint32_t
        #simply_contiguous(node ASTNode*) bool
        #assign_section(item DataItem) void
        #assign_part(item DataItem, offset uint64_t, index size_t) void
        #count_steps(steps Int128, what string_view) void
        #may_be_constant(node ASTNode*) bool
        #subscripted_array(node Indexing, array Cell) uint32_t
        #no_scalar(section ASTNode*) void
        #intrinsic(name string) optional~reference_wrapper~const IntrinsicInfo~~
        #type_of(node ASTNode*) FunType
        #declared_type(node ASTNode*) FunType
        #require(node ASTNode*, types initializer_list~TY~, what string_view) void
        #check_operands(op BOP, left FunType, right FunType) void
        #check_operand(node UnaryOp) void
        #argument_error(name string_view, info IntrinsicInfo, types span~const FunType~) string
        #check_arguments(node Call, info IntrinsicInfo) void
        #check_dummy(node Call, i size_t, dummy FunType) void
        #visit_intrinsic(node Call, info IntrinsicInfo) void
        #check_range(type FunType) void
        #same_value(value Constant, node Param) bool
        #is_exact(node ASTNode*) bool
        #define_param(node Param) void
        #visit_system(f IF, node Call, dummies span~const DummyInfo~, result FunType) void
        #push_target(node ASTNode*, dummy DummyInfo) void
        #check_subroutine_arguments(node Call, info SubroutineInfo) void
        #system_call(f IF, node Call, info SubroutineInfo) void
        #finish_native(f IF, count size_t, result FunType) void
        #fold_native(native Native, args span~const Operand~, result FunType) optional~Constant~
        #intrinsic_call(node Call) bool
        #intrinsic_unit(name string, info IntrinsicInfo) uint32_t
        -uint64_t mDataSteps
        -uint64_t mCheckTrips
        -uint64_t mDataBytes
        -KeyMap~uint32_t~ mIntrinsicUnits
        -umap~const ASTNode*, FunType~ mTypes
        -umap~const ASTNode*, Product~ mProducts
        -umap~const Indexing*, Vectors~ mVectors
        -umap~const ASTNode*, size_t~ mRanks
        -umap~const ASTNode*, uint32_t~ mTripItems
        -vector~Build~ mBuilds
        -vector~Trips~ mTrips
        -UnitState mUnit
        -vector~Source~ mFile
        -KeyMap~Procedure~ mProcedures
        -vector~Written~ mWritten
        -vector~Partial~ mPartials
        -uint64_t mSharedSteps
        -uint32_t mEntryRoom
        -vector~Area~ mAreas
        -DataList mData
        -vector~Run~ mRuns
        -vector~Source~ mSources
        -Chunk mChunk
        -const SourceMap* mMap
        -unique_ptr~Session~ mSession
        -uint64_t mStorageLimit
    }
    class Elements {
        +const ASTNode* values
        +const ASTNode* wanted
        +const ASTNode* mask
        +const ASTNode* section
        +FunType type
        +uint32_t target
        +uint32_t flags
        +bool packed
        +bool active
        +vector~uint32_t~ arrays
        +vector~uint32_t~ shape
        +umap~uint32_t, uint32_t~ cursors
        +umap~const ASTNode*, Operand~ shared
        +uint32_t cells
        +uint32_t start
    }
    class Vectors {
        +vector~uint32_t~ arrays
        +uint32_t dims
    }
    class Found {
        +ASTNode* node
        +size_t rank
    }
    class Product {
        +uint32_t array
        +uint32_t native
        +uint32_t bits
        +array~uint32_t~ arguments
    }
    class Build {
        +const ArrayConstructor* node
        +uint32_t array
    }
    class Trips {
        +string name
        +optional~Cell~ hidden
        +size_t exit
        +uint32_t start
        +uint32_t cells
        +bool temps
    }
    class Part {
        +const ASTNode* node
        +uint32_t parent
        +bool array
    }
    class Session {
        +UnitState main
        +Undo undo
        +vector~uset~uint32_t~~ callees
        +umap~uint32_t, size_t~ stale
        +uset~uint32_t~ reached
        +uset~const Data*~ evaluated
        +vector~int~ assigned
        +vector~size_t~ exits
        +vector~size_t~ entries
        +size_t statements
    }
    class Undo {
        +Extent extent
        +vector~Unit~ units
        +vector~pair~uint32_t, Area~~ areas
        +vector~pair~string, optional~Procedure~~~ procedures
        +vector~size_t~ dropped
    }
    class UnitState {
        +const SymbolTable* symbols
        +Source source
        +KeyMap~Cell~ cells
        +KeyMap~Member~ members
        +umap~uint32_t, uint64_t~ area_sizes
        +KeyMap~uint32_t~ refs
        +KeyMap~StmtFunction~ functions
        +vector~EntryStep~ steps
        +vector~uint32_t~ arg_cells
        +vector~uint32_t~ trip_cells
        +umap~int, Terminal~ terminals
        +umap~int, LabelDef~ labels
        +umap~int, const Format*~ format_nodes
        +umap~int, uint32_t~ formats
        +bool assigned_formats
        +bool compares
        +KeySet results
        +vector~uint32_t~ starts
        +uset~uint32_t~ given
        +vector~string~ unplaced
        +uint32_t element_cells
        +uint32_t cursors
        +uint32_t return_cell
        +bool laying_out
        +bool laid_out
        +bool equivalences
    }
    class Source {
        +const ASTNode* node
        +const CmpStmt* body
        +const SymbolTable* symbols
        +const vector~string_view~* parameters
        +const Function* function
        +string_view name
        +vector~const Entry*~ entries
        +uint32_t room
        +int line
        +bool commons
        +bool alternates
        +bool entry
        +bool dropped
    }
    class Procedure {
        +size_t source
        +size_t entry
        +uint32_t unit
    }
    class SharedWindow {
        +uint64_t SIZE$
        +vector~Byte~ bytes
        +vector~Byte~ next
        +uint64_t begin
        +uint32_t mark
    }
    class Written {
        +string_view name
        +size_t last
        +uint64_t end
        +uint32_t area
    }
    class Partial {
        +uint32_t variable
        +uint32_t begin
        +uint32_t end
    }
    class Area {
        +string name
        +uint64_t size
        +uint64_t room
        +uint32_t offset
        +uint32_t settled
        +bool stored
        +bool touched
        +vector~Run~ runs
        +vector~Edge~ edges
    }
    class Edge {
        +uint32_t offset
        +int change
        +EG kind
    }
    class Member {
        +uint32_t area
        +uint32_t offset
    }
    class Run {
        +string bytes
        +uint32_t offset
        +uint32_t count
        +uint32_t stride
        +uint32_t element
        +uint32_t repeated
        +uint32_t area
        +uint32_t variable
        +TY type
        +int line
        +bool fresh
        +bool redundant
        +same_data(other Run) bool
        +end() uint64_t
        +touches(begin uint64_t, end uint64_t) bool
    }
    class DataList {
        +vector~DataItem~ items
        +vector~IndexOp~ ops
        +vector~DataLoop~ loops
        +vector~DataCall~ calls
        +vector~vector~int64_t~~ vectors
        +const DataCall* active
        +const ASTNode* value
        +uint64_t left
        +string bytes
    }
    class DataCall {
        +const ASTNode* node
        +vector~string_view~ loops
    }
    class EntryStep {
        +string_view name
        +const ASTNode* length
        +FunType type
        +size_t after
        +uint32_t index
        +int line
        +EN kind
        +bool open
        +bool done
        +bool skipped
    }
    class Loop {
        +const vector~ASTNode*~* body
        +size_t exit
        +size_t gotos
        +vector~size_t~ landings
        +uint32_t start
        +uint32_t cells
        +uint32_t shadow
        +int terminal
        +int block
        +bool lands
    }
    class FormatCode {
        +vector~FormatItem~ items
        +string text
        +string source
        +string error
        +uint32_t reversion
        +FormatCode(spec string_view, parsed vector~FormatItem~)
        +FormatCode(spec string_view)
        +is_from(text string_view) bool
    }
    class FormatLabel {
        +int label
        +uint32_t unit
        +uint32_t format
    }
    class FormatWalker {
        +start(code FormatCode) void
        +next() const FormatItem*
        +revert() void
    }
    class RecordWriter {
        <<abstract>>
        +take(size size_t) char*
        +position() size_t
        +length() size_t
        +move_to(position size_t) bool
        +blank(size size_t) void
        +next_record()* bool
        +end_statement()* void
        +keep_open() void
        +lacks_record(size size_t) bool
        #make_room(size size_t)* bool
        #char* mPos
        #char* mLimit
        #char* mStart
        #char* mEnd
    }
    class UnitWriter {
        +UnitWriter(out ByteStream, each_record bool, recl size_t)
        +open(stream bool) void
        +put_character(c char) bool
        +is_kept() bool
        +can_drop() bool
        +abandon() void
        +flush() void
        +take_status() IoStatus
    }
    class RecordReader {
        <<abstract>>
        +ready() bool
        +open_line() bool
        +ends_file() bool
        +status() const IoStatus&
        +position() size_t
        +is_over() bool
        +move_to(position size_t) void
        +peek(size size_t) string_view
        +take(size size_t) void
        +next_record()* void
        +keep_open() void
        +is_kept() bool
        +hit_end() bool
        #load()* bool
        #const char* mText
        #size_t mLength
        #size_t mPos
        #size_t mFixed
    }
    class UnitReader {
        +UnitReader(in ByteStream, recl size_t)
        +start(offset int64_t) void
        +begin() void
        +leave() void
        +split() void
        +split_long() void
        +offset() int64_t
        +backspace() bool
        +get() int
        +get_rest() int
        +next_line(line string) bool
        +lines() int
        +is_past_end() bool
        +set_past_end(past bool) void
    }
    class InternalReader {
        +open(data char*, size size_t, count uint64_t, array bool, content size_t, places ElementPlaces) void
    }
    class ByteStream {
        <<interface>>
        +read(to char*, size size_t) int64_t
        +write(from char*, size size_t) size_t
        +offset()* int64_t
        +seek(offset int64_t)* bool
        +seek_end() bool
        +truncate(offset int64_t) bool
        +size() int64_t
        +is_file() bool
        +keeps_whole_lines() bool
        +descriptor() int
        +close() bool
    }
    class FileStream {
        +FileStream(descriptor int, file bool)
    }
    class InputStream {
        +InputStream(in istream, session bool)
    }
    class OutputStream {
        +OutputStream(out ostream, descriptor int)
        -bool mMoves
        -bool mFile
        -bool mAppends
    }
    class SP {
        <<enumeration>>
        FILE STATUS ACCESS FORM BLANK ACTION POSITION
    }
    class UnitSpecs {
        +set(kind SP, text string_view) void
        +has(kind SP) bool
        +string_view[7] values
        +optional~int64_t~ recl
        +uint32_t given
    }
    class AN {
        <<enumeration>>
        EXIST OPENED NAMED NUMBER RECL NEXTREC NAME ACCESS SEQUENTIAL
        DIRECT FORM FORMATTED UNFORMATTED BLANK ACTION POSITION
    }
    class Inquiry {
        +number_of(kind AN) int64_t
        +text_of(kind AN) string_view
    }
    class FileBuffer {
        +FileBuffer(stream ByteStream)
        +read(offset int64_t, to char*, size size_t) int64_t
        +write(offset int64_t, from char*, size size_t) void
        +patch(offset int64_t, from char*, size size_t) void
        +fill(offset int64_t, c char, count int64_t) void
        +flush() void
        +restart(offset int64_t) void
        +truncate(offset int64_t) void
        +take_back(offset int64_t) void
        +size() int64_t
        +is_seekable() bool
        +failed() bool
        +unwritten() int64_t
        +lost() int64_t
        +take_status() IoStatus
    }
    class RawRecord {
        <<abstract>>
        +read(to char*, size size_t)* bool
        +write(from char*, size size_t)* bool
        +finish_read()* bool
        +status() const IoStatus&
    }
    class Transfer {
        +int64_t rec
        +bool has_rec
        +bool formatted
        +bool list
        +const string* format_error
    }
    class IoUnit {
        <<abstract>>
        +IoUnit(stream ByteStream, readable bool, writable bool, recl int64_t, formatted bool, direct bool)
        +is_formatted() bool
        +is_direct() bool
        +begin_read(transfer Transfer, status IoStatus) bool
        +begin_write(transfer Transfer, status IoStatus) bool
        +end_read(error IoError) void
        +end_write(failed bool) bool
        +cancel_write() void
        +take_status()* IoStatus
        +reader() RecordReader*
        +writer() RecordWriter*
        +raw() RawRecord*
        +rewind() IoStatus
        +backspace() IoStatus
        +endfile() IoStatus
        +open_at_end() IoStatus
        +flush()* void
        +finish()* IoStatus
        +close() IoStatus
        +read_character() int
        +write_character(c char) bool
        +seek(offset int64_t, whence Whence) bool
        +tell() int64_t
        +descriptor() int
        +is_busy() bool
        +recl() int64_t
        +next_record() int64_t
        +position() Position
        +string name
        +Status status
        +bool zeros
        #start_read(transfer Transfer, status IoStatus)* bool
        #start_write(transfer Transfer, status IoStatus)* bool
        #stop_read(error IoError)* void
        #stop_write(failed bool)* bool
        #drop_write() void
        #move_to_start() move_back() end_file() move_to_end()* IoStatus
        #get_byte()* int
        #put_byte(c char)* bool
        #move_to(offset int64_t)* bool
        #offset() size()* int64_t
    }
    class TextUnit {
        +TextUnit(stream ByteStream, readable bool, writable bool, each_record bool, recl int64_t)
        +keep_rest() void
        +get() int
        +next_line(line string) bool
        +lines() int
    }
    class MarkedUnit {
        +MarkedUnit(stream ByteStream, readable bool, writable bool, recl int64_t, part int64_t)
        +set_past_end() void
    }
    class DirectUnit {
        +DirectUnit(stream ByteStream, readable bool, writable bool, recl int64_t, formatted bool)
    }
    class UnitTable {
        +UnitTable(in istream, out ostream, err ostream, flush_records bool, session bool)
        +find(number int64_t) IoUnit*
        +connect(number int64_t, formatted bool, status IoStatus) IoUnit*
        +open(number int64_t, specs UnitSpecs) IoStatus
        +close(number int64_t, specs UnitSpecs) IoStatus
        +rewind(number int64_t) IoStatus
        +backspace(number int64_t) IoStatus
        +endfile(number int64_t) IoStatus
        +inquire(number int64_t) Inquiry
        +inquire(name string_view) Inquiry
        +flush(number int64_t) void
        +finish() const IoStatus&
        +input_character() int
        +next_line(line string) bool
        +input_lines() int
    }
    class InternalWriter {
        +open(data char*, size size_t, count uint64_t, places ElementPlaces) void
    }
    class IoError {
        <<enumeration>>
        NONE END_OF_FILE END_OF_RECORD OPTION_CONFLICT BAD_OPTION MISSING_OPTION
        BAD_UNIT FORMAT BAD_ACTION AFTER_END BAD_MARKER READ_VALUE READ_OVERFLOW
        RECORD_FULL SHORT_RECORD CORRUPT_FILE RECURSIVE
    }
    class IoStatus {
        +string message
        +IoError error
        +failed() bool
    }
    class IoEditor {
        <<abstract>>
        +failed() bool
        +error() IoError
        +message() const string&
        +fail(error IoError, message string) void
        +fail(status IoStatus) void
    }
    class FormatEditor~Editor~ {
        <<abstract>>
        #start_format(code FormatCode) void
        #next_descriptor() const FormatItem*
        #use_descriptor() void
        #advance(item bool) void
        #control(item FormatItem)* void
        #next_record()* void
        #wrong_item(item FormatItem, type string_view) void
    }
    class InputEditor {
        <<abstract>>
        +item(type TY, size size_t, to uint8_t*)* void
        +finish() void
        #start(in RecordReader) void
        #bad_value(text string_view, what string_view) void
    }
    class ListInput {
        +begin(in RecordReader) void
        -peek() int
        -take() void
        -start_value() bool
        -separator() void
        -finish_separator() void
        -read(type TY, size size_t, to uint8_t*) void
        -repeat(type TY) bool
        -integer logical complex text number
        -bad_value(what string_view) void
        -fail_here(message string) void
        -uint8_t[16] mValue
        -string mText
        -int32_t mRepeat
    }
    class FormatInput {
        +begin(in RecordReader, code FormatCode, zeros bool) void
        #take(width size_t, number bool, field Field) bool
        #get_real get_integer get_logical get_text
        #real_number(text string_view, digits int32_t) bool
    }
    class RawInput {
        +begin(record RawRecord*) void
    }
    class RawOutput {
        +begin(record RawRecord*) void
        +bytes(from void*, size size_t) void
    }
    class OutputEditor {
        <<abstract>>
        +integer(value int64_t, size size_t)* void
        +logical(value bool, size size_t)* void
        +real(value Real)* void
        +complex(value Complex)* void
        +text(value string_view)* void
        #start(out RecordWriter) void
        +fail_file() void
        #take(size size_t, more size_t) char*
        #fail_record(size size_t) void
    }
    class ListOutput {
        +begin(out RecordWriter) void
    }
    class FormatOutput {
        +begin(out RecordWriter, code FormatCode) void
        #descriptor() const FormatItem*
        #control(item FormatItem) void
        #next_record() void
        #move() bool
        #place(size size_t) char*
    }
    class RealEdit {
        +int32_t width
        +int32_t digits
        +int32_t exponent
        +int32_t scale
        +FD kind
        +bool plus
        +uint8_t size
    }
    class RealText {
        +RealText(value double, edit RealEdit)
        +is_valid() bool
        +size() size_t
        +put(to char*) void
    }
    class ErrorControl {
        +uint8_t* iostat
        +uint32_t iostat_size
        +uint32_t handled
    }
    class IoControl {
        +const FormatCode* format
        +int64_t unit
        +char* file
        +size_t record
        +uint64_t records
        +int64_t rec
        +ErrorControl errors
        +bool array
        +bool has_rec
        +bool formatted
    }
    class IoStatement {
        +ListOutput list
        +FormatOutput format
        +RawOutput raw_output
        +ListInput list_input
        +FormatInput input
        +RawInput raw_input
        +InternalWriter internal
        +InternalReader source
        +OutputEditor* output
        +InputEditor* reads
        +IoEditor* editor
        +IoUnit* unit
        +ErrorControl errors
    }
    class VMOptions {
        +vector~string~ arguments
        +bool trace
        +bool flush_records
        +bool session
        +uint64_t max_elements
        +uint64_t* trips
    }
    class VM {
        +VM(chunk Chunk, in istream, out ostream, err ostream, map SourceMap*, options VMOptions)
        +run() int
        +evaluate() const Slot*
        #check_exact(ip uint32_t*, top Slot*) void
        #spend(ip uint32_t*, top Slot*) void
        #spend(ip uint32_t*, trips uint64_t) void
        #element_work(size uint64_t)$ uint64_t
        #check_products(ip uint32_t*, a Factor, b Factor, m size_t, k size_t, n size_t, size size_t) void
        +reserve_storage() uint64_t
        +run_block(start uint32_t) optional~int~
        +finish() void
        +next_line(line string) bool
        +input_lines() int
        #execute~TRACE~(top Slot*) int
        #execute_main() int
        #run_handlers() bool
        #handler_unit(ip uint32_t*, at Slot*) int64_t
        #set_up() void
        #extend() void
        #recover() void
        #cancel_statement(statement IoStatement) void
        #initialize(initial InitialData) void
        #call(unit Unit, args Slot*, count size_t, ip uint32_t*) const uint32_t*
        #bind(ip uint32_t*, index uint32_t, bounds Slot*) void
        #fail(ip uint32_t*, message string) void
        #array_bound(ip uint32_t*, index uint32_t, what uint32_t, dim int64_t) int64_t
        #put_array(ip uint32_t*, index uint32_t, at Slot*) void
        #clear(unit UnitDesc) void
        #end(message string_view, status int) int
        #run_time_format(text string_view, site uint32_t) const FormatCode&
        #label_format(ip uint32_t*, unit uint32_t, label int64_t) const FormatCode&
        #begin_statement(handled uint32_t) IoControl
        #end_statement() void
        #begin_output(ip uint32_t*, handled uint32_t) void
        #end_output(ip uint32_t*) void
        #begin_input(ip uint32_t*, handled uint32_t) void
        #end_input(ip uint32_t*) void
        #io_failed(ip uint32_t*, errors ErrorControl, error IoError, message string) void
        #file_statement(ip uint32_t*, op Op, handled uint32_t) void
        #statement_unit(control IoControl, input bool, status IoStatus) IoUnit*
        #answer(ip uint32_t*, ref Ref, kind AN, size uint32_t) void
        #output_array(ip uint32_t*, index uint32_t) void
        #fill_array(ip uint32_t*) void
        #copy_array(ip uint32_t*) void
        #open_elements(ip uint32_t*) bool
        #close_elements(ip uint32_t*) void
        #next_row(ip uint32_t*) bool
        #layout(ip uint32_t*, index uint32_t) Layout
        #may_store(to uint32_t, from uint32_t) bool
        #dense_layout(array Array, address Slot) Layout
        #scatter(ip uint32_t*, index uint32_t, from Slot) void
        #open_section(ip uint32_t*, at Slot*) void
        #place_section(ip uint32_t*, at Slot*) void
        #settle_section(ip uint32_t*) void
        #cut_section(ip uint32_t*, index uint32_t, parent uint32_t, given uint32_t, at Slot*) void
        #open_list_section(ip uint32_t*, at Slot*) void
        #listed_layout(ip uint32_t*, index uint32_t) ListedLayout
        #check_vectors(ip uint32_t*) void
        #each_subscript(ip uint32_t*, vector uint32_t, from uint32_t, dim uint32_t, extent Slot, work Work) void
        #gather_listed(ip uint32_t*) void
        #copy_listed(ip uint32_t*) void
        #gather(ip uint32_t*) void
        #begin_build(ip uint32_t*) void
        #grow_build(ip uint32_t*, index uint32_t, count uint64_t) void
        #set_build_length(ip uint32_t*, index uint32_t, length uint64_t, fits bool) void
        #append_text(ip uint32_t*, text string_view) void
        #append_array(ip uint32_t*) void
        #finish_build(ip uint32_t*) void
        #too_large(ip uint32_t*, count uint64_t) void
        #reserve_trips(ip uint32_t*, limits Slot*) void
        #mark_trip(ip uint32_t*) void
        #free_trip(ip uint32_t*) void
        #fill_section(ip uint32_t*, value unsigned char*) void
        #copy_section(ip uint32_t*) void
        #open_rows(ip uint32_t*, destination Slot) void
        #copy_address(index uint32_t) Slot
        #check_extent(ip uint32_t*, index uint32_t) void
        #each_run(array Array, work Work) void
        #each_element(array Array, work Work) void
        #check_shapes(ip uint32_t*, a uint32_t, b uint32_t) void
        #make_temporary(ip uint32_t*, index uint32_t, extents span~const uint64_t~, count uint64_t, size uint64_t) void
        #produce(ip uint32_t*, at Slot*) void
        #view(ip uint32_t*, index uint32_t) View
        #open_product(ip uint32_t*, extents span~const uint64_t~, size uint64_t) unsigned char*
        #multiply(ip uint32_t*) void
        #locate(ip uint32_t*, at Slot*) void
        #reduce(ip uint32_t*, at Slot*) void
        #input_item(ip uint32_t*, ref Ref, type TY, size uint32_t) void
        #input_array(ip uint32_t*, index uint32_t) void
        -const uint32_t* mNativeIp
        -const Native* mNatives
        -Chunk mChunk
        -UnitTable mFiles
        -SystemState mSystem
        -vector~FormatCode~ mFormats
        -vector~IoStatement~ mStatements
        -IoStatement* mStatement
        -IoControl mControl
        -UnitSpecs mSpecs
        -Inquiry mInquiry
        -IoError mLastError
        -bytes mStorage
        -vector~Slot~ mStack
        -vector~Unit~ mUnits
        -vector~Ref~ mRefs
        -vector~Array~ mArrays
        -vector~ArrayDim~ mDims
        -vector~Buffer~ mBuffers
        -Unit* mUnit
        -TempText mTemps
        -Mark mElementTemps
        -Rows mRows
        -vector~Layout~ mLayouts
        -Slot mLanded
        -array~ArrayDim~ mDense
        -bool mTrace
    }
    class Unit {
        +const uint32_t* entry
        +const uint32_t* return_ip
        +Unit* caller
        +Ref* refs
        +Slot result
        +Mark temps
        +Unit* owner
        +Slot index
        +uint32_t params
        +bool active
    }
    class Array {
        +Slot address
        +uint64_t extent
        +uint64_t count
        +ArrayDim* dims
        +uint32_t size
        +uint32_t rank
        +bool text
        +bool strided
        +uint32_t list
    }
    class Layout {
        +Slot address
        +const ArrayDim* dims
        +uint64_t step
    }
    class Rows {
        +open(arrays span~Layout~, shape ArrayDim*, rank uint32_t) void
        +next() bool
        +start(array Layout) Slot
        +close() void
        +are_open() bool
        +uint64_t count
        -const ArrayDim* mShape
        -uint32_t mFirst
        -uint32_t mRank
        -uint64_t[] mNext
    }
    class ListedLayout {
        +distance(dim uint32_t, i uint64_t) Slot
        +each(work Work) void
        +Slot address
        +const ArrayDim* dims
        +uint32_t rank
        +uint32_t lists
    }
    class ElementPlaces {
        +at(i uint64_t) Slot
        +Slot address
        +const ArrayDim* dims
        +uint32_t rank
    }
    class array_layout_h {
        <<free functions>>
        +subscript_count(first int64_t, last int64_t, step int64_t) uint64_t
        +move_elements(to Layout, from Layout, shape ArrayDim*, rank uint32_t, size uint64_t) void
        +stores_apart(to Layout, to_size uint64_t, from Layout, size uint64_t, shape ArrayDim*, rank uint32_t) bool
        +gather_elements(from ListedLayout, to Slot, size uint64_t) void
        +scatter_elements(to ListedLayout, from Slot, step uint64_t, size uint64_t) void
    }
    class Disassembler {
        +Disassembler(chunk Chunk)
        +print(out ostream, from Extent) ostream
        +print_instruction(out ostream, offset size_t) size_t
    }
    main --> run_file_h : file mode
    main --> DescriptorInput : standard input
    run_file_h --> SourceFile : tokens, source map
    run_file_h --> Parser : parse
    run_file_h --> ASTPrinter : --debug-parser
    run_file_h --> Compiler : compile
    run_file_h --> Disassembler : --debug-bytecode
    run_file_h --> VM : run
    Compiler --> TransUnit : reads the units the main program reaches
    Compiler --> SymbolTable : resolves names
    Compiler --> const_fold_h : folds constants
    Compiler --> const_math_h : folds intrinsic functions
    Compiler --> intrinsics_h : finds natives, runs them for constants
    Compiler --> typing_h : result types of intrinsics
    const_math_h --> Wide : computes in
    const_fold_h --> Wide : computes in
    Scaled --> Wide : value
    ComplexOf --> Wide : parts of WideComplex
    ComplexOf --> Scaled : parts of ScaledComplex
    intrinsics_h --> Native : table
    intrinsics_h --> IF : names
    Native --> IF : function
    Native ..> NativeEnv : text, errors, state
    Native ..> Target : arguments that change
    NativeEnv --> SystemState : of a program that runs
    VM --> SystemState : owns
    SystemState --> UnitTable
    SystemState --> RandomState
    SystemState --> SignalQueue : handlers of SIGNAL and ALARM
    VM --> signal_queue_h : POLL
    system_calls_h ..> signal_queue_h : SLEEP
    DescriptorInput ..> signal_queue_h : waits for input
    ByteStream ..> signal_queue_h : waits for input
    Parser --> constant_value_h : constants with arrays
    constant_value_h ..> ConstantEnv
    constant_value_h ..> ConstantArray : elements of a PARAMETER
    Param --> ConstantArray : array, shared with the chunk
    ArrayDesc --> ConstantArray : constant
    constant_value_h ..> Compiler : one for the expression
    constant_value_h ..> VM : runs its code
    Compiler --> Evaluation : of constant_value
    Compiler --> exact_h : constants of an Evaluation
    VM --> exact_h : evaluate
    exact_h --> ExactSum : DOT_PRODUCT
    VM --> ExactSum : MATMUL in constants
    Evaluation --> ConstantEnv
    intrinsics_h ..> system_calls_h : natives
    intrinsics_h ..> calendar_h : natives
    intrinsics_h ..> special_functions_h
    system_calls_h ..> SystemState
    system_calls_h ..> IoUnit : characters, positions
    DataList --> DataCall
    VM --|> NativeEnv : implements
    VM --> intrinsics_h : NATIVE
    Disassembler --> intrinsics_h : names of natives
    Compiler --> parser_util_h : uses
    Compiler --> SourceMap : names included files
    Compiler --> Loop : open loops
    Compiler --> Elements : loops over array elements
    Compiler ..> Part : nodes of an array expression
    Compiler --> Product : functions whose value is an array
    Compiler --> Build : open array constructors
    Compiler --> Trips : open implied DOs in them
    Trips ..> TripCells : hidden cells
    VM ..> Fused : MATMUL, NORM2 and COMPLEX PRODUCT
    VM ..> View : arguments of PRODUCE
    VM --> Rows : loops over sections
    VM --> Layout : places of the arrays of a loop
    VM --> array_layout_h : overlaps, copies of sections
    VM --> ListedLayout : sections with vector subscripts
    Compiler --> array_layout_h : extents of sections
    InternalReader --> ElementPlaces : records with gaps
    InternalWriter --> ElementPlaces : records with gaps
    Elements ..> ElementCells : cursors
    VM ..> ElementCells : steps
    Compiler --> UnitState : the unit being compiled
    UnitState --> EntryStep : steps
    UnitState --> Member : names in COMMON
    Compiler --> Area : COMMON blocks and EQUIVALENCE groups
    Compiler --> StorageLayout : places in the areas
    Compiler --> Procedure : units and ENTRYs of the file
    Compiler --> Source : units used
    Compiler --> Written : variables with initial values
    Compiler ..> SharedWindow : compares values of shared storage
    Compiler --> Partial : blanks of CHARACTER elements
    Parser --> StorageLayout : checks EQUIVALENCE
    Area --> Run : initial data
    Area --> Edge : where it may be blank
    Compiler --> DataList : the DATA list being assigned
    Compiler --> Chunk : produces
    Compiler ..> compile_error : throws
    Compiler ..> constant_error : throws
    constant_error --|> compile_error
    Chunk --> Op : code
    Chunk --> ArrayDesc : arrays
    ArrayDesc --> ArrayDim : dims
    Chunk --> UnitDesc : units
    Chunk --> FunctionDesc : functions
    Chunk --> LineRun : lines
    Chunk --> Variable : variables
    Chunk --> InitialData : initials
    Chunk --> LabelTarget : labels
    Op --> OpInfo : described by
    VM --> Chunk : executes
    VM --> SourceMap : names included files
    VM --> Unit : mUnits
    VM --> Array : mArrays
    VM --> Ref : mRefs
    Unit --> Ref : dummy arguments
    Unit --> Unit : caller
    Array --> ArrayDim : dims
    VM --> IoStatement : running ones
    VM --> IoControl : of the next statement
    VM --> UnitSpecs : of the next OPEN, CLOSE or INQUIRE
    VM --> UnitTable : files and standard streams
    UnitTable --> IoUnit : by number
    UnitTable ..> UnitSpecs : reads
    UnitSpecs --> SP : which text
    IoUnit --> ByteStream : owns
    UnitTable ..> Inquiry : answers with
    Inquiry ..> AN : which result
    VM --> Inquiry : the last one
    IoUnit <|-- TextUnit
    IoUnit <|-- MarkedUnit
    IoUnit <|-- DirectUnit
    IoUnit ..> Transfer : what a statement wants
    IoUnit --> RawRecord : unformatted
    TextUnit --> UnitReader
    TextUnit --> UnitWriter
    RawRecord <|-- MarkedUnit
    MarkedUnit --> FileBuffer
    DirectUnit --> FileBuffer
    DirectUnit --> RecordReader : its own
    DirectUnit --> RecordWriter : its own
    DirectUnit --> RawRecord : its own
    FileBuffer --> ByteStream : a window of it
    IoUnit ..> IoStatus : what became of it
    ByteStream <|-- FileStream
    ByteStream <|-- InputStream
    ByteStream <|-- OutputStream
    UnitReader --> ByteStream : reads
    UnitWriter --> ByteStream : writes
    IoStatus --> IoError
    IoControl --> ErrorControl
    VM --> FormatCode : formats in variables
    IoStatement --> ListOutput
    IoStatement --> FormatOutput
    IoStatement --> FormatInput
    IoStatement --> InternalWriter
    IoStatement --> InternalReader
    IoStatement --> IoUnit : used by it, busy
    IoStatement --> ErrorControl
    IoEditor <|-- OutputEditor
    IoEditor <|-- InputEditor
    IoEditor --> IoStatus : first error
    OutputEditor <|-- ListOutput
    OutputEditor <|-- RawOutput
    InputEditor <|-- ListInput
    InputEditor <|-- RawInput
    RawOutput --> RawRecord : writes to
    RawInput --> RawRecord : reads from
    OutputEditor <|-- FormatEditor : for output
    InputEditor <|-- FormatEditor : for input
    FormatEditor <|-- FormatOutput
    FormatEditor <|-- FormatInput
    InputEditor --> RecordReader : reads from
    RecordReader <|-- UnitReader
    RecordReader <|-- InternalReader
    OutputEditor --> RecordWriter : writes to
    RecordWriter <|-- UnitWriter
    RecordWriter <|-- InternalWriter
    FormatEditor --> FormatWalker : items of the format
    FormatOutput ..> RealText : REAL fields
    RealText ..> RealEdit : descriptor
    FormatWalker --> FormatCode : walks
    FormatCode --> FormatItem : items
    FormatCode ..> format_h : parses run-time text
    Chunk --> FormatCode : formats
    Chunk --> FormatLabel : assigned labels
    VM --> arith_h : arithmetic
    VM --> Disassembler : --debug-trace
    VM --> VMOptions : options
    VM ..> execution_error : throws
    Disassembler --> Chunk : reads
    main --> Config : creates (CLI11 argv)
    main --> repl_h : interactive mode
    repl_h --> InteractiveSourceFile : appends blocks
    repl_h --> Parser : parse_block, discard_block
    repl_h --> Compiler : define_units, compile_block
    repl_h --> VM : input lines, run_block
    repl_h --> Disassembler : --debug-bytecode
    repl_h --> ASTPrinter : --debug-parser, new nodes
    Compiler --> Session : interactive (ADR-057)
    Session --> Undo : of the last block
    Undo --> Extent : of the chunk
    Chunk --> StorageMove : moves
    repl_h --> TokenDebugPrinter : --debug-tokenizer
    UnitState --> Block : branch blocks
    UnitState --> LabelDef : labels
    UnitState --> LabelRef : checked at END
    LabelDef --> LK : kind
    LabelRef --> LR : kind
    Parser --> GlobalRef : checked after parse
    Parser --> GlobalName : checked after parse
    Interface --> ASTNode : owns bodies
    Parser --> Token : consumes
    Parser --> TransUnit : produces
    Parser --> SymbolTable : fills
    Parser --> Expr : builds
    Parser --> NameInfo : resolves
    Parser --> UnitState : owns
    Parser --> typing_h : types expressions and intrinsics
    Parser --> parser_util_h : uses
    Parser --> NestingGuard : one per nesting level (MAX_NESTING)
    Parser --> Pending : operators waiting for their right operand
    Parser --> BoundCache : folded array bounds of the unit
    BoundCache --> BoundInfo
    Pending --> Expr : left operand
    ASTPrinter --> Task : stack of tasks
    Task --> PK : kind
    UnitState --> Deferred : queues END checks
    UnitState --> Construct : open IF and DO stack
    UnitState --> PendingEntry : ENTRY checks at END
    UnitState --> UK : kind
    Construct --> CK : kind
    Parser --> IOK : I/O statement kind
    Construct --> CmpStmt : appends to (non-owning)
    PendingEntry ..> Entry : non-owning
    UnitState --> PendingEquivalence : storage checks at END
    PendingEquivalence ..> Equivalence : non-owning
    Parser --> ConstEnv : implied-DO scope
    Parser --> DataRun : checks DATA lists
    Deferred --> DK : kind
    Parser ..> Folded : check_constants
    Parser --> FoldTask : nodes check_constants has to visit
    typing_h --> IntrinsicInfo : table
    IntrinsicInfo --> IR : rule
    typing_h --> SubroutineInfo : table
    SubroutineInfo --> DummyInfo : dummies
    DummyInfo --> DU : use
    Compiler ..> SubroutineInfo : checks CALLs with
    IntrinsicInfo --> FunType : fixed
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
    Symbol ..> Bound : dims (non-owning)
    Symbol ..> Param : param (non-owning, PARAMETER)
    Substring --|> ASTNode : extends
    Substring --> FunType : rtype
    StmtFunc --|> ASTNode : extends
    StmtFunc --> FunType : rtype
    Expr --> ASTNode : owns
    TokenDebugPrinter --> Token : inspects
    Token --> TT : uses
    Lexer --> Config : owns
    Lexer --> Token : produces
    Lexer --> OpenLiteral : carries across lines
    Lexer --> Squeezed : reads a statement without blanks
    Lexer --> FormatScan : reads a FORMAT specification across lines
    SourceBase --> Config : references
    SourceBase --> Token : owns
    SourceFile --|> SourceBase : extends
    SourceFile --> Lexer : uses
    SourceFile --> SourceMap : owns (INCLUDE splicing)
    SourceMap --> LineOrigin : lines
    Lexer ..> SourceMap : names included files
    Parser ..> SourceMap : names included files
    main --> SourceFile : reads (-I include paths)
    InteractiveSourceFile --|> SourceBase : extends
    InteractiveSourceFile --> Lexer : uses
    CmpStmt --|> ASTNode : extends
    Sub --|> ASTNode : extends
    Prog --|> ASTNode : extends
    If --|> ASTNode : extends
    Sub --> CmpStmt : owns
    Prog --> CmpStmt : owns
    If --> CmpStmt : owns blocks
    If --> ASTNode : conditions
    Do --|> ASTNode : extends
    Do --> CmpStmt : owns
    Do --> ASTNode : variable, first, last, step
    DoWhile --|> ASTNode : extends
    DoWhile --> CmpStmt : owns
    DoWhile --> ASTNode : condition
    ComputedGoto --|> ASTNode : extends
    ComputedGoto --> ASTNode : index
    ArithIf --|> ASTNode : extends
    ArithIf --> ASTNode : expr
    AssignLabel --|> ASTNode : extends
    AssignLabel --> Var : variable
    AltReturn --|> ASTNode : extends
    Entry --> FunType : rtype
    IndexList --|> ASTNode : extends
    Triplet --|> ASTNode : extends
    ArrayConstructor --|> ASTNode : extends
    ArrayConstructor --> ASTNode : items, length
    ArrayConstructor --> FunType : rtype
    ArrayConstructor ..> ImpliedDo : loops among the items
    IndexList ..> Triplet : subscripts of a section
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
    Implicit --> ImplicitSpec : specs
    ImplicitSpec --> FunType : type
    Repeat --|> ASTNode : extends
    ImpliedDo --|> ASTNode : extends
    ImpliedDo --> ASTNode : items, variable, first, last, step
    Bound --|> ASTNode : extends
    Bound --> ASTNode : lower, upper
    Data --> ASTNode : variables, values
    Equivalence --> ASTNode : items
    Dimension --> Bound : dimensions
    Param --> FunType : type
    Format --|> ASTNode : extends
    Format --> FormatItem : items (flat preorder)
    FormatItem --> FD : kind
    format_h --> FormatParser : uses
    format_h --> FormatItem : produces
    FormatParser --> FormatSource : rules of
    Parser --> format_h : parses FORMAT and constant formats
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
    IoStmt --|> ASTNode : extends
    IoStmt --> IoSpec : specs
    IoStmt --> ASTNode : items
    IoStmt --> Format : format (constant)
    IoSpec --> IOS : kind
    IoSpec --> ASTNode : value
    Read --|> IoStmt : extends
    Write --|> IoStmt : extends
    Print --|> IoStmt : extends
    Open --|> IoStmt : extends
    Close --|> IoStmt : extends
    Inquire --|> IoStmt : extends
    Rewind --|> IoStmt : extends
    Backspace --|> IoStmt : extends
    Endfile --|> IoStmt : extends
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
    Decl --> IndexList : sizes (of Bound)
    Decl --> ASTNode : length (non-constant CHARACTER length)
    FunType --> TY : uses
    FunType --> fun_type_h : size from default_size
    FunType --> VT : uses
```
