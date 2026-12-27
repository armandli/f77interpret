# Array constructors and vector subscripts

Plan for two features that ADR-059 to ADR-062 left out. gfortran 16.2 with `-std=legacy` (`-fcheck=bounds` for bounds) is the reference; the behaviour below was taken from it by about 210 probe programs. Status is on the board (`docs/memory/kanban.md`).

| Slice | Kanban item | Content | Needs |
|---|---|---|---|
| A | interp-array-constructors | `(/1,2,3/)`, `[1,2,3]` as run-time values | - |
| B | interp-constant-arrays | constructors in constant expressions, PARAMETER arrays | A |
| C | interp-vector-subscripts | `A(IS)`, `M(IS,2:3)=0` | - ; `A([1,3])` needs A, constant ones in DATA need B |

One branch per slice, in this order. C does not depend on A but for its tests, so it can go first.

Rules for all slices, as for ADR-059 to ADR-062:
- Existing programs keep their bytecode, their run time and the time to compile them. Compare Release builds.
- Nested and chained forms take linear time and do not recurse without limit (ADR-045).
- What differs from gfortran is an error with its line, never a silent wrong value.
- The suite passes under ASan and UBSan; new test programs have their `.out` from gfortran.

## Slice A: array constructors

**Done** (branch `f77i-interp-array-constructors`, ADR-063). All forms and uses below work. What differs from the text below:

- Seven opcodes, not four: `APPEND_S` for texts (cut, padded or checked), and `MARK` and `FREE_TRIP`, which free the temporaries of a trip. `BUILD` and the appending ones for texts and arrays have an operand that says whether a type is given.
- If the number of elements is constant, the array gets its memory at once; only else it doubles.
- A nested constructor is appended to the outer array unless that would change its values: `[INTEGER :: [REAL :: 1.5]]` and texts with a type get an array of their own.
- A Hollerith constant as an item: gfortran takes `[INTEGER :: 4Habcd]`; an error here, as planned.
- The same loop variable is an error only for loops of one constructor, direct nested ones included: `[(SUM([(I,I=1,3)]),I=1,2)]` is right in gfortran, too, and works. A constructor may also use the variable of a DO loop or an I/O list that is running.
- `SIZE([(NF(I),I=1,K)])` calls NF, as in gfortran, since the number is not constant.
- The bug of main in "Wrong on main today" below is an error for subscripts with a constructor in them; for variables it is as it was.

### Behaviour

- Forms: `(/ ... /)` and `[ ... ]`, not mixed. The value has rank 1 and lower bound 1.
- Items: scalars, whole arrays, sections and array expressions (their elements in array element order), other constructors, implied DOs (`[(I*I,I=1,4),9]`), nested ones too.
- Without a type all items must have the type and kind of the first: `[1,2.5]`, `[1,2_8]` and `[1,.TRUE.]` are errors. CHARACTER items must have one length: an error while compiling if the lengths are constant, else at run time.
- With a type, `[REAL :: 1,2]`, items are converted; texts are padded or cut. Types: `INTEGER`, `REAL(8)`, `REAL(KIND=8)`, `DOUBLE PRECISION`, `COMPLEX`, `LOGICAL(1)`, `CHARACTER(K)` and `CHARACTER*2`. `INTEGER*8 ::`, `REAL*8 ::`, `COMPLEX*16 ::` and `CHARACTER(*) ::` are errors there. A constant item out of the range of the type is an error.
- `[]` is an error, `[INTEGER ::]` has no elements. BOZ constants are errors; so are Hollerith constants, at which gfortran fails without a message if there is no type.
- The implied DO variable must be INTEGER, and so must its bounds. It exists in the constructor only: a variable of that name keeps its value, and a function called in an item sees the old one. The same variable in two nested loops is an error.
- Items and loop bounds are evaluated once, in source order. `SIZE([NF(1),NF(2)])` calls nothing.
- A constructor is an expression: operand, argument of all array functions and of procedures, item of output lists, format, right side of an assignment (`IB=[IB(3),IB(1)]`). It cannot be subscripted (`[1,2,3](2)`), assigned to or read into, nor be a value in DATA.
- Shapes known only at run time are checked then, also where gfortran prints garbage.

### Design

1. **Lexer.** `[` and `]` are UNKNOWN today; add `LBRACKET` and `RBRACKET`. A complex constant may start after `[`. Whatever finds the top-level `=`, `,` or `:` of a statement by counting parentheses must count brackets, too. `(/` stays two tokens: FORMAT text is taken raw, and `(/1/2,4/2/)` shows that only the parser can tell which slash ends the list.
2. **Parser.** `parse_primary` (`no_operand` has the error of today) reads both forms. The loop over binary operators must stop at a SLASH before an RPAREN. An item that starts with `(` is an implied DO by the rule of I/O lists (ADR-031). In an I/O list `(/1,2/)` must not be taken for an implied DO.
3. **AST.** `ArrayConstructor { items, rtype, typed, length }`; loops are the existing `ImpliedDo`. `operands`, `take_children`, `ast_debug_printer` and `typing` learn the node. Being an array is asked by a virtual function, as `is_triplet` is, not by a `dynamic_cast` (ADR-061 has the reason).
4. **Compiler**, new file `compiler_constructor.cpp`. A constructor is a leaf like the value of an array function (ADR-060): `element_array` gives its temporary array (rank 1), and `add_operands` puts the code that fills it before the loop, with the shared scalars, in source order. The rest of array expressions then works as it is. If the number of elements is constant, the shape goes to `ArrayDesc`, so shapes are checked while compiling and inquiries need no code.
5. **Bytecode.** One pass, no counting first, since the items may have calls:
   - `BUILD array`: begins a value with no elements;
   - `APPEND array`: takes a scalar, of the array's type, from the stack;
   - `APPEND_ARRAY array, source`: appends all elements of an array, dense or with strides (`move_elements`);
   - `BUILT array`: sets extent, count and ref.

   Nested constructors append to the outer array, without one of their own. An array expression as an item goes through `push_array`. The implied DO is a loop of ordinary opcodes with hidden cells for variable and count (trip count as for DO); the compiler maps the name to the cell while it compiles the items.
6. **Memory.** The array grows by doubling and lives until the statement ends. Temporary arrays and texts made by the items of one trip must be freed after the trip; else `[(SUM(M(I,:)+1),I=1,N)]` needs memory for N of them.

### Risks

- An item inside a loop must be computed anew in each trip. Array expressions hoist shared scalars, sections and `PRODUCE` before *their* loop; these must stay inside the trip.
- `BUILD` inside `BUILD` (a constructor in a function call in an item): the state belongs to the array, not to the VM.
- Statement functions, `needs_polls` (compiled twice) and the REPL, which forgets nodes with each block.

### Tests

`constructor_test.cpp`; programs `array_constructors.f` (all types, item kinds, uses) and `constructor_order.f` (order and number of calls). Errors: every rejected form above. Random programs against gfortran: nested loops, mixed items, constructors in array expressions and functions.

### Done when

The forms above match gfortran, `Fortran 90 array constructors (/ ... /) are not supported` is gone, and an assignment of a constructor with 1000 items from a loop is no slower than its DO loop.

## Slice B: constant arrays

**Done** (branch `f77i-interp-constant-arrays`, ADR-064). All forms and uses below work. What differs from the text below:

- No hidden storage (design 4). The bytes of the elements that the parser computed are shared with the chunk, and the VM reads them where they are. So there is no copy to fill, and an array that is only folded is not in the chunk at all.
- As an actual argument the whole array or a section of it is copied at each call, and an element is passed as a scalar PARAMETER is: a procedure that changes it changes the copy. `CALL T(NP(2),2)`, which reads beyond the element, is a run-time error.
- `NP(4)` is a syntax error where a constant is needed, and a run-time error elsewhere, as for other arrays.
- Limits: 65535 elements for a value that is computed as an array, as in gfortran, and `SIZE([(I,I=1,70000)])` works; a scalar for all elements of an array of up to 67108864 bytes.
- INTEGER values that do not fit are errors also as elements (`PARAMETER (NP=[2147483647,2]+1)`, where gfortran wraps). In executable statements `SUM([2147483647,1])` still wraps, as it does with variables, while gfortran reports it.
- `DATA (K(SUM([(I,I=1,2)])),I=1,3)/.../`, one name for both loops, is an error; gfortran takes it.
- Chains of 8000: in a file and in one block of the REPL. A block for each PARAMETER is quadratic there for scalars, too, because of the symbol table (ADR-037); tested with 300.

### Behaviour

- Constructors in constant expressions: `PARAMETER (N=SUM([4,5,6]))`, `PARAMETER (N=SUM([(I,I=1,100)]))`, `REAL Q(SIZE([1,2,3]))`, CHARACTER lengths, KIND arguments.
- PARAMETER arrays: declared before the PARAMETER statement (`INTEGER NP(3)`, then `PARAMETER (NP=[4,5,6])`). The value is an array of that shape (`RESHAPE([1,2,3,4],[2,2])` too), or a scalar for all elements. It is converted; texts are padded or cut. Another shape is an error. Today every such PARAMETER is an error.
- `NP`, `NP(K)`, `NP(3:1:-2)`, `CP(2)(1:2)` wherever an array, element or section may be read. With constant subscripts they are constants: bounds, other PARAMETERs, KIND, DATA values (`DATA Q/NP(1),NP(2)/`; the whole `NP` there is an error).
- Assigning to it or an element, reading into it, DATA for it, COMMON and EQUIVALENCE are errors. As an actual argument it is treated as a scalar PARAMETER is.
- `NP(4)` beyond the bounds is an error.

### Design

1. `constant_value` (ADR-062) computes the expressions as soon as the compiler knows constructors. An implied DO variable of a constructor must not count as a variable that makes the expression non-constant.
2. `Param::known` holds one `ConstantValue`; an array value needs a type, a shape and the bytes of the elements, kept once, not one `ConstantValue` per element.
3. The parser folds `NP(2)` where it folds a scalar PARAMETER (`parser_const.cpp`), without running a VM, so that chains stay linear.
4. The compiler gives a PARAMETER array that is used with a run-time subscript or as a whole hidden storage, filled when the program is loaded; one that is only folded costs nothing.
5. INTEGER overflow is an error, as in ADR-062: `SUM([2147483647,1])`, which wraps in gfortran.
6. Limit: 65535 elements (ADR-062). gfortran accepts `PARAMETER (N=SIZE([(I,I=1,70000)]))`; find out where its limit is, and keep a clear message.

### Tests

`constant_constructors.f`, `parameter_arrays.f`; chains of 8000 PARAMETER arrays, each using the one before, forward and in the REPL.

## Slice C: vector subscripts

**Done** (branch `f77i-interp-vector-subscripts`, ADR-065). All forms and uses below work, also with PARAMETER arrays and in constant expressions. What differs from the text below:

- The order: gfortran evaluates vectors, scalar subscripts and substring bounds of a section together, in the order of its dimensions, after the triplets of all sections; not the vectors before `SECTION`. So `SECTION_LIST` takes the place of `SECTION_AT`, and `SECTION` is there only if there are triplets.
- No snapshot of a variable: `A(IS)+F(1)` reads `IS` and `A` after F has run, `A(IS+1)` keeps the values of `IS+1`. `SECTION_LIST` therefore only sets the shape; the offsets are computed when the elements are copied or stored.
- A REAL vector is converted to INTEGER*8, one of any INTEGER kind is read as it is.
- READ walks the lists itself (`ListedLayout::each`). `ElementPlaces` does not know them: it is for internal files, which must not have a vector.
- The same value twice in a constant subscript of a target, `A([1,1])=0`, `A([(1,I=1,2)])=0`, is an error, as in gfortran; from variables, and from a PARAMETER array alone, the last value stays. So it does if the constant subscripts of the statement take more than 65536 trips of loops to compute, which the VM counts (branch `f77i-vector-subscript-findings`; before, an estimate that missed loops with functions or outer loop variables in their bounds).
- An assignment between sections with different numbers of elements is an error at run time, also with vectors (`IA(IS)=IA(1:K)`); gfortran reports it only without them.
- A vector in an implied DO of DATA works if it does not depend on the loops. gfortran takes `(Q([1,3]),I=1,1)`, rejects `(Q([1,3],I),I=1,2)`, and stores values in wrong elements if the vector is a PARAMETER array.
- `SIZE` of a section with elements does not check its subscripts; gfortran does if it computes them. The subscripts of a section without elements are checked from the last dimension on to one that is empty.
- The same bytecode: but for array numbers, storage offsets and the size of the storage in programs with a RESHAPE in a scalar subscript whose SHAPE argument is computed by MATMUL, a reduction with DIM, TRANSFER without SIZE, or with bounds from functions (ADR-065). If a statement has two compile errors, the other one may be reported first.
- What else differs from gfortran is listed in ADR-065.

### Behaviour

- A subscript that is an INTEGER or REAL (truncated) array expression of rank 1: `A(IS)`, `A(IS+1)`, `M(IS,JS)`, `M(3:1:-1,IS)`, `A(PACK(IS,IS.GT.1))`, `A(MAXLOC(A))`, `C(IS)(2:3)`. Each gives one dimension with its number of elements. LOGICAL, or rank 2, is an error.
- As a value: in all array expressions, functions, reductions, inquiries and output lists.
- As a target: `A(IS)=B`, `A(IS)=0`, `M(IS,[1,4])=0`, `C(IS)(2:2)='z'`. If an element occurs twice, the last value stays.
- The subscripts are read before anything is stored: `IB(IB)=IB*10`, `A([2,1])=A([1,2])`, `READ(CI,*) IB(IB)`.
- Order: right side, then the vector subscripts of the target, then its scalar subscripts. `SIZE(A([NF(2),NF(3)]))` calls nothing.
- Every subscript is checked, on both sides.
- As an actual argument, of a procedure or an intrinsic subroutine (`CALL RANDOM_NUMBER(X(IS))`): a copy that is not copied back.
- READ stores in the elements. After an error the elements read so far are set and the others unchanged; gfortran stores garbage in the others.
- An internal file with a vector subscript is an error, and so is one in EQUIVALENCE. DATA takes constant ones: `DATA Q([3,1])/1,2/`. Inside an implied DO of DATA gfortran rejects `Q([I,I+2])`; an error here, too.
- `IS_CONTIGUOUS(A(IS))` is `.TRUE.`

### Wrong on main today, to fix first

A vector subscript is an error in most places, but the inquiries take it for a scalar one: `SHAPE(M(IB,:))` prints `4` instead of `3 4`, `SIZEOF(A(IS))` prints 4 instead of 12, and `SIZE(M(IB,:),2)` is an error. `check_subscript` is not called for them. If slice C is not done soon, make these errors on their own.

### Design

1. **Compiler.** In `compiler_section.cpp` a subscript is a triplet, a vector or a scalar; `describe_section`, `push_section`, `push_section_place` and their `finish_` functions tell them apart. A reference with a vector is a section even without a triplet (`is_section`). The vector is stored in a temporary INTEGER*8 array by `push_array`, before `SECTION`, which gives the snapshot of the subscripts.
2. **Bytecode.** A new opcode `SECTION_LIST` for sections with a vector; `SECTION` and `SECTION_AT` stay as they are, and so does the code of all sections without one. It checks all subscripts and turns each into a byte offset, one list per vector dimension: memory is the sum of the extents, not their product.
3. **Reading.** The section is gathered into a dense temporary array at once, and everything after that sees an array without gaps. No loop (`Rows`, `NEXT_ELEMENTS`) learns about lists, so array expressions keep their speed.
4. **Storing.** The values always land in a temporary array first and are then scattered through the lists in array element order. That is right for every overlap and for elements that occur twice; `stores_apart` is not asked.
5. **READ.** `ElementPlaces` finds an element through the lists, so that items go straight to their places.
6. **Arguments.** Copy as `(A(1:3))` today, without `SCATTER`.
7. **DATA.** The compiler expands it to elements, as sections.

Not chosen: rows with a list of offsets in the loops (one more test per row or element in every array expression, for the gain of one copy); a table with the address of each element (8 bytes for every element of the product); rewriting to DO loops (no snapshot of the subscripts, hidden variables in the tree).

### Risks

- Freed too early: the lists of a target must live until the scatter, past calls in the right side.
- `S(IS)` in the REPL and in statement functions; a function name with an array as an argument, `F(IS)`, must not be taken for a section.
- Assumed-size arrays: subscripts are checked against the actual argument, as for sections.

### Tests

`vector_subscript_test.cpp`; programs `vector_subscripts.f` and `vector_targets.f`. Random assignments against a model of the memory, with duplicate subscripts and overlaps, as for ADR-061; malformed programs.

### Done when

The forms above match gfortran, the README no longer lists vector subscripts as missing, and programs without them have the same bytecode.

## Not in this plan

WHERE and FORALL, ALLOCATABLE, POINTER, functions of the user with array values, NAMELIST, `INTEGER, PARAMETER :: N(3)=[1,2,3]` and other Fortran 90 declarations, arrays as arguments of statement functions.
