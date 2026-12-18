# 11 Module System

## 11.1 One file is one module

11.1.1 Every source file **MUST** form exactly one module.

11.1.2 A module **MUST** have a unique identity. This implementation uses the
**normalized absolute path** as that identity (backslashes become forward
slashes, `.` and `..` are folded).

11.1.3 Two files with different paths but identical contents are **two**
modules, not one.

## 11.2 Forms of import

11.2.1 An import has one of four shapes:

```vela
import std.core                      # whole module, reach it as core.map
import std.core (map, filter)        # named imports, use map directly
import std.core as c                 # alias, reach it as c.map
import "./util" as u                 # relative path
```

11.2.2 A module path has two shapes:

a) A **dotted identifier** (`std.core`): it **MUST** start with a known library
   prefix. Only `std.` is supported today, mapped to the built-in modules;
b) A **string literal** (`"./util"`): resolved as a file path, see 11.3.

11.2.3 `as` and the parenthesised form **MUST NOT** be combined.

11.2.4 A **path** import with neither `as` nor parentheses is a **flat import**:
every name the imported module exports is bound directly in this module's scope
(after `import "./util"`, `double` can be used as is). Those names are not in this
file's syntax tree, so an implementation **MUST NOT** perform undefined-name
checking on that file — a typo only fails at run time.

11.2.5 In the current implementation, `import std.core` binds the module name `core`
and also binds every export as a bare name (so both `core.map(...)` and
`map(...)` work). A named import `import std.core (map)` binds only the listed
bare names and does not bind the module name `core`.

## 11.3 Path resolution

11.3.1 A string path **MUST** be a relative path (starting with `./` or `../`)
or an absolute path.

11.3.2 A relative path **MUST** be resolved against the **directory of the file
that contains the import**, not the process working directory.

11.3.3 When the extension is omitted, the implementation **MUST** append
`.vela`.

11.3.4 When the resolved path does not exist, the result is a diagnostic:

```
RuntimeError: cannot load module './nope': file not found (base dir m)
```

## 11.4 The std modules

11.4.1 Modules with the `std.` prefix **MUST** be provided by the
implementation and are not loaded from the file system.

11.4.2 The available built-in modules are listed in chapter 16.

11.4.3 Built-in module names **MUST NOT** collide with user modules: the `std.`
prefix belongs to the implementation alone.

## 11.5 Loading modules

11.5.1 A module **MUST** be loaded exactly once. A repeated import reuses the
same definitions.

11.5.2 Loading follows the topological order of the dependency graph: a
dependency is loaded before its dependents.

11.5.3 A circular import **MUST** be detected and diagnosed:

```
RuntimeError: circular import: ./a -> ./b -> ./a
```

11.5.4 A circular import **MUST NOT** be silently accepted — that would make
definitions visible in a half-initialised state.

## 11.6 Exports

11.6.0 A module **MAY** have several `export` declarations; they **accumulate**.
A long list may be split across lines:

```vela
export read_file, write_file, remove_file, exists,
export list_dir, append_file, read_lines
```

11.6.1 `export a, b, c` declares names that are visible outside this module.

11.6.2 `export` **SHOULD** appear before the definition it exports. The current
implementation collects exports regardless of order, so a trailing `export`
works; placing it first keeps the reader's job simple.

11.6.3 A top-level definition that is not exported **MUST NOT** be usable from
another module. The current implementation does not import the name at all, so
the reference fails at run time:

```
RuntimeError: undefined name: priv
```

11.6.4 Every name in an `export` declaration **MUST** be defined in the same
module (imported names may be re-exported, 11.7.2). A name that is not defined
is a diagnostic: `export of undefined name: <name>`.

11.6.5 A module **MAY** have no `export` at all; it can then only be run as a
program (it needs a `main`).

## 11.7 Visibility inside a module

11.7.1 Every definition in a module is visible to every other definition in it,
with or without `export`.

11.7.2 An imported name **MAY** be re-exported, but that is not a transitive
import: an importer **MUST** import the modules it needs itself.

## 11.8 Scope of imports

11.8.1 `import` **MUST** appear at module top level (indent 0).

11.8.2 Names brought in by a named import enter the module's global
environment.

11.8.3 A name brought in by a named import **MUST NOT** collide with a
definition of this module. The conflict is a diagnostic:

```
TypeError: imported name conflicts with local definition: greet
             (imported from ./util)
```

11.8.4 A whole-module import introduces exactly one name: the module name, or
its alias.

## 11.9 Order of definitions inside a module

11.9.1 **Functions** in one module may refer to each other regardless of the
order they are written in:

```vela
main() = print(Str(g()))     # g is written below and can still be called

g() -> Int = 42
```

11.9.2 **Mutual recursion** therefore also works:

```vela
even(n: Int) -> Bool = if n == 0 then true else odd(n - 1)
odd(n: Int) -> Bool = if n == 0 then false else even(n - 1)
```

11.9.3 A **value** definition **MUST NOT** refer forward: a value is computed at
the moment it is defined, and the name does not exist yet.

```vela
a = b + 1        # TypeError: used before its definition: b
b = 41
```

```
TypeError: used before its definition: b (only functions may be used before
             they are defined)
```

11.9.4 A function **MUST NOT** refer to a value written **after** it. A function
body captures the environment at its definition point, and that environment only
holds the values written above it:

```vela
f() -> Int = later + 1     # TypeError: used before its definition: later
later = 41
```

11.9.5 A top-level **value** definition **MUST NOT** call a function written
below it:

```vela
a = f()                    # RuntimeError: function f is called by a value
f() -> Int = 7             #               defined above it
```

```
RuntimeError: function f is called by a value defined above it
             (move the function above that value)
```

The reason is the same as in 11.9.4: when `a = f()` runs, the environment at
`f`'s definition point has not been built yet.

11.9.6 Self-recursion is unaffected: once a function definition is complete it
may refer to itself.

11.9.7 **Why functions may and values may not**: a function body runs later, and
by the time it is called every name is already in the environment. A value is
not like that — it must be computed here and now. The line is a consequence of
evaluation order, not implementation caution.

## 11.10 Relation to the cache

11.10.1 The compile cache (12.7) applies to each module independently.

11.10.2 A cache hit **MUST NOT** change module visibility: a hit and a miss
**MUST** produce identical program behaviour.

11.10.3 The cache key **MUST** include the source file contents and **MUST NOT**
rely on the modification time alone.

11.10.4 A module's cache entry **MUST** record its dependency closure (path and
content hash of every imported module). When any dependency changes, the entry
**MUST** be treated as a miss.

11.10.5 Dependency invalidation is **transitive**: if A imports B and B imports
C, changing C also invalidates A.
