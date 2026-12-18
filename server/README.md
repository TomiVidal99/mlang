# mlang — MATLAB & Octave Language Server in C

A lightweight, zero-dependency Language Server Protocol (LSP) implementation for MATLAB and Octave (`.m` files), written in C11.

## Current Features

### Architecture & Tooling
- [x] **JSON-RPC 2.0 Transport (`transport.c`):** Standard LSP framing over `stdin`/`stdout` with `Content-Length` headers.
- [x] **Lexer / Tokenizer (`tokenizer.c`):** Handles MATLAB and Octave keywords, single/double-quoted strings, transpose vs. string disambiguation (`'` vs. `'str'`), `%` / `#` line comments, `%{ ... %}` block comments, and dot-operators (`.*`, `./`, `.^`).
- [x] **Recursive-Descent & Pratt Parser (`parser.c`):** Builds an AST with 0-indexed line/column spans for functions, scripts, control flow (`if/elseif/else`, `for`, `while`), matrix/cell literals, multi-output assignments, and syntax error recovery.
- [x] **Semantic Visitor (`visitor.c`):** Scoped symbol table tracking functions, parameters, outputs, local variables, exact reference spans, dialect-aware local function ordering rules, and function doc comments (`%`, `#`, `%{ ... %}` above or below the function header).
- [x] **Dialect Configuration (`config.c`):** Configurable `octave` (default) vs. `matlab` dialect via `initializationOptions.dialect` and `workspace_set_dialect()`.
- [x] **Workspace Indexing & `addpath` Resolution (`workspace.c`):** Indexes `.m` files in the active file's workspace directory (and `rootUri`/`workspaceFolders`) plus subdirectories included via `addpath`, `genpath`, and `fullfile`, with `mtime`-validated caching and in-memory buffer precedence.
- [x] **Code Snippets (`snippets.c`):** Prefix-filtered LSP snippet catalog (`insertTextFormat: 2`) for functions (`function`, `fn`), loops (`for`, `while`), conditionals (`if`, `ifelse`, `switch`), `try`/`catch`, `classdef`, `plot`, and `fprintf`, gated on the client's `snippetSupport` capability.
- [x] **Automated Test Suite (`tests/`):** Unified Python `unittest` runner (`tests/run_tests.py`) executing both C unit test binaries and end-to-end JSON-RPC integration tests.

### Supported LSP Capabilities
- [x] **Live Diagnostics (`textDocument/publishDiagnostics`):** Syntax errors, `break`/`continue` outside loops, forward-called local functions in Octave mode, undefined identifiers (with command/path built-ins such as `addpath`, `rmpath`, `genpath`, `fullfile`, `fileparts`, `pwd`, `clear`, `clc`, `close`, `cd`, `ls`, `dir`, `which`, `help`, `doc`, `who`, and `whos` recognized), unused variables, and unassigned function outputs.
- [x] **Go to Definition (`textDocument/definition`):** Jump to variable, parameter, output, and function declarations within the active file and across reachable workspace/`addpath` `.m` files.
- [x] **Find References (`textDocument/references`):** Locate all occurrences of a symbol across the active file and reachable workspace/`addpath` `.m` files with `includeDeclaration` filtering.
- [x] **Hover Documentation (`textDocument/hover`):** Displays function signatures, doc comments (placed above or below the function header, including across workspace/`addpath` files, on both definitions and references), and variable assignment expressions in Markdown.
- [x] **Context-Aware Completion (`textDocument/completion`):** Scope-filtered local variables, local and workspace/`addpath` functions, keywords, built-in MATLAB/Octave functions, and LSP snippets, enriched with assigned values (`x = 5`), signatures, doc comments, and Markdown snippet previews.
- [x] **Document Symbols (`textDocument/documentSymbol`):** Outline view for functions and top-level script variables.

---

## Roadmap (Next Steps)

### 1. Core LSP Features
- [ ] **Rename Symbol (`textDocument/rename` & `prepareRename`):** Reuse `visitor_find_references()` to generate a `WorkspaceEdit` renaming a variable or function across all its occurrences.
- [ ] **Signature Help (`textDocument/signatureHelp`):** Trigger on `(` and `,` inside function calls to highlight the active parameter index for user-defined and built-in functions.
- [x] **Cross-File Workspace Indexing:** Scan `.m` files in the opened file's workspace directory, `rootUri`, and `addpath`/`genpath`/`fullfile` subdirectories so calling functions in other files resolves definitions, references, hover signatures, and completions across the project.
- [x] **Code Snippets (`textDocument/completion`):** Provide prefix-filtered LSP snippets for common MATLAB/Octave constructs when `completionItem.snippetSupport` is enabled.
- [ ] **Debounced Analysis (`debounceMs`):** Debounce `textDocument/didChange` diagnostics and parsing (default 200 ms, configurable via `initializationOptions.debounceMs`).
- [ ] **Incremental Document Sync (`textDocumentSync: 2`):** Apply ranged `contentChanges` in-place instead of replacing the entire buffer on every keystroke.

### 2. Parser & Language Coverage
- [ ] **Switch / Try-Catch Statements:** Add AST nodes and visitor rules for `switch / case / otherwise` and `try / catch`.
- [ ] **Anonymous Functions & Handles:** Support `@(x) x.^2` and `@func_name` function handle expressions.
- [ ] **Class Definitions (`classdef`):** Parse `properties`, `methods`, and `events` blocks for object-oriented MATLAB code.
- [ ] **Struct & Cell Indexing Chains:** Improve deep member/index tracking (e.g., `cfg.filters(1).cutoff`) and suppress false-positive "undefined identifier" warnings on struct fields.
- [ ] **Octave & Modern MATLAB Lexer Extensions:**
  - Compound assignments (`+=`, `-=`, `*=`, `/=`, `.*=`, `./=`, `^=`, `.^=`) and `++` / `--`
  - Ellipsis (`...`) line continuation comment suppression
  - Octave `#{ ... #}` block comments
  - Hex/binary literals (`0xFF`, `0b1010`) and `_` digit separators

### 3. Editor Integrations & Distribution
- [ ] **Neovim Plugin / Packaging:** Package `mlang` with an `lspconfig` / `vim.lsp.config` setup script and automated build hook.
- [ ] **VS Code Extension:** Wrap `build/mlang` in a lightweight TypeScript `vscode-languageclient` extension over `stdio` for VS Code marketplace / `.vsix` packaging.
- [ ] **Memory & Fuzz Testing:** Run AddressSanitizer (`-fsanitize=address,undefined`) in a `make sanitizers` target to verify zero leaks on malformed `.m` inputs.
