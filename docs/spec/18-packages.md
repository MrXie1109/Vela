# 18 Packages

There is no central registry. A package is a git repository, and the repository
path is the package's identity. Versions live in the repository itself, not in an
index somebody else maintains.

---

## 18.1 Terms

| Term | Meaning |
| --- | --- |
| **import path** | `host/owner/repo`, e.g. `github.com/acme/json`. Doubles as the package identifier |
| **repository** | A git repository whose root holds `vela.json` |
| **package** | The Vela sources in that repository, plus the native artifacts built from it |
| **lock file** | `vela.lock`, pins the exact commit of every resolved package |
| **environment** | The user-level directories and settings under `~/.vela` |

---

## 18.2 Repository equals package

18.2.1 One repository **MUST** contain exactly one package.

18.2.2 The repository root **MUST** contain `vela.json`. A repository without it is
not a package and **MUST** be rejected at install time.

18.2.3 A package consists of `.vela` sources and, optionally, C sources. **Compiled
binaries MUST NOT be committed to the repository** — no `.so`, `.dll`, `.dylib`,
`.o`, or `.a`. A repository containing them is rejected.

18.2.4 The import path **MUST** be the repository path without scheme or `.git`
suffix: `github.com/acme/json`.

---

## 18.3 `vela.json`

Fixed name, fixed location, JSON object, UTF-8, no comments (JSON has none).

```json
{
  "name": "github.com/acme/json",
  "version": "0.3.1",
  "entry": "src/json.vela",
  "description": "JSON parse and render",
  "dependencies": {
    "github.com/acme/util": { "tag": "^1.2.0" }
  },
  "native": {
    "sources": ["c/fast.c"],
    "include": ["c"],
    "defines": ["VELA_JSON_FAST=1"],
    "links": ["m"]
  }
}
```

| Field | Type | Required | Meaning |
| --- | --- | --- | --- |
| `name` | string | yes | Import path. **MUST** equal the repository path character for character |
| `version` | string | yes | Semantic version, §4 |
| `entry` | string | yes | File loaded by `import "<name>"`. Relative to the repository root |
| `description` | string | no | One line, shown by `vela list` |
| `dependencies` | object | no | §5 |
| `native` | object | no | §6 |

18.3.1 Unknown top-level fields are an error. Typos must not be silently ignored.

18.3.2 `name` is verified strictly: a fork that keeps the old name is rejected
rather than silently accepted under a different identity. Publishing a fork
requires editing the field, which is the intended friction.

18.3.3 `entry` **MUST** resolve inside the repository. Escaping the package root is
an error.

---

## 18.4 Versions

18.4.1 `version` in `vela.json` is the **only** authority on a package's version.

18.4.2 Tag names carry no meaning. A tag matching `v*` is treated as an *index
entry* — a commit worth reading — and nothing more. Tags that do not match `v*`
are ignored entirely.

18.4.3 The candidate set for a package is: every `v*` tag, plus the default branch
head. For each candidate the implementation reads `vela.json` at that commit and
takes `version` from it.

18.4.4 A `version` **MUST** match `MAJOR.MINOR.PATCH`, optionally followed by a
pre-release suffix (`-rc1`). Pre-release versions are excluded from constraint
solving unless a dependency names them exactly.

18.4.5 A tag whose name disagrees with `vela.json` at that commit is **not** an
error. The JSON wins; the tag was never more than a pointer.

18.4.6 Two candidates declaring the same `version` is an error: the repository is
ambiguous and **MUST** be reported, not resolved by picking one.

---

## 18.5 Dependencies

18.5.1 Form:

```json
"dependencies": {
  "github.com/acme/util":  { "tag": "^1.2.0" },
  "github.com/acme/mathx": { "rev": "9b3f0c2d4e5f..." },
  "../local":              { "path": "../local" }
}
```

Exactly one of `tag`, `rev`, `path` per dependency.

18.5.2 **Transitive dependencies participate.** The `dependencies` object of every
resolved package is collected and solved together with the root project's. A
package's own dependencies are what it declares; there is no separate
"dev-dependencies".

18.5.3 Constraint syntax (`tag`):

| Form | Meaning |
| --- | --- |
| `"1.2.0"` | `^1.2.0` — at least 1.2.0, below 2.0.0 |
| `"^1.2.0"` | at least 1.2.0, below 2.0.0 |
| `"~1.2.0"` | at least 1.2.0, below 1.3.0 |
| `">=1.2.0"`, `">1.2.0"`, `"<2.0.0"`, `"<=2.0.0"` | as written |
| `"=1.2.0"` | exactly 1.2.0 |
| `"*"` | any version |
| `">=1.2.0 <2.0.0"` | space-separated terms are conjunctive |

18.5.4 `rev` pins a commit and bypasses solving for that package. `path` is a local
directory, used as is, never fetched, and recorded in the lock without a commit.

18.5.5 Solving is **minimal version selection**: for each package, choose the lowest
version satisfying every constraint, then freeze it. There is no backtracking and
no optimisation objective — the result is a function of the lock file and the
declarations, not of solve order.

18.5.6 A conflict is reported with the full chain: which package required what, all
the way back to the root. "no version satisfies" alone is not an acceptable
diagnostic.

18.5.7 Flat resolution: one version per import path for the whole build. Multiple
versions of the same package are not representable. The language registers ADT
constructors globally (`70_dup_ctor`), so two versions of one package would
collide on names rather than stay isolated.

---

## 18.6 Native code

18.6.1 The repository holds C sources and the declaration, never the binary (§2.3).

18.6.2 Two ways to obtain the binary, tried in order:

a) **release** — download a prebuilt artifact published with the repository;
b) **sources** — compile locally.

Both may be declared; a failed release download falls back to compiling.

```json
"native": {
  "release": {
    "assets": {
      "windows-x64": { "url": "https://github.com/acme/json/releases/download/v0.3.1/json-windows-x64.dll" },
      "linux-x64":   { "url": "https://github.com/acme/json/releases/download/v0.3.1/libjson-linux-x64.so" }
    }
  },
  "sources": ["c/fast.c"],
  "include": ["c"],
  "defines": ["VELA_JSON_FAST=1"],
  "links": ["m"]
}
```

18.6.3 Platform keys are `<os>-<arch>`: `windows-x64`, `linux-x64`, `linux-arm64`,
`darwin-arm64`, `darwin-x64`.

18.6.4 `release` entries carry an optional `sha256`. When present it **MUST** match
the download or the artifact is discarded. When absent the download is accepted —
`rev` pinning already makes the URL immutable.

18.6.5 The compile command is generated by Vela from the structured fields. A
`native` block **MUST NOT** carry a raw command line or arbitrary compiler flags;
`install` never executes text supplied by a package.

18.6.6 Artifacts are stored in the user cache, keyed by
`(import path, commit, platform, hash of include/vela.h)`. A changed ABI header
invalidates every cached artifact.

18.6.7 A package with `native` and neither a usable `release` entry nor a working C
compiler fails installation with a message naming what is missing. Pure-Vela
packages are unaffected.

---

## 18.7 Module resolution inside a package

18.7.1 `import "<host>/<path>"` resolves to `vela_modules/<host>/<path>/<entry>`.

18.7.2 `import "./x"` and `import "../x"` resolve relative to the importing file and
**MUST NOT** escape the package root. Escaping is a diagnostic, not a warning.

18.7.3 Native artifacts are referenced with a new prefix:

```vela
fast(x: Int) -> Int = extern "pkg:native" "vela_fast"
```

`pkg:<lib>` resolves to the cached artifact of the **current** package. The
existing `vela:` prefix keeps its meaning (next to the executable); the two do
not overlap.

---

## 18.8 Environment

18.8.1 `vela env` prints the effective settings; `vela env -w KEY=VALUE` writes;
`vela env -u KEY` removes. Settings persist in `~/.vela/env.json`.

18.8.2 The first `vela` command that needs them creates:

```
~/.vela/
  env.json
  mirror.json
  cache/git/<host>/<owner>/<repo>/<commit>/
  build/<host>/<owner>/<repo>/<commit>/<platform>/libvela_<name>.{so,dll,dylib}
  bin/
```

18.8.3 Recognised keys:

| Key | Default | Meaning |
| --- | --- | --- |
| `VELA_HOME` | `~/.vela` | root of everything below |
| `VELA_CACHE` | `$VELA_HOME/cache` | fetched git trees |
| `VELA_BUILD` | `$VELA_HOME/build` | compiled native artifacts |
| `VELA_MODULES` | `<project>/vela_modules` | installed packages (relative to the project) |
| `VELA_CC` | `cc` / `gcc` | C compiler |
| `VELA_OFFLINE` | `0` | when `1`, no network access is attempted |
| `VELA_MIRROR` | unset | preferred git mirror endpoint, §9 |

18.8.4 Writes to `VELA_MODULES` are per project; everything else is per user.

---

## 18.9 Sources and mirrors

18.9.1 Import paths map to clone URLs by scheme addition only:

```
github.com/acme/json  ->  https://github.com/acme/json.git
gitlab.com/x/y        ->  https://gitlab.com/x/y.git
```

No host is privileged. A path already ending in `.git` is used unchanged.

18.9.2 A mirror endpoint rewrites the host prefix, not the path:

```
vela env -w VELA_MIRROR=https://mirror.example.com/git
github.com/acme/json  ->  https://mirror.example.com/git/github.com/acme/json.git
```

18.9.3 When `VELA_MIRROR` is unset, Vela may probe a built-in candidate list once
per day, keep the lowest-latency endpoint in `~/.vela/mirror.json`, and use it for
subsequent fetches. Probing **MUST NOT** change package identity: `name`
verification always compares against the canonical path, never the mirror path.

18.9.4 Mirrors serve fetches only. Metadata, resolution and the lock file are
computed from the package's own content.

---

## 18.10 Lock file

`vela.lock`, next to `vela.json`, committed to version control.

```json
{
  "version": 1,
  "packages": [
    {
      "name": "github.com/acme/util",
      "version": "1.2.4",
      "source": "git+https://github.com/acme/util.git",
      "commit": "9b3f0c2d4e5f6071...",
      "deps": []
    }
  ]
}
```

18.10.1 `commit` is a full 40-character hash. Git verifies object integrity, so no
separate checksum is stored.

18.10.2 `vela install` with a lock file installs exactly what it pins and **MUST NOT**
re-solve.

18.10.3 A lock file that disagrees with `vela.json` (a dependency added or removed by
hand) is an error naming the difference, not a silent re-solve. `vela update`
performs the re-solve.

18.10.4 Package order in the array is stable and sorted by `name`, so the file diffs
cleanly.

---

## 18.11 Command line

Subcommands are bare words, peer to the existing `lex` / `repl` / `help`.

```
vela                                 interactive session
vela <file.vela>                     run a file
vela lex <file.vela>                 dump the token stream
vela env [-w KEY=VALUE | -u KEY]     show or change the environment
vela init [name]                     write vela.json for a new package
vela add <import-path>[@constraint]  add a dependency, solve, fetch
vela remove <import-path>            drop a dependency
vela install                         install exactly what vela.lock pins
vela update [import-path...]         re-solve and rewrite the lock
vela list                            resolved packages and versions
vela tree                            dependency tree
vela vendor                          copy dependencies into vela_modules/
vela verify                          check the package against this document
vela --version                       print version
```

18.11.1 `--explain` and `--no-cache` keep working from any position.

18.11.2 The first argument matching a subcommand name is the subcommand; a file with
a colliding name is named explicitly (`vela ./init.vela`).

18.11.3 Usage errors exit `2` on stderr. Runtime failures (network, solve conflict,
validation) exit `1` through the normal diagnostic path. Success exits `0`.

18.11.4 Package subcommands do not forward arguments to a script.

---

## 18.12 Install layout

```
<project>/
  vela.json
  vela.lock
  vela_modules/
    github.com/acme/json/
    github.com/acme/util/
```

18.12.1 Flat, one directory per import path, one version per import path.

18.12.2 `vela_modules/` is generated and should be ignored by version control;
`vela vendor` exists for the cases where it must be committed anyway.

---

## 18.13 Known limits

| Limit | Consequence | Why accepted |
| --- | --- | --- |
| Repository deleted or made private | New machines cannot install; existing caches still work | Inherent to having no registry |
| Private repositories | Rely on the user's own git credentials | No self-built auth system |
| Renamed repository | `name` no longer matches, install refused | That is the case worth catching |
| No monorepo sub-packages | One repository, one package | Single manifest at the root keeps the rule simple |
| JSON has no comments | Field semantics live in this document | Consistent with having no toolchain |
