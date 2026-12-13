# 2 Normative References

The clauses of the following documents become clauses of this document by
reference. For dated references only the named edition applies; for undated
references the latest edition applies.

2.1 **The Unicode Consortium. The Unicode Standard.**
Used for identifier normalization in 5.2 and for full-width character recognition
in 5.8.

2.2 **RFC 3629. UTF-8, a transformation format of ISO 10646.**
Used for source file encoding in 5.1.

2.3 **IEEE 754-2019. Standard for Floating-Point Arithmetic.**
Used for the semantics of `Float` in 7.3. Vela's `Float` is IEEE 754 binary64
(double precision).

2.4 **ISO/IEC 9899 (the C language standard), clause 7.20.**
Used for the clock semantics of the `time` module in 16.5 — the host clock is
chosen by the implementation, and this document only requires that it does not go
backwards (see 16.5.1).
