# Fitteia compiler fixtures

Run all cases with Python 3.9 or later and an installed Raku++ compiler:

```sh
python3 t/exe/fitteia/run.py /path/to/bin/rakupp
```

Append one or more fixture names without the `.raku` suffix to run a
subset. Use `TMPDIR` to choose where to write generated executables.

These fixtures come from Fitteia's compiler work for OneFit-Engine
([PR #354](https://github.com/ash/rakupp/pull/354) and related fixes).
The interpreter cases must exit successfully and print `PASS`. The
native cases must also produce a `mode=native` manifest. The runner
executes a bundled binary to collect runtime diagnostics and reports
the fallback as a failed native check. CLI cases additionally check
the output and exit status for specific argument lists.

The isolated named-slurpy case tests alias consumption independently of
the original fixture's constrained `multi MAIN`. The original case still
tests both behaviors together.

Run this group explicitly while upstream still has native compilation gaps.
