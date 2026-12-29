# How values, big integers, Rats and strings are stored

A short tour of the four representations. The book has the long version, with
the history and the measurements: [Chapter 8](../book/ch/08-value.md) on
`Value`, [Chapter 9](../book/ch/09-strings.md) on strings,
[Chapter 11](../book/ch/11-numbers.md) on numbers.

Sizes are for 64-bit macOS and Linux. On Windows, on 32-bit targets and in
builds with the memory pools off, a `Value` is larger and works the same way.

## `Value`

Everything a Raku program handles is a C++ `Value` (`src/Value.h`): 32 bytes,
copied by value.

| Bytes | Field | Holds |
|---|---|---|
| 0–7 | `i` or `n` | an `Int` as a 64-bit integer, or a `Num` as a double (one shared word) |
| 8–15 | `s` | the text of a `Str`; also a type's name, or a `Pair`'s string key |
| 16–19 | `hashKind` | a secondary tag such as `Set` or `Buf`, as an index into a table of names |
| 20–23 | `t`, `pk_`, flags | the type tag, what the payload is, and one-bit flags (`readonly`, `isList`, …) |
| 24–27 | `p_` | the payload: an array, a hash, a code object, an object, a Rat's parts, … |
| 28–31 | `x_` | the cold block: rarely needed fields, null on almost every value |

- **`t` says how to read the rest.** A `Bool`, a small `Int`, a `Num` and a
  short `Str` fit in the 32 bytes and allocate nothing.
- **`p_` and `x_` are 32-bit handles, not pointers.** The blocks they name come
  from one reserved memory region (`src/BodyPool.h`), and a handle is an offset
  into it.
- **Blocks are reference-counted.** Copying a `Value` copies the 32 bytes and
  adds one to the count of each block it holds. There is no tracing garbage
  collector.
- **The cold block is copied on write.** It holds a big integer, the ends of a
  `Range`, the imaginary part of a `Complex`, enum names and the like. A write
  to a shared one copies it first.

## Big integers

An `Int` is a machine integer until it does not fit. `+`, `-` and `*` use
overflow-checked operations (`src/IntOps.h`); on overflow the result is computed
again exactly and stored as a `BigInt` in the cold block. The type is still
`Int`, and a result that fits 64 bits again goes back to the machine form.

```raku
my $m = 9223372036854775807;    # 2**63 - 1, the largest machine Int
say $m + 1;                     # 9223372036854775808
say ($m + 1).^name;             # Int
```

A `BigInt` (`src/BigInt.h`) is a sign and a list of 32-bit limbs, least
significant first, **in base 1,000,000,000**. Each limb is nine decimal digits,
so printing and parsing in base ten need no long division. The price is that operations on
bits (`+&`, `+|`, `+^`) convert to binary and back. Up to four limbs (36 digits)
are stored inside the `BigInt`; longer numbers use the heap.

The algorithm depends on the size:

| Operation | Method |
|---|---|
| Multiply, both fit 64 bits | one hardware multiply to 128 bits |
| Multiply, one is a single limb | one pass over the other |
| Multiply, the shorter under 96 limbs (about 860 digits) | schoolbook |
| Multiply, the shorter from 96 limbs | Karatsuba |
| Multiply, the shorter from 1,500 limbs (13,500 digits) | number-theoretic transform |
| Divide, both fit 128 bits | hardware division |
| Divide, the divisor up to 12 limbs, or the quotient up to 2 | long division (Knuth's algorithm D) |
| Divide, longer | by halves (Burnikel and Ziegler), on the fast multiply |
| Digits in base 2, 4, 8, 16 or 32 | read off the binary form |
| Digits in another base, and `.parse-base` | split at a power of the base, by halves |
| GCD | Euclid in registers up to 64 bits, then Lehmer in binary |

Two shortcuts sit on top. `$f *= $n` with a small `$n` updates the number in
place when nothing else holds it. `[*] 1..$n` multiplies in a balanced order
instead of from left to right.

The 128-bit steps need a compiler with a 128-bit integer. MSVC has none and
takes the general methods.

## Rats

A `Rat` is an exact fraction: two `BigInt`s, numerator and denominator, in one
80-byte payload block (`RatBody`) that copies of the value share. Decimal
literals and `Int / Int` both make Rats.

```raku
say (0.1 + 0.2).nude;           # (3 10)
say 0.1 + 0.2 == 0.3;           # True
say (6/8).nude;                 # (3 4)
```

- **Always reduced.** The parts are divided by their GCD when the `Rat` is made,
  and the sign is kept in the numerator, so equal Rats have equal parts.
- **Small ones avoid `BigInt` arithmetic.** When all the parts are under 2⁶²,
  `+ - * /` run in 128-bit machine integers (`smallRatLane` in `src/Value.cpp`).
  Everything else goes through `BigInt`.
- **The denominator is limited to 64 bits.** A result that needs more becomes a
  `Num`, rounded once to the nearest double. The program can choose otherwise
  through `$*RAT-OVERFLOW`, and `--rat=fat` makes `FatRat` the default.
- **`FatRat` has no limit.** It is the same block with a flag set, and an
  operation with a `FatRat` operand and an exact one gives a `FatRat`.
- **A `Num` operand makes the result a `Num`.**
- **A zero denominator is kept.** `1/0` is a `Rat`; turning it into a string
  throws.

```raku
my $r = 1 / 18446744073709551615;   # the denominator is 2**64 - 1
say $r.^name;                       # Rat
say ($r / 2).^name;                 # Num
say ($r.FatRat / 2).^name;          # FatRat
```

## Strings

### Storage

Text is UTF-8. The 8-byte string field (`CowStr`) has two forms, and its last
byte says which:

- **up to 7 bytes:** the text itself, inside the `Value`;
- **longer:** a handle to a shared, reference-counted body (`StrBody`).

Copying a string is therefore cheap at any length. The body is copied on write:
`$t ~= "d"` changes it in place if `$t` is its only holder, and otherwise leaves
the old text alone for the others. To keep repeated appending, prepending and
trimming from copying everything each time, a body can also be a *view*: a range
of a larger buffer with free space at its ends.

### Characters

`.chars`, `.substr` and `.index` count graphemes, what a reader sees as one
character, while the storage is bytes:

```raku
my $s = "e\x[301]";             # e and a combining acute accent
say $s.chars;                   # 1
say $s.codes;                   # 1
say $s.encode.elems;            # 2
say $s eq "\x[e9]";             # True
say "\r\n".chars;               # 1
```

`.codes` is 1 because strings are normalized to NFC, the composed form. That
happens to literals, to decoded input and to joins. A join of two normalized
strings only looks at the place where they meet. Some text is kept as it came,
such as bytes from a socket or a `.subst` result, and is normalized when it is
next joined.

MoarVM stores one number per grapheme. Raku++ works the positions out
from the UTF-8 and remembers them in the body:

- **ASCII without a carriage return:** the byte position is the character
  position. The body remembers that this holds.
- **Anything else:** the first positional operation builds a table with the byte
  offset of every grapheme, and later ones look it up.
- The number of graphemes, and whether the text is NFC, are remembered too.

A string of 7 bytes or less has no body, and is simply scanned again.

A `Buf` or `Blob` keeps its bytes in the same field, without any of the
character rules.
