# 12 Evaluation Model

## 12.1 Environments

12.1.1 An **environment** maps names to values and forms a chain: each
environment has a parent reference to the enclosing one.

12.1.2 Lookup starts at the current environment and walks outward along the
parent chain; the first match wins (9.5.3).

12.1.3 Creating an environment **MUST NOT** copy the parent's contents. An
implementation **SHOULD** use a chained structure.

12.1.4 An entry in an environment **MAY** hold an unready value (14.2.1). Lookup
**MUST** resolve it before returning, unless the purpose of the lookup is to
record a dependency (12.6.1).

## 12.2 Frames

12.2.1 The evaluation state of one function call is recorded in a **frame**,
which holds at least the current code position and the current environment.

12.2.2 A frame **MUST** record the **operand-stack baseline** it was entered
with. On return the operand stack **MUST** be restored to that baseline (12.3.4).

12.2.3 **Every** place that creates a frame **MUST** set the baseline. The list:
a function call, a tail call (the frame is reused, the baseline stays), and the
entry point of a block compiled into its own executable body.

> Missing one of these breaks the stack: the baseline defaults to 0, the return
> then empties the whole operand stack, and intermediate values the caller had
> pushed (the scrutinee of a `match`, arguments already evaluated for a
> multi-argument call) are gone. The symptom is a segfault or an unbalanced
> stack, far away from the real fault.

12.2.4 A frame **MUST NOT** own values — values live on the stack or in an
environment. A frame is only a coordinate.

## 12.3 Tail calls

12.3.1 A call is in **tail position** exactly when its result is returned
directly as the value of the current function, with no other operation in
between.

12.3.2 Tail positions are: the last expression of a function body whose return
annotation is not `Nil`, the last expression of each `if` branch, the last
expression of each `match` arm body, and the last expression of a block with no
trailing binding.

12.3.3 A call in tail position **MUST** reuse the current frame and **MUST NOT**
push a new one.

12.3.4 Reusing a frame **MUST NOT** update the stack baseline: the return goes
back to the baseline of the **original** function.

> This is not just an optimisation. The scrutinee of a `match` stays on the
> operand stack and is popped by cleanup instructions that follow the arm body;
> when the body is a tail call it returns directly and those cleanups never run.
> Returning to the baseline is therefore the only thing that keeps the stack
> from growing on every iteration.

12.3.5 Tail recursion therefore **MUST** use O(1) stack space.

12.3.6 A function annotated `-> Nil` does **not** take the value of its last
expression: that expression is still evaluated (its side effects are kept), but
the value is discarded and the function returns `nil`; appending an extra `nil`
is unnecessary. The last expression is therefore not a tail position, and a
call in it MUST NOT reuse the current frame as a tail call.

In the REPL, which runs one definition or expression per line:

```console
vela> count(n: Int, acc: Int) -> Int = if n == 0 then acc else count(n - 1, acc + 1)  # tail call
count = fn(Int, Int) -> Int
vela> count(20000, 0)
= 20000
```

## 12.4 Executable bodies and the work pool

12.4.1 An implementation **MAY** keep a work pool. Its size is up to the
implementation and **SHOULD** relate to the number of available processors.

12.4.2 Emit bindings (9.2.4) and multi-argument calls **MAY** be queued and run
asynchronously.

12.4.3 Submitting work to the queue **MUST NOT** change the observable result of
the program.

12.4.4 An executable body **MUST NOT** wait for other bodies on the queue; that
would deadlock itself.

## 12.5 Executable bodies and scheduling

### 12.5.1 Terms

- **navis** (software thread): a suspendable, resumable execution. It owns its
  operand stack and frame stack, can be interrupted at any point, and later
  continues from the break point.
- **nauta** (hardware thread): a real OS thread that does the work. One nauta
  holds at most one navis at a time.

An implementation **MUST** have at most one main nauta plus a number of
secondary nautas.

### 12.5.2 The 5 millisecond rule (no checking required)

12.5.2.1 A nauta holds one navis for at most **5 milliseconds**.

12.5.2.2 On timeout the navis **MUST** go back to the queue and the nauta takes
the next one. When the abandoned body is picked up again it continues from the
break point and **MUST NOT** recompute work already done.

12.5.2.3 Five milliseconds is an upper bound on **how long one body may keep a
nauta**; it is **not** a threshold for "is this worth running in parallel". An
implementation **MUST NOT** introduce static cost analysis, sampling profiles,
or any compile-time speed prediction to decide parallelism.

> The two things are routinely confused. Five milliseconds answers "how long may
> one body hold a nauta before yielding"; it buys **fairness** (no starvation).
> The degree of parallelism follows from the actual amount of work — something
> that finishes quickly finishes inside its own slice and is never handed out.
>
> Static prediction never worked on this language: the cost table of the
> tree-walking engine was never filled in, so everything was judged "unknown →
> slow" and even two-element loops were sharded.

12.5.2.3a Blocking operations (12.5.2.6) are **not** bound by the 5 milliseconds
— they do not consume CPU and suspend the body immediately when started.

12.5.2.4 The time check **MUST NOT** run per instruction. An implementation
**MUST** amortise it with an instruction counter and consult the clock every N
instructions.

12.5.2.5 A nauta that picks a body up **MUST NOT** hand it a fresh 5 millisecond
budget: the body spends what is left of the current slice. Otherwise nested
suspension points would stack budgets.

12.5.2.6 **Two parallel paths.** An implementation **MUST** distinguish:

a) **Computational**: work that occupies the CPU, preempted according to the
   slices of 12.5.2.
b) **Blocking**: work that waits on the outside (I/O, sleep, network); the body
   suspends **immediately** when started, spends no slice, and is queued again
   when the underlying operation is ready.

12.5.2.7 User code **MUST NOT** need to tell the two apart. The language
**MUST NOT** ask users to annotate "this part is compute, that part is I/O".

### 12.5.3 Handover

12.5.3.1 Handing a body over **MUST** be a single pointer operation: unlink it
from the queue and attach it to another nauta. Its stack **MUST NOT** be copied.

12.5.3.2 Bodies share no mutable data, so no lock **MUST** be needed except for
the queues themselves.

12.5.3.3 The queues **MUST** be lock-free multi-producer/multi-consumer
structures.

### 12.5.4 Where parallelism comes from

12.5.4.1 Parallelism comes from **concurrent argument evaluation** (8.11.1):
several arguments each become their own executable body.

12.5.4.2 The 5 millisecond rule **does not create** parallelism. It does two
things: it keeps a long-running body from starving the others, and it removes
the need for static analysis.

12.5.4.3 The number of bodies **MUST NOT** be capped. A body is not a thread;
it is a struct plus a stack.

### 12.5.5 Sharding a `for`

12.5.5.1 A `for` **MAY** be sharded on one criterion only: let the current nauta
run shard 0 first; if it takes longer than 5 milliseconds, split the rest.

12.5.5.2 Sharding **MUST** be even: with n elements and c shards,

```
per   = n / c
extra = n % c
lo(i) = i * per + min(i, extra)
hi(i) = (i + 1) * per + min(i + 1, extra)
```

Shard i handles `[lo(i), hi(i))`. This split **MUST NOT** produce empty shards
or out-of-range bounds.

12.5.5.3 A `for` with several `in` clauses (the zip shape) is **not** sharded:
each round fetches the next element from several sources at once, and the shard
boundaries cannot be aligned.

12.5.5.4 A `for` with an accumulator (`acc =`) is **not** sharded; set/map
comprehensions are evaluated as accumulator forms (8.9a.6) and are **not**
sharded either.

### 12.5.6 Giving up the slice early: `yield`

12.5.6.1 `yield` is an **expression** evaluating to `nil`. It relinquishes whatever
remains of the current 5 millisecond slice (12.5.2.1) and nothing else.

12.5.6.2 It **MUST NOT** change what the program computes. Code following it runs
as usual; a `for` whose body yields still produces exactly one result per element;
bindings, order and errors are unaffected.

12.5.6.3 It is an expression with value `nil` and may appear in any expression
position; evaluating it first gives up the remaining slice, then continues with
`nil`. A block whose last expression is `yield` produces `nil`.

12.5.6.4 It is **not** a coroutine primitive: no value is passed in or out, no
state machine is generated, and it does not create a suspension point that user
code can observe through the language. There is no way to wait on a `yield`.

12.5.6.5 When the body is picked up again it **MUST** receive a fresh slice. That
is the whole observable effect: the current slice ends where the statement is.

12.5.6.6 If no other body is runnable at that moment, the implementation **MUST
NOT** pay for a queue round trip. Deferring and immediately resuming the same
body costs a full handover (12.5.3) and, measurably, about a millisecond; a loop
that yields every iteration would then take a thousand times longer than the work
it contains. In that case the implementation **MUST** end the slice in place and
continue, which is the same semantics at O(1).

12.5.6.7 `yield` inside a body that is currently blocked (12.5.2.6 b) has no
meaning: a blocked body is already not holding a slice.

12.5.6.8 Code outside the language — the C body of an external function
(14.4) — **MUST** be able to ask the same question and to perform the same
handover: whether the current slice has expired, and giving back what is left of
it. Both carry the meaning of 12.5.6.1 through 12.5.6.6, and an implementation
**MUST** expose them through the host/foreign ABI. Calling either from a thread
that holds no body (12.5.2.6 b) **MUST** be a safe no-op.

> `yield` exists because a slice is a *budget*, and the programmer sometimes
> knows the work better than the clock does — a chunk that is deliberately long,
> or a loop that is really a wait in disguise ("spin until the flag flips"). It
> is not a performance hint to sprinkle over code: 12.5.2 already bounds every
> body, so correctness never depends on it.

### 12.5.7 Global Barrier: `syncwall`

12.5.7.1 `syncwall` is an expression evaluating to `nil`. When evaluated, the
current body enters a global barrier: every other body (navis) launched before it
must finish or also reach `syncwall`, and all submitted ordered/parallel IO and
blocking external tasks must complete before code after the barrier continues.

12.5.7.2 While waiting, the current nauta may execute queued bodies so a single
thread cannot deadlock on its own queue; bodies reaching `syncwall` together are
released by the waiting count.

## 12.6 Observability

12.6.1 The implementation **MUST** record, for each binding, the names of the
other bindings in the same block that were read while evaluating it — the
binding's **dependency set** (9.6.1).

12.6.2 With the option `--explain`, the implementation **MUST** write the
following to standard error:

| Field | Content | Requirement |
|---|---|---|
| `binds` | emit bindings and join bindings | must |
| `for` | loops, sharded loops, shards, serial loops | must |
| `navis` | bodies created, completed, suspended | must |
| `slice` | slices run, average duration, cap | must |
| `nauta` | worker threads and peak concurrency | must |
| `code` | instructions and functions | must |
| `live` | number of live values | must |
| `cache` | cache hits | should |
| `io` | file I/O submitted and completed (printed even when 0) | must |
| `wall` | wall-clock time of the main flow, in milliseconds | must |

> `io` **MUST** always be printed, even when it is 0 — "there was no I/O" and
> "there was I/O but it was not counted" are different things, and without the
> line they cannot be told apart.
>
> `wall` and the sum of the `nauta` slice times are **not** the same thing: the
> latter is total CPU time across threads and can be several times larger than
> the wall clock when the program is parallel. Printing both is what makes it
> visible whether parallelism actually happened.

12.6.2a `deps` (the dependency set of every binding) is **not required**.
Bindings are evaluated on separate bodies, and recording dependencies would
require keeping pointers to strings inside stack frames that migrate between
threads — which is where dangling memory comes from. **Incomplete is better than
wrong**, so this field may be absent, and when absent its section is not
printed.

> The claim in 13.7.2 that `deps` shows causality is therefore downgraded: the
> `binds`/`for`/`navis` counters in `--explain` still prove "parallelism
> happened", but they **cannot** prove "these two specific bindings ran in
> parallel".

12.6.3 `--explain` **MUST NOT** change the standard output of the program
(1.3.3).

12.6.4 The **presence** of the fields above is a requirement; their exact
format is up to the implementation. Fields not listed in the table (such as
`load`) may exist but **MUST NOT** be printed by default.

12.6.5 The value of `live` **SHOULD** return to its baseline when the program
ends; steady growth indicates a leak.

## 12.7 Compilation cache

12.7.1 An implementation **MAY** cache compilation artefacts.

12.7.2 The cache key **MUST** include a hash of the source contents. It
**MUST NOT** rely on the path or modification time alone.

12.7.3 A cache entry **MUST** carry a format version and a compiler version.
Any mismatch **MUST** be treated as a miss.

12.7.4 The cache **MUST** be validated for integrity and bounds. A corrupt,
truncated or version-mismatched entry **MUST** be treated as a miss and
recompiled; it **MUST NOT** raise an error, crash, or produce a wrong result.

12.7.5 When the cache is not writable (insufficient permissions and the like),
the implementation **MUST** degrade to running without it.

12.7.6 A cache hit and a cache miss **MUST** behave identically (11.9.2).
