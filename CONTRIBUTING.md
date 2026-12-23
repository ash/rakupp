# Contributing to Raku++

**A pull request to the documentation or the tests may be accepted, when a
person can review it. One that changes code is not: the engine in `src/`, and
any other code in the repository. A problem in the code is reported as an
issue instead, and it gets fixed.**

## Documentation and tests

A change that a person can check by reading it can be reviewed, so a pull
request to the documentation or the tests in `t/` may be accepted: a
correction or clarification on a page, a missing example, a test for a bug.
Keep it small and about one thing, so that it can be read in one sitting. Not
every such pull request is merged.

## Why pull requests that change code are closed

This is not because outside work is unwelcome. Raku++ is written with the help
of AI, and most of the pull requests it receives are written by AI too. A
change to the code cannot be checked by reading it: I have no reliable way to
tell whether it is right, it can pass the tests it comes with and still break
something nobody tested, and checking it properly takes longer than writing
the fix from scratch. So a pull request that changes code is closed without
being merged, however small it is, and so is one that changes the
documentation or the tests along with it. That covers the engine in `src/` and
`include/`, and every other piece of code here too: Raku.js in `rakujs/`, the
bundled modules in `rakulib/`, the language bindings, the editor plugins, the
tools, and the build and CI files.

What it was for is not lost. The problem it addresses is accepted and solved;
it just comes in through an issue.

## Report a problem as an issue

[Open an issue](https://github.com/ash/rakupp/issues/new) that describes the
problem. I fix it with my own AI tools, and the fix is tested against Roast and
the project's regression suite like every other change. The more exactly the
issue pins the problem down, the sooner it is fixed, which makes a detailed
issue the most practical way to get a change into the code.

A good issue has:

- **The smallest program that shows the problem**, as text: the code itself,
  not a description of it.
- **What `rakupp` did**: its output, error message and exit status, pasted as
  text.
- **What it should have done, and why you think so.** Rakudo's output for the
  same program is the best evidence, since Rakudo is the reference
  implementation; a [docs.raku.org](https://docs.raku.org) page or a
  [Roast](https://github.com/Raku/roast) test works too.
- **`rakupp --info`, quoted whole**: the release, the build, the compiler and
  the platform.
- **How you ran it**, if not as a plain `rakupp file.raku`: compiled with
  `--exe`, transpiled with `--target=js` or `--target=arduino`, in Raku.js in a
  browser, through one of the language bindings, as a module.

For a missing feature, show the code you want to write and what it should do.

## Changing the code yourself

If you are comfortable changing the code, you are welcome to:
[build it from source](README.md#build-from-source), make your change, and see
whether it fixes the problem. It is a good way to find out where a problem
lives. Put what you learned in the issue: which file and function are
involved, what you changed, and what happened then. A diff is fine there too.

Either way, the fix that goes in is written separately: I use my own AI to
write the code that solves the reported problem. A patch in an issue is read
as a description of the problem and is not merged or copied, so there is no
need to polish it into a pull request.
