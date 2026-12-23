#!/usr/bin/env python3
"""Run the Fitteia regressions against an installed Raku++ compiler."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parent
CLI_CASES = {
    "exe-named-slurpy-native": [
        (["fit", "--fit-methods=min", "--workers=1", "--no-parallel", "--extra"],
         0, "PASS\nmin/1/False\nextra\n"),
    ],
    "main-constrained-dispatch-native": [
        (["--protocol-version", "inverse-laplace"], 0, "protocol:1\n"),
        (["inverse-laplace", "sample.dat"], 0, "input:sample.dat\n"),
        (["reject", "2"], 2, ""),
        (["--SymbSize=2.5", "size"], 0, "size:2.5\n"),
        (["--SymbSize=-1", "size"], 2, ""),
        (["label", "data-sample"], 0, "label:data-sample\n"),
    ],
}
EXACT_OUTPUT = {
    "main-constrained-dispatch-native": "undefined:Str\ninput:sample.dat\nprotocol:1\nchosen:sample.dat\nPASS\n",
    "exe-scoped-routine-require": "before\n3\nloaded\n97\n42\n97\n42\n3\n42\nPASS\n",
}


def run(args, cwd, env):
    try:
        return subprocess.run(args, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                              capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return subprocess.CompletedProcess(args, 124, "", "timed out after 120 seconds")


def passed(result, fixture):
    if fixture.stem in EXACT_OUTPUT:
        return result.returncode == 0 and result.stdout == EXACT_OUTPUT[fixture.stem]
    return result.returncode == 0 and result.stdout.splitlines()[-1:] == ["PASS"]


def diagnostics(result):
    return [f"exit {result.returncode}"] + (result.stderr + result.stdout).splitlines()


def check_native(compiler, fixture, work, env):
    binary = work / (fixture.stem + (".exe" if os.name == "nt" else ""))
    build = run([compiler, "--exe", fixture, "-o", binary], work, env)
    if build.returncode != 0:
        return "compile error", diagnostics(build)
    info = run([compiler, "--exe-info", binary], work, env)
    try:
        mode = json.loads(info.stdout.removeprefix("RAKUPP-EXE-MANIFEST "))["mode"]
    except (ValueError, KeyError):
        return "missing manifest", diagnostics(info)
    if info.returncode != 0:
        return "manifest error", diagnostics(info)

    details = []
    result = run([binary], work, env)
    if not passed(result, fixture):
        details += ["runtime failed", *diagnostics(result)]
    for args, code, output in CLI_CASES.get(fixture.stem, []):
        result = run([binary, *args], work, env)
        if result.returncode != code or result.stdout != output:
            details += [f"arguments {args!r}: expected exit {code}, stdout {output!r}", *diagnostics(result)]

    if mode != "native":
        refusals = [line for line in build.stderr.splitlines() if line.startswith("note:")]
        return mode, refusals + details if refusals or details else diagnostics(build)
    return mode, details


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path, help="path to the installed rakupp executable")
    parser.add_argument("fixtures", nargs="*", help="fixture stems, or omit to run all")
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    if not compiler.is_file():
        parser.error(f"compiler does not exist: {compiler}")
    cases = [(kind, path) for kind in ("interpreter", "native") for path in sorted((ROOT / kind).glob("*.raku"))]
    if args.fixtures:
        unknown = set(args.fixtures) - {path.stem for _, path in cases}
        if unknown:
            parser.error("unknown fixtures: " + ", ".join(sorted(unknown)))
        cases = [(kind, path) for kind, path in cases if path.stem in args.fixtures]

    env = dict(os.environ, RAKUPP_DEPS="0")
    for name in ("RAKUPP_HOME", "RAKULIB", "RAKUPP_OPT", "RAKUPP_NO_AOT"):
        env.pop(name, None)
    failures = 0
    with tempfile.TemporaryDirectory(prefix="fitteia-fixtures-") as directory:
        work = Path(directory)
        for index, (kind, fixture) in enumerate(cases, 1):
            if kind == "native":
                mode, details = check_native(compiler, fixture, work, env)
                ok = mode == "native" and not details
            else:
                result = run([compiler, fixture], work, env)
                mode, ok = kind, passed(result, fixture)
                details = [] if ok else diagnostics(result)
            failures += not ok
            print(f"{'ok' if ok else 'not ok'} {index} - {fixture.stem} [{mode}]", flush=True)
            for detail in details:
                print(f"# {detail}")
    print(f"1..{len(cases)}")
    return int(bool(failures))


if __name__ == "__main__":
    raise SystemExit(main())
