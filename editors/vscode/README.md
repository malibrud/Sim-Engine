# VS Code support

Syntax highlighting for the three file kinds:

| Language | Files | Scope |
|---|---|---|
| SE model | `.se` | `source.se` |
| SE sim | `.sim` | `source.se.sim` |
| SE settings | `.settings` | `source.se.settings` |

Verbatim C++ (method bodies, helpers, `declarations` blocks and `native` type
text, [§11](../../SPECIFICATION.md#11-verbatim-c-regions)) is coloured by VS
Code's own C++ grammar. This grammar only decides where each region starts and
ends. Inside a method body or a helper, the accessor prefixes (`state.`,
`next.`, `prev.`, `der.`, `in.`, `out.`, `param.`, `var.`) and the builtins
(`sim.`, `log.`) get a colour of their own, so the node's names stand apart
from plain C++.

## Install

```powershell
.\editors\vscode\install.ps1
```

This links this folder into `%USERPROFILE%\.vscode\extensions` and registers
it, so VS Code loads the grammar straight from the repository. After you edit
a grammar, run **Developer: Reload Window** to see the change. There is
nothing to build.

To remove it, run the script with `-Uninstall`. Don't uninstall it from VS
Code's Extensions view: VS Code would delete the extension's folder, and that
folder is a link into this repository.

## Working on the grammar

- **Developer: Inspect Editor Tokens and Scopes** shows the scopes under the
  cursor.
- `syntaxes/se.tmLanguage.json` holds the shared pieces as well (comments,
  strings, expressions, paths, bindings, record and log bodies). The `.sim`
  and `.settings` grammars include them as `source.se#name`.
- `tests/run.ps1` fails when a reserved word in `src/lexer.cpp`, or a
  contextual word in its own list, is missing from the grammar. When the parser
  learns a contextual word, add it to that list.

The language name is still undecided. When it is decided, run
`install.ps1 -Uninstall` first, while the script still knows the old ID. Then
rename the IDs, the scopes and the extension in `package.json` and the three
grammars, and run `install.ps1` again.
