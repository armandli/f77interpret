# Bug Fix History

| Date | Issue | Cause | Solution | Prevention |
|------|-------|-------|----------|------------|
| 2026-12-22 | 4 lexer tests fail (`TokenNEWLINE`, `TokenEND_OF_FILE`, `CommentLineCSkipped`, `EmptySourceEOF`) | Commit 6d18948 moved EOF emission from `Lexer::tokenize()` to `Lexer::append_eof()`; tests not updated | Tests call `lex.append_eof(toks)` before asserting on EOF | When changing a public lexer contract, run `make test` and update tests in the same commit |
