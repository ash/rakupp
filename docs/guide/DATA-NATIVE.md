# `Data::Native` — one portable `use` for what the engine already does

```raku
use Data::Native;

say to-json({ ok => True });            # JSON
say from-csv("a,b\n1,2\n", :headers);   # CSV
say sha256-hex('abc');                  # digests and HMAC
say uncompress(compress('big'.encode));  # zlib / gzip / raw deflate
say crypt_random_buf(32);               # bytes from the OS CSPRNG
```

Nothing to install. On Raku++ the compiler answers that `use` from its own
built-ins: no file is read, no module is loaded, no dependency is resolved.

**The companion distribution is not published yet.** The design is that on any
other engine the same line loads a distribution of the same name composing the
ecosystem's usual modules, so a program written against this is portable rather
than Raku++-only — that is the whole point of spelling it `Data::Native` instead
of a Raku++-specific name. Until that distribution exists, `use Data::Native`
works here and nowhere else, and the examples on this page run on Raku++ only.
That is also why they show up under `RAKUDO-FAILS` in
`tools/doc-examples-diff.raku`: not a machine missing an install, but a
distribution that has not been written to the ecosystem.

## The five tags, thirty-four names

`use Data::Native` brings all of them. `use Data::Native <json csv>` brings only
those tags, and an unknown tag is an error naming the tag rather than a silent
no-op.

| tag | exports |
|---|---|
| `json` | `to-json` `from-json` `to-jsonl` `from-jsonl` `json-backend` |
| `csv` | `from-csv` `to-csv` `csv-backend` |
| `digest` | `md5` `sha1` `sha224` `sha256` `sha384` `sha512`, their `-hex` twins, `hmac` `hmac-hex` `digest-backend` |
| `zlib` | `compress` `uncompress` `gzslurp` `gzspurt` `crc32` `adler32` `zlib-backend` |
| `random` | `crypt_random_buf` `crypt_random` `crypt_random_uniform` `random-backend` |

**Every signature is an existing module's, character for character**, so this is
a one-line edit in either direction:

| tag | the interface it is |
|---|---|
| `json` | `JSON::Fast` |
| `csv` | `CSV::Native` (there is no other; `Text::CSV` is a different surface) |
| `digest` | `Digest::MD5` / `Digest::SHA1` / `Digest::SHA2` for the bare names, bduggan's `Digest::SHA*::Native` for the `-hex` spelling, `Digest::HMAC` for the MAC |
| `zlib` | `Compress::Zlib` |
| `random` | `Crypt::Random` |

Where the tag is a **superset**, it is additive and written down:

- `:gzip` and `:raw` on `compress`/`uncompress`, which `Compress::Zlib` reaches
  only through its `Stream` class — and raw deflate plus gzip are exactly what
  an HTTP `Content-Encoding` needs.
- `crc32` and `adler32`, which it does not offer at all.
- `IO::Path` and `IO::Handle` input to the digests, as
  `Digest::SHA256::Native` takes it.
- HMAC's block size. `Digest::HMAC` defaults it to 64 for every hash, which is
  a *non-standard* MAC for SHA-384/512 unless the caller remembers to pass 128.
  Here it defaults to the hash's real block size, which is what RFC 2104 wants;
  pass `64` explicitly and you reproduce `Digest::HMAC` bit for bit.
- `crypt_random(32)` is a real `Int` of any width, and `crypt_random_uniform`
  sizes its draw to the bound — `Crypt::Random` draws four bytes and
  rejection-samples, so an upper bound above `2**32` never terminates there.

## At run time: `require`

A module that uses `Data::Native` only where it is available asks at run time.
The engine answers that too, with the same built-ins a `use` hands out:

```raku
my $native = (try require Data::Native <&from-csv>) !=== Nil;
say $native ?? from-csv("a,b\n1,2\n") !! 'no Data::Native here';
```

| the program writes | what happens |
|---|---|
| `require Data::Native` | It succeeds. Nothing is loaded and nothing is imported; the value is the package `Data::Native`. |
| `require Data::Native <&from-csv &to-csv>` | Those names are bound in the scope the statement stands in. Each is the routine `use Data::Native` hands out under that name. |
| `require ::($name)`, with or without a list | The same, with a computed name. `(try require ::("Data::Native")) !=== Nil` is `True`. |
| `EVAL 'use Data::Native <csv>; …'` | A `use` like any other: the tags, and an error for an unknown one. |

The list of a `require` names **symbols**, as it does in Rakudo, and never
tags: `require Data::Native <csv>` is `X::Import::MissingSymbols`, and so is a
name the module does not export. A bare `require` leaves `from-csv` undeclared,
and `Data::Native::from-csv` names nothing: the subs are reached through a
`use` or through the list.

The four `<X>::Native` names behave the same way, and all of it holds whether
or not a distribution of the name is installed. The compiler stands aside for
a `require` as it does for a `use`: when `-I` or `use lib` names a copy, or an
installed distribution is newer than the interface the engine implements.
`need` is still a request for the distribution (see below), and the
repository chain does not list the engine's modules: no repository's
`.candidates('Data::Native')` has an entry for it.

For the companion distribution this sets a requirement. Rakudo's `require`
runs no `sub EXPORT`; its list reads the module's `EXPORT::DEFAULT`, and
`require ::($name)` answers a `Failure` for a file that declares no package of
its name. So the same lines work on Rakudo only with a distribution that
declares `module Data::Native` and marks its subs `is export` beside its
`sub EXPORT(*@tags)`. Rakudo's answers in `t/siblings` were recorded with a
stand-in of that shape.

## Which implementation answered

Every tag exports a `*-backend()` sub that says so, and it is the first thing
to check when a number looks wrong:

```raku
use Data::Native;
say json-backend();     # 'core' on Raku++; 'JSON::Fast' on Rakudo
```

- **`core`** — the engine's own built-in. Nothing was loaded.
- **`native`** — a `<X>::Native` distribution's compiled extension.
- **anything else** — the name of the module it delegated to.

## What it costs

Nothing, which is the whole design. `use Data::Native` on Raku++ reads no file
and loads no module, so it is not on the program's start-up path at all — where
`use Digest::Native` cost 20.6 ms, `use JSON::Native` 17.0 and
`use Compress::Zlib::Native` 16.0, all of it loading code that then never ran.

The primitives themselves are the engine's, measured on this machine
(2026-09-05, arm64):

| | Raku++ | for comparison |
|---|---:|---|
| CSV parse, 100k rows / 8.5 MB | 39 ms | 926 ms in pure Raku |
| SHA-1, 16 MB | 1,105 MB/s | 868 MB/s from the C extension it replaces |
| MD5, 16 MB | 589 MB/s | 544 MB/s, same |
| deflate, level 6 | 37.1% ratio | libz gets 36.0% |
| inflate | 116 MB/s | libz gets 651 MB/s |

Inflate is the one place the engine is deliberately far behind: it walks a
Huffman table one bit at a time, in the shape whose correctness reads straight
off RFC 1951, because it is the half that meets untrusted input.

## `--exe` and portability

A program using `Data::Native` compiles to a **standalone binary**: there is
nothing to embed and nothing to find at run time, so `--exe --standalone`
builds it and the result needs no disk.

A program that uses a `<X>::Native` distribution *directly* does not — its
compiled extension and its fallbacks' native libraries do not travel, and
`%?RESOURCES` does not exist inside an `--exe` binary. **The rule: a program to
be shipped as a binary uses `Data::Native`, never a `<X>::Native` module.**

## When the module wins instead

The compiler answers the plain case only. In order, it stands aside when:

1. the `use` is **versioned** — `use Data::Native:ver<0.2+>` asked for
   something specific, and the compiler has no version to offer;
2. an explicit **search path** names it (`-I`, `use lib`), which is what makes
   `rakupp test <Dist>` test the distribution rather than the engine;
3. an **installed distribution is newer** than the interface version this
   engine implements — that is how the distributions ship on their own
   schedule, with no engine release;
4. the statement is `need` rather than `use` or `require`, which asks for
   the distribution's compunit, to reach what only it has
   (`CSV::Native::parse-raku`);
5. the engine has no primitives for that tag.

Otherwise the compiler answers and nothing loads. Installing the distributions
on Raku++ is therefore harmless and does nothing: `use Data::Native` behaves
identically with and without them.

## The `rakupp-` names

Each primitive is also registered under a mechanical `rakupp-<name>` spelling —
`rakupp-to-json`, `rakupp-sha256-hex`, `rakupp-compress`. That is the adoption
hook: it is how the `<X>::Native` distributions find the engine's
implementation, and how another engine could offer the same contract. **The
plain names are not visible without a `use` or a `require` list** — a bare
`to-json(1)` is an undeclared routine, deliberately, and so is a runtime
`&::("to-json")`.

A primitive is adopted only if it *answers the contract*, not merely if the
name exists: `rakupp-sha1-hex` returned uppercase hex for several releases,
where every module in that family returns lowercase, and a by-name probe would
have silently changed what a program computed. It answers lowercase now.
