## Tokenizer Roadmap (Missing MATLAB & Octave Tokens)

### Operators & Punctuation
- [ ] **Compound assignment (Octave):** `+=`, `-=`, `*=`, `/=`, `\=`, `.*=`, `./=`, `.\=`, `^=`, `.^=`, `&=`, `|=`
- [ ] **Increment / Decrement (Octave):** `++`, `--`
- [ ] **Conjugate vs. Non-conjugate Transpose:** Separate `TOKEN_CTRANSPOSE` (`'`) from `TOKEN_TRANSPOSE` (`.'`)
- [ ] **Shell escape (MATLAB):** `!` at the start of a statement (distinct from Octave's logical NOT `!`)

### Comments & Line Continuations
- [ ] **Ellipsis (`...`) line continuation:** Consume trailing comments on the same line and suppress the following `\n`
- [ ] **Octave block comments:** `#{ ... #}` (in addition to `%{ ... %}`)

### Keywords
- [ ] **Modern MATLAB OOP & validation:** `arguments`, `enumeration`
- [ ] **Parallel computing (MATLAB):** `parfor`, `spmd`
- [ ] **Exception & cleanup blocks (Octave):** `unwind_protect`, `unwind_protect_cleanup`, `end_unwind_protect`, `end_try_catch`
- [ ] **Boolean literals:** `true`, `false`

### Literals & Parser-Assisted Context
- [ ] **Hexadecimal & binary literals (MATLAB R2019b+):** `0x...`, `0b...`, and `_` digit separators (e.g., `1_000_000`)
- [ ] **Whitespace-sensitive unary signs:** Distinguishing `[1 -2]` (two elements) from `[1 - 2]` (subtraction) inside matrix brackets
- [ ] **Command-style syntax:** Unquoted string arguments (e.g., `hold on`, `grid off`, `clear all`)
