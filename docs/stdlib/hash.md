## hash

```console
vela> import std.hash
vela> print(Str(hash.sha256("abc")))
ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
```

### md5(s: Str) -> Str
MD5 of the string.

```console
vela> import std.hash
vela> print(Str(hash.md5("abc")))
900150983cd24fb0d6963f7d28e17f72
```

### crc32(s: Str) -> Int
32-bit checksum.

```console
vela> import std.hash
vela> print(Str(hash.crc32("abc")))
891568578
```

### sha256_file(path: Str) -> Ok(Str) | Err(Str)
SHA-256 of the file contents.

    hash.sha256_file("a.bin")       # Ok("…")

---
