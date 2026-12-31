# NativeCall — calling C from Raku++

`is native` calls a C function directly. This page is about how that works in
Raku++, what you need installed (nothing), and what behaves differently from
Rakudo.

```raku
use NativeCall;
sub strlen(Str --> size_t) is native {*}
sub hypot(num64, num64 --> num64) is native {*}

say strlen("hello");     # 5
say hypot(3e0, 4e0);     # 5
```

Neither name is deliberate decoration: **Raku has no `strlen` and no `hypot`**
— the language spells the first `.chars`, and has no second at all — so both
lines are already evidence. Drop the `is native` and you get `Undefined routine
'strlen'`, not an answer from somewhere else. Beware of testing with `sqrt` or
`abs`, which *are* Raku builtins and so print the same thing either way; see
[Proving a call really reached C](#proving-a-call-really-reached-c).

Every example on this page is run on **both engines** — the `rakupp` in this
repository and Rakudo — and produces the same output on each. That check is the
point, not a formality: running examples only on the permissive engine is how a
page teaching syntax ends up teaching something that does not travel.

---

## Do I need to install libffi first?

**No.** Nothing to download, nothing to configure, and nothing new is linked
into the binary.

Raku++ ships as one portable executable with no third-party dependencies, and
that property is worth keeping, so libffi is neither linked at build time nor
vendored into the tree. It is looked up at *run* time with `dlopen`, the same
way the TLS layer finds OpenSSL. If it is there, the FFI uses it. If it is not,
NativeCall still works for most signatures and says so plainly for the rest.

Ask the binary what it found:

```sh
rakupp --ffi-info
```

```
libffi: libffi.dylib (abi 1)
```

In practice it is already on the machine:

| Platform | Where it comes from |
|---|---|
| macOS | `/usr/lib/libffi.dylib`, part of the OS |
| Linux | `libffi.so.8`, pulled in by glib/GTK, Python, and much else — present on essentially every desktop and server image |
| Windows | usually **absent**; NativeCall runs on the fallback path below, so its limits are Windows' everyday limits |
| WebAssembly ([rakujs](../../rakujs)) | absent by construction — there is no shared library to open |

If you are on a stripped container and want the full FFI, install the runtime
package your distribution already builds (`libffi8` on Debian/Ubuntu, `libffi`
on Fedora/Arch, `brew install libffi` on macOS if you want a newer one), or
point Raku++ at a specific copy:

```sh
RAKUPP_FFI=/opt/lib/libffi.so.8 rakupp myprogram.raku
```

### What happens when there is no libffi

**Not everything keeps working — be clear-eyed about this.** The fallback is a
narrower FFI, not a transparent substitute.

Calls go through a fixed prototype that hands sixteen integer and eight
floating-point arguments to the platform ABI and lets it place them. That is
correct for a large majority of real C signatures: pointers, `Str`, integers of
every width, `num64`, `CArray`, `CStruct` and `CUnion` handles, `is rw`
out-parameters, `nativecast`, `cglobal` and synchronous callbacks all behave
exactly as they do with libffi. Most programs genuinely will not notice.

Five things it cannot do, and each **throws at the point of the call** rather
than computing the wrong answer:

| | |
|---|---|
| a `num32` argument or return | a real C `float` cannot be placed by the fixed prototype |
| a variadic signature (`*@args`) | needs `ffi_prep_cif_var` to tell the ABI where `...` begins |
| more than 16 integer or 8 float arguments | the prototype is that wide and no wider. Sixteen because the Win32 API goes past eight — `CreateWindowExW` takes twelve, `CreateFontW` fourteen |
| any floating-point argument, on Windows x64 | that ABI assigns argument registers by *position*, not by bank: a `double` is read from `XMM2` only if it is the third argument. The fixed prototype can only place floats after its integers, so it would call with the value in the wrong place. SysV-AMD64 and AArch64 have independent banks, and are fine |
| more than 64 **distinct** callbacks in one program | the trampoline pool holds 64 |

**On 32-bit x86 (i386) the fallback is exact.** There every argument goes on
the stack, in order, at its own width, so instead of a register prototype the
call lays out cdecl's stack words itself: `num32` arguments and returns,
variadic calls and up to 128 bytes of arguments all work without libffi. What
is left of the table is the 64-callback pool, and more than 128 bytes of
arguments.

```
$ RAKUPP_FFI=0 rakupp ldexpf.raku
NativeCall: a num32 argument needs libffi, which is not available (disabled by RAKUPP_FFI)
  in block <unit> at ldexpf.raku line 3
      3 | say ldexpf(3e0, 2);

$ RAKUPP_FFI=0 rakupp printf.raku
NativeCall: a variadic native call needs libffi, which is not available (disabled by RAKUPP_FFI)
  in block <unit> at printf.raku line 3
      3 | printf("%d\n", 42);
```

The failure is a normal Raku exception, so it is catchable — a module that wants
to adapt can `try` the fast path and pick another route. But it is a *runtime*
failure at the first such call, not something the compiler warns about up front,
so a program that only hits the path on an unusual branch will only fail there.
If your program needs any of the five, treat libffi as a requirement and check
`rakupp --ffi-info` in your install steps.

`RAKUPP_FFI=0` forces this path on purpose, which is how to exercise it
locally: `RAKUPP_FFI=0 rakupp t/run.raku` runs the suite on the fallback. CI
runs the suite once, with libffi as it finds it, so the fallback is not covered
there — worth knowing if you are changing the marshalling.

---

## Does it work compiled, or only interpreted?

**Both, from the same code.** `rakupp --exe` transpiles your program to C++ and
links it against the same runtime, and the generated call site goes through the
same marshaller the interpreter uses. There is one implementation, so there is
one behaviour.

```sh
rakupp prog.raku                 # interpreted
rakupp --exe -o prog prog.raku   # compiled to a standalone binary
./prog                           # same answers
```

`--bundle` and `--aot` produce standalone binaries that tree-walk the program,
so they behave exactly like the interpreter here.

Two things to know about the compiled binary:

- **It looks for libffi at *its* runtime, not yours.** A binary built on a
  machine with libffi and run on one without it takes the fallback path, with
  the same error messages. Nothing is baked in at compile time.
- **A few shapes make `--exe` fall back to bundling** — `is native(&lib-sub)`,
  a library name computed by an expression, `is rw` out-parameters, and
  buffer/`CArray` parameters that need copy-back. The compiler says so and
  produces a bundled binary instead of a transpiled one; the program still runs
  and still gives the right answers, just at interpreter speed.

---

## Variadics

Variadic C functions are the easiest thing in an FFI to get quietly wrong, so
they are worth their own section.

C's `...` is not a formality. On the SysV-AMD64 ABI a variadic argument goes in
a register but the callee is told how many; on the Apple ARM64 ABI it goes on
the **stack** while a fixed argument in the same position would go in a
register. A caller that does not know which arguments are variadic cannot place
them, and the failure is silent — you get a number, it is just the wrong one.
`snprintf($buf, 16, "%d", 42)` used to yield `"0"` here, with no error.

Raku++ spells it with a **slurpy marking the position where C's `...` begins** —
the same spelling Rakudo uses, and verified against it:

```raku
use NativeCall;
sub snprintf(Buf, size_t, Str, *@args --> int32) is native {*}

my $buf = buf8.allocate(64);
my $n = snprintf($buf, 64, "%s scored %d at %.1f%%", "Ada", 97, 99.5e0);
say $buf.decode('latin-1').substr(0, $n);   # Ada scored 97 at 99.5%
```

```raku
use NativeCall;
sub printf(Str, *@args --> int32) is native {*}
printf("%d bottles of %s\n", 99, "beer");   # 99 bottles of beer
```

The parameters you declare are the fixed ones; everything you pass beyond them
is variadic and is typed from the value itself, following C's default argument
promotions:

| You pass | C receives |
|---|---|
| `Int` | a 64-bit integer |
| `Num` / `Rat` | `double` — never a bare `float`, exactly as C promotes |
| `Str` | `char*` |
| `Buf` / `Blob` / `Pointer` / `CArray` | the pointer |

That promotion table is the reason `%.1f` works above without you saying
anything: a float argument to a variadic function *is* a `double` in C, and
Raku++ passes one.

Two practical notes:

- **It is portable.** Rakudo reads a trailing slurpy the same way
  (`NativeCall.rakumod` sets a `variadic` flag from it), and produces
  byte-identical output for every variadic example on this page. Until
  2026-08-02 Raku++ did not — it placed `...` arguments in registers and
  answered `"0"` — so this is a parity fix, not an extension.
- **It needs libffi** (specifically `ffi_prep_cif_var`). On the fallback path a
  variadic signature throws, as shown above.

This is what makes `curl_easy_setopt`, `printf`-family functions, `open(2)` with
a mode, and `ioctl` reachable at all.

---

## How a call is made

1. **Resolve.** The library is `dlopen`ed — the name as written, then the
   platform-decorated forms (`libfoo.so`, `libfoo.dylib`) — and the symbol
   `dlsym`ed. Both are cached on the sub, because the `dlopen` candidate scan
   is by far the most expensive part of a first call (~67 µs) and would
   otherwise be paid on every one.
2. **Marshal.** Each argument is converted once, at its *declared* width, into
   a slot libffi reads directly.
3. **Describe.** The signature is turned into a libffi call interface, prepared
   once per sub and reused — with `ffi_prep_cif_var` when the signature is
   variadic, which is what teaches the ABI where `...` begins.
4. **Call**, then box the return: a pointer becomes a live `Pointer`/`CArray`, a
   `Str` return is read as a C string, a narrow integer is truncated and
   sign-extended to its declared width, `is rw` out-parameters and mutated
   buffers are copied back to the caller's variables.

The cost of going through libffi rather than calling blind is about **20 ns per
crossing** — 106 ms against 100 ms for 300 000 calls of `abs`, best of ten on
arm64, 2026-09-07, where the bare loop is 24 ms. A crossing costs about 275 ns
end to end, so libffi is under a tenth of it, which is why there is one code
path rather than a fast one and a general one.

### Type map

| Raku | C | Bytes |
|---|---|---|
| `int8` `uint8` `byte` | `int8_t` `uint8_t` | 1 |
| `bool` | `bool` | 1 |
| `int16` `uint16` | `int16_t` `uint16_t` | 2 |
| `int32` `uint32` | `int32_t` `uint32_t` | 4 |
| `int` `int64` `long` `size_t` `ssize_t` | 64-bit integer | 8 |
| `num32` | `float` | 4 |
| `num` `num64` | `double` | 8 |
| `Str` | `char*` | pointer |
| `Buf` / `Blob` | the bytes, copied back after the call | pointer |
| `Pointer` `Pointer[T]` `CArray[T]` | the pointer | pointer |
| `array[T]`, given a native array such as `my num64 @a` | its elements; what C writes there is in the array | pointer |
| `Pointer[void]` | C's `void *` — a pointer at nothing in particular | pointer |
| a `repr('CStruct')` / `CPointer` / `CUnion` class | a pointer to it | pointer |
| `&callback (…)` | a C function pointer | pointer |

`nativesizeof` answers from this same table, including for your own classes:

```raku
use NativeCall;
say nativesizeof(int);         # 8
say nativesizeof(bool);        # 1

class TimeVal is repr('CStruct') { has int64 $.sec; has int64 $.usec; }
say nativesizeof(TimeVal);     # 16  — the struct's real laid-out size
```

---

## Your declaration is a promise nothing can check

A C library exports addresses, not types. Nothing — not Raku++, not Rakudo, not
any FFI in any language — can compare what you declared against the real
prototype, because that information does not exist at run time. A wrong
declaration therefore does not fail: it produces a plausible answer.

The `abs` family is the classic trap, because C has one name per *type*:

```raku
use NativeCall;
sub abs(num64 --> num64) is native {*}   # WRONG — C's abs is int abs(int)
say abs(-3.34e0);   # -3.34
say abs(-99.5e0);   # -99.5
say abs(7.25e0);    #  7.25
```

Every answer is the argument, unchanged — and that is the tell. libffi put the
`num64` in the first *floating-point* register, but `int abs(int)` reads the
first *integer* register (holding something unrelated) and returns an int in the
integer return register. The floating-point return register is never written, so
it still contains what we passed. The call really happened; we asked the wrong
question and got our own input back.

Rakudo prints exactly the same three lines for the same declaration, so this is
not an implementation quirk to work around — it is what an FFI is.

The fix is to declare what C actually declares:

```raku
use NativeCall;
sub fabs(num64 --> num64) is native {*}
sub abs(int32 --> int32)  is native {*}

say fabs(-3.34e0);   # 3.34
say abs(-3);         # 3
```

Two habits that catch this early:

- **Read the prototype, not the name.** `abs`/`labs`/`llabs`/`fabs`/`fabsf` are
  five different functions; so are `strtol`/`strtod`/`strtof`. A name that
  "obviously" takes a number usually takes one specific width of one specific
  kind.
- **Turn the trace on** (`RAKUPP_FFI_TRACE=1`, below). A return that echoes an
  argument, or an integer return where you expected a float, shows up
  immediately:

```
[ffi] abs(-3.34) -> -3.34
```

---

## Structs, unions and pointers

`is repr('CStruct')` lays fields out with natural alignment; `.new` allocates
zeroed native memory, and field reads and writes go to that memory, so a C
function can fill it in:

```raku
use NativeCall;
class TimeVal is repr('CStruct') { has int64 $.sec is rw; has int64 $.usec is rw; }
sub gettimeofday(TimeVal, Pointer --> int32) is native {*}

my $tv = TimeVal.new;
gettimeofday($tv, Pointer);
say $tv.sec > 1_700_000_000;   # True
```

A struct-typed field declared with `HAS` is **inlined** rather than pointed at —
C's `struct Inner in;` beside `has`'s `struct Inner *in;`. The accessor hands
back a view onto the outer struct's own bytes, so writing through it writes
there:

```raku
use NativeCall;
class TimeVal is repr('CStruct') { has int64 $.sec is rw; has int64 $.usec is rw; }
class Span    is repr('CStruct') { HAS TimeVal $.from; HAS TimeVal $.to; }

my $s = Span.new;
$s.from.sec = 100;
$s.to.sec   = 200;
say nativesizeof(Span);   # 32 — two structs back to back, not two pointers
```

`is repr('CUnion')` overlays every field at offset 0 and is as wide as its
widest member:

```raku
use NativeCall;
class Word is repr('CUnion') { has uint16 $.half is rw; has uint8 $.lo is rw; }
my $w = Word.new(half => 0x1234);
say $w.lo.fmt('%#x');       # 0x34 on a little-endian machine
say nativesizeof(Word);     # 2
```

Also available: `CArray[T]` (element read/write, with in-place mutation copied
back), `Pointer[T]` with `.deref`, `nativecast`, `cglobal`, and `is rw`
out-parameters marshalled as `T*` — including the `sqlite3**` shape where C
wants somewhere to *write* a pointer.

A native array goes to C without a `CArray` in between, when the parameter is
an `array[T]`:

```raku
use NativeCall;
sub memcpy(array[num64], array[num64], size_t) is native {*}

my num64 @from = 1.5e0, 2.5e0;
my num64 @to   = 0e0, 0e0;
memcpy(@to, @from, 16);
say @to;                    # [1.5 2.5]
```

An array of `int`, `int64`, `num` or `num64` is not copied as long as Raku++
keeps it packed, however long it is. One of another type is copied there and
back.

A struct passed to C is passed **as a pointer**, which is what Rakudo does too.

---

## Callbacks

Hand a `Callable` to C and it becomes a real C function pointer, built with
`ffi_closure`. The parameters are typed from your block's own signature, so a
declared `Pointer` arrives as a live `Pointer` and a declared `num64` as a
number:

```raku
use NativeCall;
sub qsort(CArray[int32], size_t, size_t, &cmp (Pointer, Pointer --> int32)) is native {*}

my $a = CArray[int32].new(5, 2, 8, 1, 9);
qsort($a, 5, 4, -> Pointer $x, Pointer $y {
    nativecast(CArray[int32], $x)[0] <=> nativecast(CArray[int32], $y)[0]
});
say (^5).map({ $a[$_] }).join(',');   # 1,2,5,8,9
```

There is no limit on arity or on how many distinct callbacks a program creates,
and the return value is typed rather than forced through an integer.

The callback must fire **during** the native call — `qsort`, `bsearch`, an
iteration callback. A callback that C stores and fires later from a thread of
its own has no Raku scope to run in; that is detected and the callback is
ignored with a warning on stderr, rather than run anyway.

---

## Not supported

- **C structs passed or returned by value.** Rakudo cannot express this either
  — its NativeCall maps a `CStruct` to one type code with no by-value variant —
  so adding it here would mean inventing syntax rather than matching an existing
  spelling, and that is not settled yet (see
  [dev/plans/LIBFFI-PLAN.md](../dev/plans/LIBFFI-PLAN.md) §6). A return of up to
  8 bytes can be declared `int64` and unpacked by hand.
- **Callbacks fired from a thread the C library owns** (see above).

---

### Where Raku++ is more permissive

Rakudo checks a native signature at compile time and refuses what it cannot map;
Raku++ accepts more and converts at the call. Five differences reproduce on
these two lines apiece:

| declaration | Raku++ | Rakudo |
|---|---|---|
| `sub isalpha(int32 --> bool)` | returns a `Bool` | returns an `Int` |
| `sub toupper(char --> char)` | runs | `Invalid typename 'char'` |
| `sub abs(Int --> Int)` | runs | `Not an accepted NativeCall type` |
| `abs(-3.7e0)` against an `int32` parameter | coerces, answers 3 | `Calling abs(Num) will never work` |
| `strlen(12345)` against a `Str` parameter | coerces, answers 5 | `Calling strlen(Int) will never work` |

`char`, `long32`, `longlong`, `ulong`, `ulonglong`, `uint`, `Int`, `Num` and
`Bool` are all accepted as native spellings here. Raku++ also does not require
`use NativeCall` for `is native` to work, where Rakudo does. Code that must run
on both engines should stay inside the type map above, write the `use` line, and
not rely on an argument being coerced.

A `Pointer` is a number in both engines: its address, an `Int`. `+$p`,
`$p + 8`, `$p == $q`, `$p cmp $q` and `abs $p` agree. Rakudo's Pointer has no
`.Real`, though, so every operator that asks for one dies there with
`Cannot resolve caller Real`. In Raku++ the address is the Real, and addresses
are ordered as they are in C:

| expression | Raku++ | Rakudo |
|---|---|---|
| `$p < $end`, `$p >= $start` | `True` / `False` | dies |
| `$p <=> $q` | an `Order` | dies |
| `$p % 64`, `$p mod 64`, `$p %% 64` | the alignment test | dies |
| `$p.Real` | the address, an `Int` | dies |

To run on both engines, compare the addresses: `+$p < +$end`.

## Diagnostics

| | |
|---|---|
| `rakupp --ffi-info` | which backend is live, or why none is |
| `RAKUPP_FFI=0` | force the no-libffi fallback (`off`, `no` and an empty value do the same) |
| `RAKUPP_FFI=1` `on` `yes` `true` | the default search — the same as not setting it at all. Before v3.26 these were read as a library *named* `1`, which cannot be loaded, so they silently disabled libffi: the opposite of what they look like |
| `RAKUPP_FFI=/path/to/lib` | any value that is not one of the spellings above names a specific libffi — and *only* that one. If it cannot be loaded, Raku++ reports it and runs on the fallback rather than silently substituting whatever the system ships, because naming a library is a request, not a hint |
| `RAKUPP_FFI_TRACE=1` | log every crossing to stderr as it happens (see below) |

When reporting a NativeCall bug, `--ffi-info` is the first line to include: the
answer differs per architecture even on one machine.

---

## Proving a call really reached C

`is native` declares a sub that *looks* like any other, so it is worth knowing
how to tell a working one from a decorative one.

Choose the test subject carefully. `sqrt` and `abs` are Raku builtins, so they
print the same answer whether or not the declaration did anything — useless as
evidence. `strlen` is a much better subject precisely because **Raku has no
`strlen`**: it is not in the language (the docs have no such routine; Raku
spells it `.chars`), so there is nothing for a broken declaration to fall back
to. Without a working `is native` you get `Undefined routine 'strlen'`, or the
`Any` that a silently-compiled stub used to return — never 5.

That much proves *something* was called. These four go further and prove *what*:

```raku
use NativeCall;

# 1. C semantics Raku does not share — strlen stops at a NUL byte, .chars does not
sub strlen(Str --> size_t) is native {*}
say "ab\0cd".chars;      # 5
say strlen("ab\0cd");    # 2   <- only C produces this

# 2. a name Raku has no builtin for, bound to a C symbol by hand
sub how-long-is-it(Str --> size_t) is native is symbol('strlen') {*}
say how-long-is-it("hello");   # 5

# 3. a value only the OS knows
sub getpid(--> int32) is native {*}
say getpid() == $*PID;         # True

# 4. resolution is real — ask for a symbol that does not exist
sub nope(--> int32) is native is symbol('not_a_real_symbol_42') {*}
nope();   # dies: no such symbol (the wording differs between engines)
```

And one that does not take the program's word for anything — ask the dynamic
loader which libraries the process actually mapped:

```sh
DYLD_PRINT_LIBRARIES=1 rakupp prog.raku 2>&1 | grep -iE 'libffi|sqlite'   # macOS
LD_DEBUG=libs          rakupp prog.raku 2>&1 | grep -iE 'libffi|sqlite'   # Linux
```

## Tracing calls as they happen

`RAKUPP_FFI_TRACE=1` prints one line per crossing on stderr:

```
[ffi] backend: libffi: libffi.dylib (abi 1)
[ffi] snprintf(0x156f1c9a0, 64, "%s scored %d at %.1f%%", "Ada", 97, 99.5) -> 22
[ffi] printf("%d bottles of %s\n", 99, "beer") -> 19
[ffi] sqlite3:sqlite3_libversion() -> "3.43.2"
```

It shows the library (when one was named), the resolved C symbol rather than
the Raku sub name, and — importantly — **what actually crossed**: the marshalled
argument values and the raw return, not the Raku values re-printed. So a
marshalling bug shows up in the trace instead of being hidden by it. On the
fallback path each line is tagged `[no libffi]`.

An external tracer cannot do this job. `lldb`, `ltrace` and `dtrace` see C
symbols, and the interpreter's own C++ calls `strlen`/`malloc` constantly, so
a breakpoint on `strlen` cannot distinguish a crossing your program asked for
from one the runtime made for itself. (`dtrace` also wants root, and usually
SIP disabled.) Only this layer knows which call came from Raku.

Callbacks going the other way — C calling back into Raku — are not traced.

---

## Implementation

`src/Ffi.h` and `src/Ffi.cpp` hold the loader, the type registry and the
self-test; `Interpreter::callNative` in `src/InterpreterBinding.cpp` does the
marshalling for both the interpreter and `--exe`.

One detail worth knowing if you touch it: the calling-convention constant
libffi wants is **probed, not tabulated**. Its numeric value depends on the
target *and* on the libffi release, and on the machine this was developed on the
arm64 library wants one value while the x86-64 build of the same program wants
another — neither matching what current libffi headers imply. The loader tries
candidates until one passes a self-test of real calls (`strlen`, `abs`, `ldexp`,
`ldexpf`) and disables itself if none does, which is what makes it safe to use a
library whose ABI is declared by hand.

The design decisions, the measurements behind them, and the two predictions that
turned out wrong are in
[dev/plans/LIBFFI-PLAN.md](../dev/plans/LIBFFI-PLAN.md).
