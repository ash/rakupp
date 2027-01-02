# Talks

Conference talks about Raku++ — what it is, why it exists, and how it is being
built. The deck lives in [presentation/](presentation/): the interactive
[`index.html`](presentation/index.html)
([open it in the browser](https://htmlpreview.github.io/?https://github.com/ash/rakupp/blob/main/presentation/index.html)), or the
[PDF export](presentation/rakupp-presentation.pdf).

## Upcoming

### FOSDEM 2027

- **When:** Sunday, 31 January 2027, 13:35–14:10.
- **Where:** room AY2.112, building AY, ULB Solbosch campus, Brussels, Belgium.
- **Site:** <https://fosdem.org/2027/> — the
  [Perl & Raku devroom](https://fosdem.org/2027/schedule/track/perl-raku/),
  13:00–17:00 the same day.
- **Talk:** [Raku++ — A New Raku Compiler](https://fosdem.org/2027/schedule/event/fosdem-2027-11150-raku-a-new-raku-compiler/).
- **Also about Raku++:**
  [Using Raku for web page functionality](https://fosdem.org/2027/schedule/event/fosdem-2027-12001-using-raku-for-web-page-functionality/)
  by Richard Hainsworth, 14:45–15:05 in the same room — how a site's
  JavaScript was rewritten in Raku, using the Raku++ compiler.

### 29. Deutscher Perl/Raku-Workshop 2027

- **When:** 14–16 April 2027 (three days).
- **Where:** Stadtteilzentrum Nordstadt Bürgerschule,
  Klaus-Müller-Kilian-Weg 2, 30167 Hannover, Germany.
- **Site:** <https://act.yapc.eu/gpw2027/> — the
  [call for papers](https://act.yapc.eu/gpw2027/cfp.html) is open.
- **Status:** talk proposed —
  [proposal 8053](https://act.yapc.eu/gpw2027/talk/8053) (the page stays
  private until the talk is accepted).

## What the talks cover

- **What it is** — a from-scratch implementation of Raku in C++17 with no
  third-party dependencies: a hand-written lexer, parser and tree-walking
  evaluator, which also compiles a program to a standalone native binary and
  runs in the browser through WebAssembly.
- **Why** — a second implementation of the language, targeting the *language*
  rather than forking Rakudo, and what having two engines is worth: every
  divergence found is a question about what Raku actually specifies.
- **How it is developed** — [Roast](https://github.com/Raku/roast) as the
  measuring stick, the documentation-example and ecosystem sweeps that drive
  what gets built next, and the release gates behind the numbers in
  [README.md](README.md) and the [CHANGELOG](CHANGELOG.md).

## Past

### London Perl & Raku Workshop 2026

- **When:** Saturday, 21 November 2026.
- **Where:** The Café at Zoopla, The Cooperage, 5 Copper Row, London SE1 2LH,
  United Kingdom.
- **Site:** <https://act.yapc.eu/lpw2026/> —
  [talk 8059](https://act.yapc.eu/lpw2026/talk/8059).
- **Slides:** [RakuPP.pdf](https://github.com/ash/talks/blob/main/LPRW2026/RakuPP.pdf)
  in [ash/talks](https://github.com/ash/talks/tree/main/LPRW2026).

The written introduction is the announcement post:
[Raku++ — the fastest Raku compiler](https://andrewshitov.com/2026/07/13/raku-the-fastest-raku-compiler/).
