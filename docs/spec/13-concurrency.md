# 13 Concurrency and Parallelism

## 13.1 What kind of chapter this is

13.1.1 This chapter states **permissions**, not **obligations**. An
implementation **MAY** be entirely sequential, as long as observable behaviour
conforms to chapter 8.

13.1.2 Every clause here therefore reduces to one sentence: **parallelising this
way does not change the result**.

13.1.3 User code **MUST NOT** depend on "these two things certainly run in
parallel" or "certainly run in sequence". The only order that can be relied on
is the one expressed by the prefix `*` (8.5a).

## 13.2 Immutability is what makes parallelism possible

13.2.1 Because values are immutable (8.2.1), two bodies reading the same value
**MUST NOT** race.

13.2.2 Because an environment entry never changes what it points at after
creation (only the value of an emit binding is "will have a value"), two bodies
sharing one environment **MUST NOT** race.

13.2.3 The only mutable implementation state is the body queue and the I/O
queue; they **MUST** be synchronised internally and **MUST NOT** be visible to
users. A body (12.5.1) shares nothing when it is handed over, so apart from the
queues no lock **MUST** be needed.

## 13.3 What may run in parallel

13.3.1 Two bindings in one block **MAY** be evaluated in parallel when neither
is in the other's dependency set (9.6.1). The implementation **MAY** first run a
body in place for a while (12.5.2) and never hand it out if it finishes there.

13.3.2 The shards of a `for` **MAY** be evaluated in parallel (12.5.5).

13.3.3 The right-hand side of an emit binding **MAY** be evaluated on another
thread (9.2.4).

13.3.4 The arguments of a call **MAY** be evaluated in parallel — but
because 8.11.1 requires left-to-right evaluation, the implementation **MUST**
keep observable side effects of arguments in left-to-right order. In practice
only pure arguments genuinely run concurrently.

## 13.4 Consistency requirements

13.4.1 **Same result**: the value produced in parallel **MUST** equal the value
produced sequentially.

13.4.2 **Same order**: the results of `for` shards **MUST** be stitched back in
element order.

13.4.3 **Same standard output**: the order of `print` **MUST** match submission
order (14.4.4).

13.4.4 **Same diagnostics**: when a program aborts, the diagnostic **MUST** be
the same as in the sequential run.

13.4.5 An implementation that satisfies 13.4.1–13.4.4 **MUST NOT** change any
observable behaviour by running in parallel.

A `for` long enough to be sharded still produces the sequential sum:

```console
vela> import std.core
vela> core.sum(for i in [1..10000] => i * i)
= 333383335000
```

## 13.5 When sharding does not happen

13.5.1 A `for` whose first shard finishes within the probe budget **MAY** stay
serial (12.5.5.1).

13.5.2 A `for` over few elements **MAY** stay serial: the probe finishes in time
and the rest is never split.

13.5.3 A `for` with an accumulator **MUST** run serially (12.5.5.4), because the
accumulation depends on order.

13.5.4 A `for` with several `in` clauses **MUST** run serially (12.5.5.3).

## 13.6 Blocking classes

13.6.1 An implementation **MUST** label every builtin function with one of the
following classes. The label is a statement of fact about the host-language
implementation, not a prediction about user code (12.5.2.3):

| Class | Meaning |
|---|---|
| `Fast` | returns without waiting, small constant work |
| `Linear` | work proportional to input size, still no waiting |
| `Slow` | **may hold the thread**: sleep, file, network |
| `Unknown` | not determined |

13.6.2 The label answers exactly one question: does this builtin hand the thread
over? When a call would enter a `Slow` builtin, the implementation **MUST** hand
the current slice over before making the call, so that one `sleep` cannot
stretch a 5 millisecond budget into a joke (12.5.2.6b).

13.6.3 Whether a `for` is worth sharding **MUST** be measured at run time
(12.5.5.1). It **MUST NOT** be predicted at compile time.

13.6.4 An implementation **MUST NOT** use these labels to judge whether user
code is fast or slow. The only runtime measurement that decides sharding is the
probe of 12.5.5.1.

13.6.5 An implementation **MUST NOT** require users to write any parallelism
annotation. This language has none.

## 13.7 Debugging a parallel program

13.7.1 Because declaration order is not execution order (0.2.2), a call stack in
a debugger does **not** reflect causal order.

13.7.2 The way to observe **whether** parallelism happened is the `binds`, `for`
and `navis` counters of `--explain` (12.6.2). There is no reliable way to
observe **which two** bindings ran in parallel — the `deps` set is not required
to be printed (12.6.2a).

> This is a design cost, not an oversight: bindings are evaluated on separate
> bodies, and recording "who depends on whom" would require keeping pointers to
> strings alive across stack frames that migrate between threads, which is where
> dangling memory comes from.

13.7.3 An implementation **SHOULD** guarantee that, for the same program and the
same input, the **counting** fields of `--explain` (`binds`, `for`, `navis`,
`code`) are stable. Measured values such as the `slice` duration, `live` and
`cache` **MAY** differ from run to run.

## 13.8 Global Barrier `syncwall`

13.8.1 `syncwall` is an expression evaluating to `nil`. It waits until every
previously launched body finishes or reaches a barrier, and until all submitted
IO/external tasks complete, before later code continues. Waiting implementations
MUST help advance the queue to avoid single-nauta deadlock. See 12.5.7.
