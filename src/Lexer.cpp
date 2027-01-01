#include "CNumeric.h"
#include "AsciiCtype.h"
#include "Lexer.h"
#include "RatNum.h"
#include <cstdint>
#include "Parser.h"   // ParseError
#include "Unicode.h"  // uniGeneralCategory / uniNumValue
#include "Pod.h"      // foldDeclaratorDoc
#include <cctype>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace rakupp {

size_t readOpName(const std::string& src, size_t open, std::string& name);           // OperatorNames.cpp
std::string constantStringFor(const std::string& src, const std::string& var);       // …the string a `constant $x = '…'` has

// `<with'hyphen>` — inside an assertion's NAME an apostrophe between identifier
// characters belongs to the name (Raku identifiers take `'` and `-`); it opens
// no string. `raw` is the pattern text read so far, `next` the character after
// the apostrophe. The regex scanners ask this before opening a quote.
static bool rxNameApostrophe(const std::string& raw, char next) {
    if (!ascii::isalpha((unsigned char)next) && next != '_') return false;
    size_t b = raw.size();
    while (b > 0 && (ascii::isalnum((unsigned char)raw[b - 1]) || raw[b - 1] == '_' ||
                     raw[b - 1] == '-' || raw[b - 1] == '\'')) b--;
    if (b == raw.size() || !(ascii::isalpha((unsigned char)raw[b]) || raw[b] == '_')) return false;
    while (b > 0 && (raw[b - 1] == '.' || raw[b - 1] == '&' || raw[b - 1] == '?' || raw[b - 1] == '!')) b--;
    return b > 0 && raw[b - 1] == '<';
}

// Inside a regex's CODE block an apostrophe between a name character and a
// letter continues an identifier (`don't`, `isn't`), as anywhere in Raku code
// (rakuIdentStart's rule). Read as a quote it opened a string that ran to the
// end of the file: `/ a { $z = don't } b /` could not find its closing `/`.
static bool codeNameApostrophe(const std::string& raw, char next) {
    return !raw.empty() && (ascii::isalnum((unsigned char)raw.back()) || raw.back() == '_') &&
           rakuIdentStart(next);
}

// Does a `[` written now, after the pattern text `raw`, open a CHARACTER CLASS?
// Right after `<`, `<-`, `<+` (or a `+`/`-` set operator) it does. Across blanks
// the set operator counts only inside an assertion that began as a class —
// `<:L + ["]>`, `<+alpha - [#]>`, `<[a] + [b]>` — since `\w+ [ ']' ]` is a
// quantifier and a GROUP. Read as a group, the `#` in `<:L + [#]>` opened a
// comment that ate the closing delimiter.
static bool rxClassOpener(const std::string& raw) {
    const char prev = raw.empty() ? '\0' : raw.back();
    if (prev == '<' || prev == '-' || prev == '+') return true;
    // the class ASSERTIONS `<?[…]>` and `<![…]>` — `<!before [ … ]>` is a group
    if ((prev == '?' || prev == '!') && raw.size() >= 2 && raw[raw.size() - 2] == '<') return true;
    size_t k = raw.size();
    while (k > 0 && (raw[k - 1] == ' ' || raw[k - 1] == '\t' || raw[k - 1] == '\n')) k--;
    if (k == 0 || (raw[k - 1] != '+' && raw[k - 1] != '-')) return false;
    const size_t lt = raw.rfind('<', k - 1);
    if (lt == std::string::npos || lt + 1 >= raw.size() || raw.find('>', lt) < k) return false;
    const char a = raw[lt + 1];
    return a == ':' || a == '[' || a == '+' || a == '-';
}

// Minimal POD → text render for `--doc`: a `=headN TEXT` / `=item TEXT` line keeps
// its text (the directive word is dropped); ordinary paragraph lines pass through.
static std::string renderPod(const std::string& content) {
    std::string out;
    std::istringstream ss(content);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line[0] == '=') {
            size_t sp = line.find_first_of(" \t");
            out += (sp == std::string::npos ? std::string() : line.substr(sp + 1));
            out += "\n";
        } else {
            out += line + "\n";
        }
    }
    return out;
}

// Roast "fudge" directives — `#?rakudo[.moar] [<N>] <verb> ['reason']` — mark the
// next N test statements for the Rakudo implementation. rakupp is a moar-like
// backend, so it honours bare `#?rakudo` and `#?rakudo.moar` (never `.jvm`/`.js…`).
// This is a faithful subset of roast's own `fudge` preprocessor:
//   todo  — rewrite the directive line into `todo('<reason>', N);` (marks next N tests),
//           EXCEPT when a column-0 `{…}` block follows: then every test statement
//           inside the block gets its own `todo('<reason>');`, the way fudge's
//           "do all in block as one action" recursion does
//   skip  — comment out the next N test statements / column-0 `{…}` blocks, emitting
//           `skip('<reason>', numtests);` in front (numtests = test calls inside), so
//           the plan stays satisfied without running the guarded construct — some of
//           which even Rakudo can't compile (the fudger comments them out for it too)
//   emit  — paste the argument code in front of the NEXT line, with no line break:
//           fudge prints it without a newline, so `#?rakudo emit #` comments out
//           the line after it (S02-names/pseudo-6*.t rely on that); the directive
//           line itself is left empty
//   eval/try — treated as skip (they guard constructs that need EVAL protection)
//   #?DOES n — the next statement (or `sub NAME`) counts as n tests
// Line numbers are preserved throughout: one line in, one line out.
static const char* kFudgeTestFns[] = { // roast fudge's $IS list: statements starting
    "cmp_ok", "cmp-ok", "dies_ok", "dies-ok", "does-ok", // with these count as tests
    "eval_dies_ok", "eval-dies-ok", "eval_lives_ok", "eval-lives-ok", "flunk",
    "is", "is-approx", "is_deeply", "is-deeply", "isa_ok", "isa-ok", "isnt",
    "like", "lives_ok", "lives-ok", "nok", "ok", "pass",
    "throws_like", "throws-like", "unlike", "use_ok", "use-ok",
    "is_run", "is-run", "doesn't-hang", "doesn't-warn", "warns-like",
    "fails-like", "is-eqv", "is-path", "is-deeply-junction", "test-iter-opt",
    "throws-like-any", "run-with-tty", "no-fatal-throws-like", "tap-ok",
    "loads_ok", "loads-ok", "precomp_loads_ok", "precomp-loads-ok",
    "loads_is", "loads-is", "precomp_loads_is", "precomp-loads-is",
    "is-perl-idempotent", "is-primed-sig", "is-primed-call", "priming-fails-bind-ok",
};
// The leading identifier of a statement line (test-function names may contain - and ').
static std::string fudgeLeadingWord(const std::string& line) {
    size_t p = 0; while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) p++;
    size_t s = p;
    while (p < line.size() && (ascii::isalnum((unsigned char)line[p]) || line[p] == '_' ||
                               line[p] == '-' || line[p] == '\'')) p++;
    return line.substr(s, p - s);
}
// The one question this pass cannot answer by reading text: is a line that says
// `#?rakudo skip …` a COMMENT, or the inside of a heredoc that looks like one?
// It used to assume the first, and so rewrote a program's DATA — a heredoc
// carrying such a line came back with the line under it commented out and a
// `skip(…)` call spliced in front. Rakudo prints that heredoc verbatim; roast's
// fudge is a separate tool that never sees a program it was not pointed at.
//
// Only the lexer knows where a comment is, and this runs before the lexer — so
// it runs ONE throwaway lex of the source as written (`honourFudge` false, so
// there is no recursion back into here) and asks it one thing: does a `#`
// comment START on this line? A directive has to be one.
//
// That single question is the whole fix, because everything this pass rewrites
// hangs off recognising a directive first. What happens AFTER a real directive
// stays textual, exactly as roast's fudge tool is: a `#?rakudo skip` over an
// `EVAL q[[ … is … ]]` block is MEANT to reach inside the string, count the
// tests written there and comment them out with the rest — S04-statements/
// leave.t plans 23 tests on that reading, and a "do not touch literals" rule
// scored it 21. If the probe throws — the source need not even be valid Raku —
// `ok` stays false and the pass behaves as it always did.
//
// An earlier attempt asked `scanSpans` (the standalone scanner behind
// --highlight/--fmt) which lines were inside a literal. It is not a parser, and
// on 16 of roast's 434 directive-carrying files it left a string span open
// across a construct it misreads — a `‘…’` smart-quoted string, a
// `m:Perl5/…\/…/` regex — which silently switched the directives off for the
// rest of the file and cost four fully-passing files. The lexer's own answer
// costs one more lex and is exact.
struct FudgeProbe {
    bool ok = false;
    std::vector<char> comment;
    bool commentOn(size_t li) const { return li < comment.size() && comment[li]; }
};
static FudgeProbe fudgeProbe(const std::string& src) {
    FudgeProbe m;
    try {
        Lexer probe(src, /*honourFudge=*/false);
        probe.trackComments_ = true;
        probe.tokenize();
        // …and turn the byte offsets into line numbers here, where the source is
        // in hand. A backtracking lex can report one twice or out of order.
        std::vector<size_t> at = std::move(probe.commentOffsets_);
        std::sort(at.begin(), at.end());
        size_t line = 0, next = 0;
        for (size_t i = 0; i <= src.size() && next < at.size(); i++) {
            while (next < at.size() && at[next] <= i) {
                if (line >= m.comment.size()) m.comment.resize(line + 1, 0);
                m.comment[line] = 1;
                next++;
            }
            if (i < src.size() && src[i] == '\n') line++;
        }
        m.ok = true;
    } catch (...) { return FudgeProbe(); }
    return m;
}

static std::string applyRakudoFudge(const std::string& src) {
    if (src.find("#?rakudo") == std::string::npos && src.find("#?DOES") == std::string::npos &&
        src.find("#?v6") == std::string::npos)
        return src; // fast path: no directives
    static const std::set<std::string> testFns(std::begin(kFudgeTestFns), std::end(kFudgeTestFns));

    // Split into lines (without terminators) once; reassemble at the end.
    std::vector<std::string> lines;
    { size_t i = 0;
      while (i <= src.size()) {
          size_t eol = src.find('\n', i);
          if (eol == std::string::npos) { lines.push_back(src.substr(i)); break; }
          lines.push_back(src.substr(i, eol - i));
          i = eol + 1;
      } }

    // …and which of those lines the lexer reads as a comment, which is the only
    // thing that may arm a directive (see FudgeProbe).
    const FudgeProbe probe = fudgeProbe(src);
    auto isComment = [&](size_t li) { return !probe.ok || probe.commentOn(li); };

    auto indentOf = [](const std::string& l) {
        size_t p = 0; while (p < l.size() && (l[p] == ' ' || l[p] == '\t')) p++; return p;
    };
    auto rtrim = [](std::string s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
        return s;
    };
    // does a (joined) statement line end in `;` (allowing a trailing # comment)?
    auto endsStatement = [&](const std::string& l) {
        std::string t = rtrim(l);
        size_t h = t.rfind('#');
        if (h != std::string::npos && h > 0 && t.find(';', 0) != std::string::npos) {
            std::string beforeHash = rtrim(t.substr(0, h));
            if (!beforeHash.empty() && beforeHash.back() == ';') return true;
        }
        return !t.empty() && t.back() == ';';
    };
    // count of test calls in a range of lines (fudge: lines starting with a test fn)
    std::map<std::string, int> doesMap; // sub name -> tests-per-call (from #?DOES)
    auto countTests = [&](size_t from, size_t to) {
        int nt = 0;
        for (size_t k = from; k < to && k < lines.size(); k++) {
            std::string w = fudgeLeadingWord(lines[k]);
            if (testFns.count(w)) nt++;
            else if (doesMap.count(w)) nt += doesMap[w];
        }
        return nt;
    };

    std::map<size_t, std::string> emitted; // line index -> `emit` text glued in front
    int pending = 0;          // fudged statements still to process
    std::string verb, reason; // active directive
    int does = 0;             // pending `#?DOES n` for the next statement / sub
    bool fudged = false;

    for (size_t li = 0; li < lines.size(); li++) {
        std::string& line = lines[li];
        size_t p = indentOf(line);

        // ---- #?DOES n : next statement (or sub definition) counts as n tests
        if (line.compare(p, 6, "#?DOES") == 0 && isComment(li)) {
            size_t q = p + 6; while (q < line.size() && (line[q] == ':' || line[q] == ' ' || line[q] == '\t')) q++;
            does = std::atoi(line.c_str() + q);
            continue; // the line stays (it's a comment)
        }
        // ---- register `#?DOES n` on a following sub/multi/proto definition
        if (does > 0 && pending == 0) {
            std::string w = fudgeLeadingWord(line);
            if (w == "sub" || w == "multi" || w == "proto") {
                std::string rest = line.substr(indentOf(line) + w.size());
                // strip further declarator keywords: `multi sub name`, `proto sub name`
                std::string w2 = fudgeLeadingWord(rest);
                if (w2 == "sub" || w2 == "method") { size_t o = rest.find(w2); rest = rest.substr(o + w2.size()); }
                std::string nm = fudgeLeadingWord(rest);
                if (!nm.empty()) { doesMap[nm] = does; does = 0; continue; }
            }
        }

        // ---- directive lines: #?rakudo[.backend] [N] verb [reason]
        // …and the LANGUAGE-VERSION form, `#?v6.0.0+ skip 'why'`: roast's fudge
        // applies one whenever it names an explicit verb (whatever the version),
        // and one without a verb only on a version it does not match — never,
        // for the v6.d a spectest targets
        const bool verDirective = line.compare(p, 3, "#?v") == 0 && p + 3 < line.size() &&
                                  ascii::isdigit((unsigned char)line[p + 3]) && isComment(li);
        if (verDirective) {
            size_t q = p + 2;
            while (q < line.size() && line[q] != ' ' && line[q] != '\t') q++;
            size_t r = q;
            while (r < line.size() && (line[r] == ' ' || line[r] == '\t')) r++;
            while (r < line.size() && ascii::isdigit((unsigned char)line[r])) r++;
            while (r < line.size() && (line[r] == ' ' || line[r] == '\t')) r++;
            std::string vv = fudgeLeadingWord(line.substr(r));
            if (vv != "skip" && vv != "todo" && vv != "emit" && vv != "eval" && vv != "try") continue;
            // rewrite it as the equivalent rakudo directive and fall through
            line = std::string(p, ' ') + "#?rakudo" + line.substr(q);
        }
        if (line.compare(p, 8, "#?rakudo") == 0 && isComment(li)) {
            size_t q = p + 8;
            std::string backend;
            if (q < line.size() && line[q] == '.') {
                q++; size_t b = q;
                while (q < line.size() && line[q] != ' ' && line[q] != '\t') q++;
                backend = line.substr(b, q - b);
            }
            if (!backend.empty() && backend != "moar") continue; // other backend: ignore
            while (q < line.size() && (line[q] == ' ' || line[q] == '\t')) q++;
            std::string count = "1";
            if (q < line.size() && ascii::isdigit((unsigned char)line[q])) {
                size_t c = q; while (q < line.size() && ascii::isdigit((unsigned char)line[q])) q++;
                count = line.substr(c, q - c);
                while (q < line.size() && (line[q] == ' ' || line[q] == '\t')) q++;
            }
            std::string v = fudgeLeadingWord(line.substr(q));
            size_t vq = q + v.size();
            while (vq < line.size() && (line[vq] == ' ' || line[vq] == '\t')) vq++;
            std::string arg = rtrim(line.substr(std::min(vq, line.size())));
            if (v == "todo") {
                if (arg.empty() || (arg[0] != '\'' && arg[0] != '"')) arg = "\"\"";
                // Block form. When the next significant line is a column-0 `{`,
                // roast's fudge does NOT arm a counted todo and walk away: it
                // recurses into the block with PENDING = 999999 ("do all in block
                // as one action") and prefixes a bare `todo(<reason>);` to every
                // test statement inside, up to the column-0 `}`. The difference is
                // not cosmetic. `todo(reason, N)` arms N tests ONCE, so in a block
                // whose tests sit inside a `for` (S04-phasers/in-loop.t,
                // S04-phasers/next.t, S17-promise/basic.t) only the first N
                // iterations would be shielded; fudge re-arms per source line, so
                // every iteration is. And in a straight-line block (the common
                // case: S19-command-line-options/04-negation.t) the old code armed
                // exactly one test and left the block's other two exposed, failing
                // a file Rakudo's own fudged spectest passes. Prefix per line, as
                // fudge does; the directive line stays the comment it already is.
                size_t nx = li + 1;
                while (nx < lines.size()) {
                    size_t q2 = indentOf(lines[nx]);
                    if (rtrim(lines[nx]).empty() || (q2 < lines[nx].size() && lines[nx][q2] == '#')) { nx++; continue; }
                    break;
                }
                bool marked = false;
                if (nx < lines.size() && !lines[nx].empty() && lines[nx][0] == '{') {
                    size_t end = nx + 1;
                    while (end < lines.size() && !(lines[end].size() && lines[end][0] == '}')) end++;
                    for (size_t k = nx + 1; k < end && k < lines.size(); k++) {
                        std::string w = fudgeLeadingWord(lines[k]);
                        if (!testFns.count(w) && !doesMap.count(w)) continue;
                        size_t ind = indentOf(lines[k]);
                        lines[k] = lines[k].substr(0, ind) + "todo(" + arg + "); " + lines[k].substr(ind);
                        marked = true;
                    }
                }
                // No recognised test statement in the block: fall back to the
                // counted form rather than emitting nothing, so a construct our
                // $IS list misses is still shielded as well as it was before.
                if (!marked) line = line.substr(0, p) + "todo(" + arg + ", " + count + ");";
                fudged = true;
            }
            else if (v == "skip" || v == "eval" || v == "try") {
                pending = std::atoi(count.c_str());
                verb = "skip";
                if (arg.empty()) reason = "\"\"";
                else if (arg[0] == '\'' || arg[0] == '"') reason = arg;
                else { // unquoted reason: quote it defensively
                    std::string esc; for (char c : arg) { if (c == '"' || c == '\\') esc += '\\'; esc += c; }
                    reason = "\"" + esc + "\"";
                }
                fudged = true;
            }
            else if (v == "emit") {
                // Glued onto the next line once the pass is done, so it lands in
                // front of whatever skip/todo makes of that line, as in fudge.
                if (li + 1 < lines.size()) { emitted[li + 1] += arg; line.clear(); }
                else line = line.substr(0, p) + arg;
                fudged = true;
            }
            continue;
        }

        if (pending <= 0) { does = 0; continue; }

        // ---- we are looking for the next statement/block to skip
        std::string t = rtrim(line);
        if (t.empty()) continue;                       // blank: pass through
        { size_t q = indentOf(line);
          if (q < line.size() && line[q] == '#') continue; } // comment: pass through

        if (!line.empty() && line[0] == '{') {
            // column-0 block: consume through the column-0 closing brace
            size_t end = li + 1;
            while (end < lines.size() && !(lines[end].size() && lines[end][0] == '}')) end++;
            int nt = countTests(li + 1, end);
            if (does) nt = does;
            if (nt < 1) nt = 1;
            for (size_t k = li; k <= end && k < lines.size(); k++) lines[k] = "# " + lines[k];
            lines[li] = "skip(" + reason + ", " + std::to_string(nt) + "); " + lines[li];
            li = std::min(end, lines.size() - 1);
            pending--; does = 0; fudged = true;
            continue;
        }

        // plain statement: join lines until one ends with `;` (bounded)
        size_t end = li;
        while (end < lines.size() && !endsStatement(lines[end]) && end - li < 49) end++;
        std::string w = fudgeLeadingWord(line);
        int nt = doesMap.count(w) ? doesMap[w] : (does ? does : (testFns.count(w) ? 1 : 0));
        if (nt > 0) {
            for (size_t k = li; k <= end && k < lines.size(); k++) lines[k] = "# " + lines[k];
            lines[li] = "skip(" + reason + ", " + std::to_string(nt) + "); " + lines[li];
            pending--;
        }
        // not a test statement: leave it running (matches roast's fudge), keep looking
        li = std::min(end, lines.size() ? lines.size() - 1 : 0);
        does = 0;
    }

    if (!fudged) return src;
    for (auto& [k, text] : emitted) lines[k] = text + lines[k];
    std::string out; out.reserve(src.size() + 256);
    for (size_t k = 0; k < lines.size(); k++) { if (k) out += '\n'; out += lines[k]; }
    return out;
}

// The program text is NFC before anything reads it, as Rakudo has it: a name
// or a bareword key written with U+2126 OHM SIGN is the one spelled with
// U+03A9, as the strings a program decodes are (Cro::HTTP's query test
// compares `ΩΩ => …` with a percent-decoded key). ASCII passes straight through.
Lexer::Lexer(std::string src, bool honourFudge)
    : src_(nfcNormalize(honourFudge ? applyRakudoFudge(std::move(src)) : std::move(src))) {
    if (src_.find("RAT-OVERFLOW") != std::string::npos) ratnum::overflowNamed = true;   // RatNum.h
    // a byte-order mark before the program is no part of it (blanked, so
    // every offset after it stays where it was)
    if (src_.compare(0, 3, "\xEF\xBB\xBF") == 0) src_.replace(0, 3, "   ");
    scanUserOps();
}

// A `{ … }` block of CODE inside a double-quoted span — a qq string, or a
// `"…"` atom of a regex — from just past its `{` (which the caller has taken)
// through its matching `}`, appended to `out` as written. A string inside the
// block is the code's own: a quote or a brace in it ends nothing
// (`"a {'}'} b"`, `/"{'a"b'}"/`), and a backslash protects the character after it.
void Lexer::copyCodeBlock(std::string& out) {
    int depth = 1;
    while (!eof() && depth > 0) {
        // a “…” / ‘…’ / ｢…｣ string: its quotes and braces are text
        if (size_t e = uniQuoteSpanEnd(src_, pos_)) { while (pos_ < e) out += advance(); continue; }
        char b = advance();
        out += b;
        if (b == '\\') { if (!eof()) out += advance(); continue; }
        if (b == '{') depth++;
        else if (b == '}') depth--;
        else if (b == '\'' && out.size() >= 2 &&
                 (ascii::isalnum((unsigned char)out[out.size() - 2]) || out[out.size() - 2] == '_') &&
                 rakuIdentStart(peek())) {}   // `don't`: an apostrophe inside a name
        else if (b == '"' || b == '\'') {
            const char qq = b;
            while (!eof() && peek() != qq) {
                char s = advance(); out += s;
                if (s == '\\' && !eof()) out += advance();
            }
            if (!eof()) out += advance();
        }
    }
}

// A regex's embedded code block (`<!{ $0.Str ~~ / <["']>? $/ }>`) is Raku, so
// the scanners track its string quotes to keep a `}` in a string from closing
// it. But the code may hold a regex of its own, and a quote inside that regex's
// CHARACTER CLASS is a member, not a string opener: Math::NIntegrate's grammar
// tests a capture against `<["']>`, whose `"` opened a string that ran to the
// end of the file ("Missing block"). At `<[`, `<-[`, `<+[`, `<?[` or `<![`,
// copy the class through its `]` — and through any `+[…]` / `-[…]` it is
// combined with — so no quote, brace or `#` inside it is read as code.
bool Lexer::skipCodeCharClass(std::string& out) {
    if (peek() != '<') return false;
    char op = peek(1);
    if (!(op == '[' || ((op == '-' || op == '+' || op == '?' || op == '!') && peek(2) == '[')))
        return false;
    out += advance();                        // <
    if (op != '[') out += advance();         // - + ? !
    for (;;) {
        out += advance();                    // [
        while (!eof() && peek() != ']') {
            if (peek() == '\\') out += advance();
            if (!eof()) out += advance();
        }
        if (!eof()) out += advance();        // ]
        size_t k = 0;
        while (peek(k) == ' ' || peek(k) == '\t') k++;
        if (!((peek(k) == '+' || peek(k) == '-') && peek(k + 1) == '[')) break;
        for (size_t i = 0; i <= k; i++) out += advance();   // blanks and the set operator
    }
    return true;
}

// A `#` inside a regex opens a comment. `#`( … )` / `#`[ … ]` / `#`{ … }` /
// `#`< … >` is an EMBEDDED comment that ends at the matching closer (pairs of
// the same bracket nest, and a run of N openers wants a run of N closers:
// `#`(( … ))`); any other `#` runs to the end of the line. Consumes from the
// `#` on, appending what it ate to `out` so the pattern's raw text stays whole.
void Lexer::skipRegexComment(std::string& out) {
    out += advance(); // #
    if (peek() == '`') {
        char o = peek(1);
        char c = o == '(' ? ')' : o == '[' ? ']' : o == '{' ? '}' : o == '<' ? '>' : 0;
        if (c) {
            out += advance(); // `
            size_t reps = 0;
            while (peek() == o) { out += advance(); reps++; }
            size_t nest = 1;
            while (!eof()) {
                if (peek() == o || peek() == c) {
                    char ch = peek(); size_t k = 0;
                    while (peek(k) == ch) k++;
                    if (k >= reps) { if (ch == o) nest++; else nest--; }
                    for (size_t q = 0; q < k; q++) out += advance();
                    if (nest == 0) return;
                    continue;
                }
                out += advance();
            }
            return; // unterminated: the scanner's own runaway rule reports the pattern
        }
    }
    while (!eof() && peek() != '\n') out += advance();
}

char Lexer::peek(size_t off) const {
    size_t p = pos_ + off;
    return p < src_.size() ? src_[p] : '\0';
}

char Lexer::advance() {
    char c = src_[pos_++];
    if (c == '\n') { line_++; col_ = 1; } else { col_++; }
    return c;
}

bool Lexer::match(char c) {
    if (peek() == c) { advance(); return true; }
    return false;
}

static int utf8Len(unsigned char b); // fwd (defined below)
static bool isLetterCP(uint32_t cp); // fwd
static bool isIdentMarkCP(uint32_t cp); // fwd
static bool isIdentCont(char c);     // fwd
static bool isIdentStart(char c);    // fwd

uint32_t Lexer::codepointHere() const {
    if (pos_ >= src_.size()) return 0;
    unsigned char b0 = (unsigned char)src_[pos_];
    int n = utf8Len(b0);
    if (n == 1) return b0;
    uint32_t cp = b0 & (0xFF >> (n + 1));
    for (int i = 1; i < n; i++) {
        if (pos_ + i >= src_.size()) return 0;
        cp = (cp << 6) | ((unsigned char)src_[pos_ + i] & 0x3F);
    }
    return cp;
}

// Unicode operator spellings that stand for an ASCII operator exactly.
// Returns nullptr for anything else, so the caller falls through to the
// hand-written cases and the general identifier path.
static const char* uniOpAlias(uint32_t cp) {
    switch (cp) {
        case 0x2261: return "(==)";  // ≡  set equality (NOT `===`: it compares the
        case 0x2262: return "(!=)";  // ≢  operands as SETS, so (1,2) ≡ (2,1))
        case 0x2A75: return "==";    // ⩵  two consecutive equals
        case 0x2A76: return "===";   // ⩶  three consecutive equals
        case 0x2284: return "!(<)";  // ⊄  not a proper subset
        case 0x2288: return "!(<=)"; // ⊈  not a subset
        case 0x2285: return "!(>)";  // ⊅  not a proper superset
        case 0x2289: return "!(>=)"; // ⊉  not a superset
        default: return nullptr;
    }
}

bool Lexer::unicodeLetterHere() const {
    unsigned char b = (unsigned char)peek();
    if (b < 0x80) return false;
    return isLetterCP(codepointHere());
}

// The same test, `off` bytes ahead: `&δy` has to decide whether the byte after
// the sigil starts a NAME or leaves `&` as an operator, and that byte is the
// lead of a multi-byte sequence.
bool Lexer::unicodeLetterAt(size_t off) const {
    size_t save = pos_;
    const_cast<Lexer*>(this)->pos_ = pos_ + off;
    bool r = pos_ < src_.size() && (unsigned char)src_[pos_] >= 0x80 && isLetterCP(codepointHere());
    const_cast<Lexer*>(this)->pos_ = save;
    return r;
}

// Translate one superscript codepoint to its ASCII digit/sign, or 0 if not a superscript.
static char superscriptChar(uint32_t cp) {
    switch (cp) {
        case 0x2070: return '0'; case 0x00B9: return '1'; case 0x00B2: return '2';
        case 0x00B3: return '3'; case 0x2074: return '4'; case 0x2075: return '5';
        case 0x2076: return '6'; case 0x2077: return '7'; case 0x2078: return '8';
        case 0x2079: return '9'; case 0x207B: return '-'; case 0x207A: return '+';
        case 0x00AF: return '-';   // ¯ MACRON, the other negative sign: `10¯²⁴`
        default: return 0;
    }
}

bool Lexer::tryReadSuperscript(std::string& digits) {
    while (true) {
        if (pos_ >= src_.size() || (unsigned char)peek() < 0x80) break;
        char d = superscriptChar(codepointHere());
        if (!d) break;
        digits += d;
        int n = utf8Len((unsigned char)peek());
        for (int i = 0; i < n && !eof(); i++) advance();
    }
    return !digits.empty();
}

void Lexer::consumeIdentChars(std::string& name) {
    for (;;) {
        if (isIdentCont(peek())) { name += advance(); continue; }
        // embedded hyphen/apostrophe between identifier chars: `from-json`,
        // `isn't` — a `-`/`'` continues the name only when a LETTER/underscore
        // follows (NOT a digit: `elems-1` is `elems - 1`, and `a - b` stays
        // separate). Mirrors the main identifier lexer; `::` segments need it.
        if (rakuIdentJoins(peek(), peek(1))) {
            name += advance(); name += advance(); continue;
        }
        // …and the same join when the letter after the `-`/`'` is NOT ASCII.
        // `rakuIdentJoins` is a BYTE test and cannot see a whole codepoint, so
        // this case is decided here — take only the separator and let the
        // Unicode-letter branch below consume the character properly.
        // `markup-Δ` was lexing as `markup`, `-`, `Δ`, and RakuDoc::Render keys
        // its whole template table on names of exactly that shape.
        if ((peek() == '-' || peek() == '\'') && unicodeLetterAt(1)) {
            name += advance();
            continue;
        }
        if (unicodeLetterHere() || ((unsigned char)peek() >= 0x80 && isIdentMarkCP(codepointHere()))) {
            int n = utf8Len((unsigned char)peek());
            for (int i = 0; i < n && !eof(); i++) name += advance();
            continue;
        }
        break;
    }
}

Token Lexer::make(Tok k, const std::string& t) {
    Token tk;
    tk.kind = k;
    tk.text = t;
    tk.line = line_;
    tk.col = col_;
    tk.off = pos_;
    return tk;
}

static bool isIdentStart(char c) { return rakuIdentStart(c); }
static bool isIdentCont(char c) { return rakuIdentCont(c); }

// UTF-8: byte length of the codepoint led by byte b
static int utf8Len(unsigned char b) {
    if (b < 0x80) return 1;
    if ((b >> 5) == 0x6) return 2;
    if ((b >> 4) == 0xE) return 3;
    if ((b >> 3) == 0x1E) return 4;
    return 1;
}
// Whitelist of Unicode codepoint ranges usable in identifiers (letters only).
// Deliberately excludes math operators (∪∩∈⊆≅ U+22xx), guillemets «» , superscripts
// (U+00B2/B3/B9, U+2070–209F) and other symbols, which must remain operators.
// The UCD's own answer, for the codepoints the range list does not name.
// Out of line so the hot path above stays a chain of integer compares.
static bool isUcdLetter(uint32_t cp) {
    const std::string gc = uniGeneralCategory(cp);
    return gc.size() == 2 && (gc[0] == 'L' || gc == "Nl");
}

static bool isLetterCP(uint32_t cp) {
    // U+00D7 MULTIPLICATION SIGN and U+00F7 DIVISION SIGN are the two MATH
    // SYMBOLS embedded inside the Latin-1 letter block — Unicode classes them Sm,
    // not L. Including them made `»÷»` read as a guillemet word list instead of a
    // hyper op, and would glue × into identifiers.
    if (cp == 0x00D7 || cp == 0x00F7) return false;
    // The three Latin-1 letters that sit BELOW the U+00C0 run: ª (Lo), µ (Ll)
    // and º (Lo). All are Alphabetic, so Raku accepts them in identifiers and
    // as colonpair keys — Font::AFM writes `:ª("ordfeminine")`, `:µ("mu")`.
    // Their neighbours ²³¹ (No) and the punctuation stay excluded.
    if (cp == 0x00AA || cp == 0x00B5 || cp == 0x00BA) return true;
    return (cp >= 0x00C0 && cp <= 0x024F) ||   // Latin-1 + Latin Extended-A/B
           (cp >= 0x0250 && cp <= 0x02AF) ||   // IPA extensions
           // Spacing Modifier Letters: the Lm runs only. The Sk members of the
           // block (U+02C2–02C5, U+02D2–02DF, …) are symbols, not letters, and
           // stay out. Font::AFM keys its encoding table on ˆ and ˇ.
           (cp >= 0x02B0 && cp <= 0x02C1) || (cp >= 0x02C6 && cp <= 0x02D1) ||
           (cp >= 0x02E0 && cp <= 0x02E4) || cp == 0x02EC || cp == 0x02EE ||
           (cp >= 0x0370 && cp <= 0x03FF) ||   // Greek (π α β γ τ …)
           (cp >= 0x0400 && cp <= 0x04FF) ||   // Cyrillic
           (cp >= 0x0531 && cp <= 0x058F) ||   // Armenian
           (cp >= 0x05D0 && cp <= 0x05EA) ||   // Hebrew letters
           (cp >= 0x0620 && cp <= 0x064A) ||   // Arabic letters
           (cp >= 0x1D00 && cp <= 0x1DBF) ||   // phonetic extensions
           (cp >= 0x1E00 && cp <= 0x1FFF) ||   // Latin Extended Additional + Greek Extended
           (cp >= 0x2100 && cp <= 0x214F) ||   // letterlike symbols (ℓ ℮ …)
           (cp >= 0x3040 && cp <= 0x30FF) ||   // Hiragana / Katakana
           (cp >= 0x3400 && cp <= 0x9FFF) ||   // CJK
           (cp >= 0xAC00 && cp <= 0xD7A3) ||   // Hangul
           (cp >= 0xFB00 && cp <= 0xFB4F) ||   // alphabetic presentation forms (ﬁ ﬂ …)
           (cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A) || // fullwidth A-Z a-z (ｆｏｏ)
           (cp >= 0xFF66 && cp <= 0xFFDC) ||   // halfwidth katakana/hangul letters
           (cp >= 0x10000) ||                   // astral letters (emoji/rare scripts, best effort)
           // …and ANYTHING ELSE the list above does not name, asked of the UCD
           // rather than added to it. The ranges stay as a no-allocation fast
           // path for the scripts that actually turn up; this is the backstop,
           // and it is the difference between a table that is nearly right and
           // one that is right.
           //
           // What it was missing: the whole U+0900-U+1CFF span — Devanagari,
           // Bengali, every Indic and South-East Asian script, Georgian,
           // Ethiopic, Cherokee. `RakuDoc::Numeration` keys a hash on
           // `:ह<hi>` and `:ব<bn>` beside `:大<zh>`, and the CJK ones parsed
           // while the Indic ones did not.
           //
           // `L*` is Lu/Ll/Lt/Lm/Lo; `Nl` is the letter-numbers (Roman
           // numerals, U+2160…), which Raku also accepts in a name.
           isUcdLetter(cp);
}
// Combining marks are valid identifier-CONTINUE characters (e.g. $ẛ̣).
static bool isIdentMarkCP(uint32_t c) {
    return (c >= 0x0300 && c <= 0x036F) || (c >= 0x0483 && c <= 0x0489) ||
           (c >= 0x0591 && c <= 0x05BD) || (c >= 0x0610 && c <= 0x061A) ||
           (c >= 0x064B && c <= 0x065F) ||
           (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF) ||
           (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE20 && c <= 0xFE2F) ||
           // …and every other mark the UCD names (Mn/Mc/Me). The ranges above
           // missed the Indic vowel signs: `$पहला` ends in U+093E (Mc), and
           // the name stopped one codepoint short of it.
           (c >= 0x0900 && [&] { const std::string gc = uniGeneralCategory(c);
                                 return !gc.empty() && gc[0] == 'M'; }());
}

// decode the UTF-8 codepoint at s[i]; `len` gets its byte length
static uint32_t cpAt(const std::string& s, size_t i, int& len) {
    unsigned char b = (unsigned char)s[i];
    len = utf8Len(b);
    if (len == 1 || i + len > s.size()) { len = 1; return b; }
    uint32_t cp = b & (0xFF >> (len + 1));
    for (int k = 1; k < len; k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
    return cp;
}

// The closer of a Unicode delimiter `D` (one UTF-8 character), or `D` itself
// when it pairs with nothing and so closes itself. Any Unicode OPEN-punctuation
// delimiter (category Ps, plus the U+301D reversed-double-prime quote) closes
// with its mirrored glyph, across the CJK, fullwidth, vertical and ornate
// families; the curly quotes pair up by shape; « closes with ».
static std::string uniDelimCloser(const std::string& D) {
    const int dlen = (int)D.size();
    uint32_t cp = (unsigned char)D[0] & (0xFF >> (dlen + 1));
    for (int k = 1; k < dlen; k++) cp = (cp << 6) | ((unsigned char)D[k] & 0x3F);
    uint32_t cc;
    // ‘ and the low ‚ both close with ’, “ and „ with ”
    if (cp == 0x2018 || cp == 0x201A) cc = 0x2019;
    else if (cp == 0x201C || cp == 0x201E) cc = 0x201D;
    else if (cp == 0xAB) cc = 0xBB; // « … » (an initial quote, not Ps)
    else if (cp == 0x2039) cc = 0x203A; // ‹ … ›, the single guillemets, likewise
    else if (uniGeneralCategory(cp) == "Ps" || cp == 0x301D) {
        // The closer is the MIRRORED glyph, not blindly cp+1: the tick
        // brackets cross over (⦍ U+298D closes with ⦐ U+2990, ⦏ U+298F
        // with ⦎ U+298E), and cp+1 picked the other pair's closer — the
        // scan then ran to end of input. U+301D 〝 has no mirror; its
        // closer really is cp+1.
        int32_t mir = uniBidiMirror(cp);
        cc = mir >= 0 ? (uint32_t)mir : cp + 1;
    }
    else return D;
    std::string DC;
    if (cc < 0x800) { DC += (char)(0xC0 | (cc >> 6)); DC += (char)(0x80 | (cc & 0x3F)); }
    else if (cc < 0x10000) { DC += (char)(0xE0 | (cc >> 12)); DC += (char)(0x80 | ((cc >> 6) & 0x3F)); DC += (char)(0x80 | (cc & 0x3F)); }
    else { DC += (char)(0xF0 | (cc >> 18)); DC += (char)(0x80 | ((cc >> 12) & 0x3F)); DC += (char)(0x80 | ((cc >> 6) & 0x3F)); DC += (char)(0x80 | (cc & 0x3F)); }
    return DC;
}

// `q`'s escapes on the text between its delimiters: `\\` is one backslash and a
// backslash before `open` or `close` (a repeated run whole, as written) is that
// delimiter; every other backslash stays. An empty delimiter matches nothing.
// The parser applies it to the words of a `qw` list as well.
std::string qUnescape(const std::string& s, const std::string& open, const std::string& close) {
    std::string r;
    r.reserve(s.size());
    for (size_t k = 0; k < s.size(); k++) {
        if (s[k] == '\\' && k + 1 < s.size()) {
            if (s[k + 1] == '\\') { r += '\\'; k++; continue; }
            const std::string* hit = nullptr;
            for (const std::string* dl : {&close, &open})
                if (!hit && !dl->empty() && s.compare(k + 1, dl->size(), *dl) == 0) hit = dl;
            if (hit) { r += *hit; k += hit->size(); continue; }
        }
        r += s[k];
    }
    return r;
}

// The precedence and associativity traits a declaration of `infix:<…>` writes
// between its name and its body (`decl`), read off a module's raw source for
// the file that imports it (Parser::takeModule), as (trait, argument) pairs the
// way Parser::applyInfixTrait takes them: the operator a precedence trait names
// as written (`&infix:<&&>`, `&[**]`, `*` from `is tighter<*>`), or the
// associativity's word (`is assoc<right>`, `is assoc('non')`).
std::vector<std::pair<std::string, std::string>> infixTraitsIn(const std::string& decl) {
    std::vector<std::pair<std::string, std::string>> out;
    auto wordCh = [](char c) { return ascii::isalnum((unsigned char)c) || c == '_' || c == '-'; };
    for (size_t p = decl.find("is"); p != std::string::npos; p = decl.find("is", p + 2)) {
        if ((p > 0 && wordCh(decl[p - 1])) || p + 2 >= decl.size() || !ascii::isspace((unsigned char)decl[p + 2])) continue;
        size_t q = p + 2;
        while (q < decl.size() && ascii::isspace((unsigned char)decl[q])) q++;
        const size_t w = q;
        while (q < decl.size() && wordCh(decl[q])) q++;
        const std::string trait = decl.substr(w, q - w);
        if (trait != "tighter" && trait != "looser" && trait != "equiv" && trait != "assoc") continue;
        std::string arg;
        if (q < decl.size() && decl[q] == '(') {   // `is equiv( &infix:<(&)> )`: to the MATCHING paren
            size_t e = q;
            for (int depth = 0; e < decl.size(); e++)
                if (decl[e] == '(') depth++;
                else if (decl[e] == ')' && --depth == 0) break;
            arg = decl.substr(q + 1, e - q - 1);
        }
        else if (q < decl.size() && decl[q] == '<') {
            size_t e = decl.find('>', q + 1);
            arg = decl.substr(q + 1, e == std::string::npos ? std::string::npos : e - q - 1);
        }
        size_t b = arg.find_first_not_of(" \t\n'\""), e = arg.find_last_not_of(" \t\n'\"");
        out.push_back({trait, b == std::string::npos ? std::string() : arg.substr(b, e - b + 1)});
    }
    return out;
}

// The same traits read off a routine declaration's own TOKENS, `from` up to
// its body (Parser::parseSub), for `.prec` at run time: flat (trait, argument)
// pairs, the argument the operator as written (`&infix:<+>`, `&[*]`, `*` from
// `is tighter<*>`) or the associativity's word (`left`, from `is assoc<left>`
// or `is assoc('left')`).
std::vector<std::string> precTraitsOfTokens(const std::vector<Token>& t, size_t from, size_t to) {
    std::vector<std::string> out;
    for (size_t i = from; i + 2 < to && i + 2 < t.size(); i++) {
        if (!(t[i].kind == Tok::Ident && t[i].text == "is" && t[i + 1].kind == Tok::Ident)) continue;
        const std::string& tr = t[i + 1].text;
        if (tr != "tighter" && tr != "looser" && tr != "equiv" && tr != "assoc") continue;
        const Token& a = t[i + 2];
        std::string arg;
        if (a.kind == Tok::QwList) arg = a.text;
        else if (a.kind == Tok::LParen || (a.kind == Tok::Op && a.text == "<")) {
            const bool paren = a.kind == Tok::LParen;
            int depth = 1;
            for (size_t k = i + 3; k < to && k < t.size(); k++) {
                if (paren && t[k].kind == Tok::LParen) depth++;
                if ((paren && t[k].kind == Tok::RParen && --depth == 0) || (!paren && t[k].kind == Tok::Op && t[k].text == ">")) break;
                // (`is equiv<+>` lexes its `+>` whole: the `>` closes it)
                if (!paren && t[k].kind == Tok::Op && t[k].text.size() > 1 && t[k].text.back() == '>') { arg += t[k].text.substr(0, t[k].text.size() - 1); break; }
                arg += t[k].text;
            }
        }
        else continue;
        size_t b = arg.find_first_not_of(" \t'\""), e = arg.find_last_not_of(" \t'\"");
        out.push_back(tr);
        out.push_back(b == std::string::npos ? std::string() : arg.substr(b, e - b + 1));
    }
    return out;
}

// A file may DECLARE its own operators and terms, and a spelling that the
// built-in rules would cut apart has to be one token: `%%%` lexed as `%%` then
// `%` (so `5 %%% 2` divided by an empty hash), `!≃` as `!` then `≃`, `T+` as
// the word `T` then plus, `e²ˣ` as `e` squared then a stray `ˣ`. Collect the
// declared spellings up front, from every bracket form (`<…>`, `«…»`, `<<…>>`,
// `["…"]`, `[$constant]`), and try them longest first ahead of everything else.
// A spelling that already lexes as ONE identifier (`infix:<avg>`) is left to the
// word rules, and a one-codepoint operator is always lexed whole. Only THIS
// file's declarations are visible here; an imported one still needs its
// module's own parse.
void Lexer::scanUserOps() {
    // Only a declaration written as CODE declares: `"our sub term:<$x>"` in a
    // string, or `sub prefix:</>` in pod or a comment, is text (#314)
    const std::vector<bool> code = codeBytes(src_);
    for (size_t p = src_.find("infix:<"); p != std::string::npos; p = src_.find("infix:<", p + 1)) {
        size_t b = p + 7, e = b;
        while (e < src_.size() && (ascii::isalnum((unsigned char)src_[e]) || src_[e] == '_' || src_[e] == '-')) e++;
        if (e > b && e < src_.size() && src_[e] == '>') infixWordsInSrc_.insert(src_.substr(b, e - b));
    }
    // `sub circumfix:<w ">` — a closer that is a double quote. In TERM position
    // `"` still opens a string; right after a term it can only be the closer.
    for (size_t p = src_.find("circumfix:<"); p != std::string::npos; p = src_.find("circumfix:<", p + 1)) {
        if (!code[p]) continue;
        size_t close = src_.find('>', p + 11);
        if (close == std::string::npos) continue;
        std::string in = src_.substr(p + 11, close - p - 11);
        size_t sp = in.find_last_of(" \t");
        if (sp != std::string::npos && in.substr(sp + 1) == "\"")
            dquoteCloserAt_ = std::min(dquoteCloserAt_, close + 1);
    }
    // `circumfix:<<$x>>` / `<< {sym} >>` — the parts live in a constant
    for (size_t p = src_.find("circumfix:<<"); p != std::string::npos; p = src_.find("circumfix:<<", p + 1)) {
        if (!code[p]) continue;
        size_t close = src_.find(">>", p + 12);
        if (close == std::string::npos) continue;
        std::string in = src_.substr(p + 12, close - p - 12);
        size_t a = in.find_first_not_of(" {"), z = in.find_last_not_of(" }");
        if (a == std::string::npos) continue;
        std::string var = in.substr(a, z - a + 1);
        std::string val = constantStringFor(src_, var);
        size_t i = 0;
        while (i < val.size()) {
            while (i < val.size() && val[i] == ' ') i++;
            size_t j = val.find(' ', i);
            std::string part = val.substr(i, j == std::string::npos ? std::string::npos : j - i);
            if (part.size() == 1 && std::strchr("@$", part[0]) && userSigilOps_.find(part[0]) == std::string::npos)
                userSigilOps_ += part[0];
            else if (part.size() > 1) noteUserOp(part, false);
            if (j == std::string::npos) break;
            i = j;
        }
    }
    // `circumfix:["@", "@"]` — quoted parts; a SIGIL among them is an operator
    // where no variable can start (see userSigilOps_)
    for (size_t p = src_.find("circumfix:["); p != std::string::npos; p = src_.find("circumfix:[", p + 1)) {
        if (!code[p]) continue;
        size_t close = src_.find(']', p + 11);
        if (close == std::string::npos) continue;
        std::string in = src_.substr(p + 11, close - p - 11);
        for (size_t i = 0; i < in.size(); i++) {
            if (in[i] != '"' && in[i] != '\'') continue;
            size_t e = in.find(in[i], i + 1);
            if (e == std::string::npos) break;
            std::string part = in.substr(i + 1, e - i - 1);
            if (part.size() == 1 && std::strchr("@$", part[0]) && userSigilOps_.find(part[0]) == std::string::npos)
                userSigilOps_ += part[0];
            i = e;
        }
    }
    for (const char* cat : {"infix:", "prefix:", "postfix:", "term:"}) {
        const size_t cl = std::strlen(cat);
        const bool term = cat[0] == 't';
        for (size_t p = src_.find(cat); p != std::string::npos; p = src_.find(cat, p + 1)) {
            if (p > 0 && (rakuIdentCont(src_[p - 1]) || src_[p - 1] == '-')) continue; // `myinfix:`
            size_t b = p;
            while (b > 0 && ascii::isspace((unsigned char)src_[b - 1])) b--;
            if (b > 0 && (src_[b - 1] == '\\' || src_[b - 1] == '&')) {   // `my \term:<…>`
                b--;
                while (b > 0 && ascii::isspace((unsigned char)src_[b - 1])) b--;
            }
            bool decl = false;
            for (const char* kw : {"sub", "multi", "proto", "only", "my", "our", "constant"}) {
                size_t kl = std::strlen(kw);
                if (b >= kl && src_.compare(b - kl, kl, kw) == 0 &&
                    (b == kl || !ascii::isalnum((unsigned char)src_[b - kl - 1]))) { decl = true; break; }
            }
            // …and the declaration is code: not text in a comment ("`sub prefix:</>`
            // takes the slash" otherwise disables `/…/` for everything below it), pod,
            // a string or a heredoc
            if (!decl || !code[p]) continue;
            size_t o = p + cl;
            std::string name;
            const size_t close = readOpName(src_, o, name);
            if (close == std::string::npos) continue;
            // `sub prefix:</>` (PDF::API6's PDF-name maker, `/'Outlines'`) takes
            // the slash away from the regex literal for the rest of the file.
            // One character, so the table lexes it whole already — what it needs
            // is for the bare-`/` regex scan to stop claiming it.
            if (name == "/" && std::strcmp(cat, "prefix:") == 0)
                slashPrefixAt_ = std::min(slashPrefixAt_, close + 1);
            // a WORD infix this file declares (`infix:<dot>`) is a word the
            // `»dot«` hyper form may wrap, like the built-in `»max«`
            if (!term && std::strcmp(cat, "infix:") == 0 &&
                !name.empty() && rakuIdentStart(name[0]) &&
                std::all_of(name.begin(), name.end(), [](char c) { return rakuIdentCont(c); }))
                userWordInfix_.insert(name);
            if (cat[0] == 'p' && cat[1] == 'o') userPostfixOps_.insert(name);
            noteUserOp(name, term);
        }
    }
}

// Is `name` a spelling the built-in rules would split, so that it lexes whole
// only once noted? Not a word (the identifier rule reads that whole already),
// not one codepoint unless it is a TERM (which lexes as a name), and not one of
// the two set operators spelled with a word. noteUserOp keeps exactly these;
// Parser::takeModule asks it of a module's operators, to know whether the
// importing unit has to be lexed again.
bool lexesSplitUnlessNoted(const std::string& name, bool term) {
    auto wordish = [](const std::string& n) {
        for (size_t i = 0; i < n.size();) {
            unsigned char c = (unsigned char)n[i];
            if (c < 0x80) {
                // `-`/`'` join two word parts, never end one: `T-` is not a word
                if (c == '-' || c == '\'') {
                    if (i == 0 || i + 1 >= n.size()) return false;
                    unsigned char d = (unsigned char)n[i + 1];
                    if (!(d >= 0x80 || rakuIdentStart((char)d))) return false;
                }
                else if (!(ascii::isalnum(c) || c == '_')) return false;
                i++;
            } else {
                int l; uint32_t cp = cpAt(n, i, l);
                if (!(isLetterCP(cp) || isIdentMarkCP(cp))) return false;
                i += l;
            }
        }
        return true;
    };
    if (name.empty() || name.find_first_of(" \t\n") != std::string::npos) return false;
    if (wordish(name)) return false;
    int l0; cpAt(name, 0, l0);
    if (!term && (size_t)l0 == name.size()) return false;   // one codepoint: already whole
    // The two set operators spelled with a word are the built-in's, and
    // the built-in rules own them (`multi infix:<(elem)>` redeclares).
    return name != "(elem)" && name != "(cont)";
}

void Lexer::noteUserOp(const std::string& name, bool term) {
    if (!term && name.size() == 1 && std::strchr("@$", name[0]) && userSigilOps_.find(name[0]) == std::string::npos)
        userSigilOps_ += name[0];
    if (!lexesSplitUnlessNoted(name, term)) return;
    if (std::find(userOps_.begin(), userOps_.end(), name) == userOps_.end()) {
        userOps_.push_back(name);
        std::stable_sort(userOps_.begin(), userOps_.end(),
                         [](const std::string& x, const std::string& y) { return x.size() > y.size(); });
    }
    if (term) userTerms_.insert(name);
}

// A declared spelling at the start of a token, ahead of every other rule: one
// that begins like a WORD (`T+`, `e²ˣ`), a SIGIL (`@@`) or a paren (`(C)`)
// would be claimed by those rules before lexOperator ever saw it, and a TERM
// (`•`) is a name, not an operator. The word-like ones must start and end on a
// boundary, or `T+` would split `MyT+1` and `x•` would split `max•`.
// The multi-character operators the lexer knows, longest-match order.
static const char* kLexOps[] = {
    "==>", "<==", // feed operators (before == / <=)
    "!!!", "???", "^...^", "^...", "...^", "...", "^..^", "..^", "^..", // ^... before ^.. (greedy)
    "!===", // negated value identity (before !== / ===)
    "!=:=", // negated container identity (before != / =:=) — JSON::Class
    "!=~=", // negated approximate equality (before != / =~=) — PDF::Content::Matrix
    // container-typed assignment: `$x =@= LIST` assigns with ARRAY semantics
    // whatever the target's sigil is, `=%=` with Hash, `=$=` with item. Before
    // `=~=`/`==`/`=>` so the three-character form wins, and before `%=`, which
    // would otherwise split `=%=` into `=` and a modulo-assign.
    "=$=", "=@=", "=%=",
    "=~=", "≅", "===", "!==", "!%%", "**=", "//=", "||=", "&&=", "^^=", "<=>", "<<=", ">>=", "!~~",
    // bitwise/boolean (numeric +&/+|/+^, string ~&/~|/~^, boolean ?&/?|/?^) before single + ? ~.
    // NB: the shift forms +</+>/~</~> are deliberately omitted — `<`/`>` collide with
    // word-lists (`+<a b>`), operator-name brackets, and comparison in one-pass parsing.
    "+&", "+|", "+^", "~&", "~|", "~^", "?&", "?|", "?^", "+>", "~>",
    "??", "!!", "**", "//", "||", "&&", "^^", "==", "!=", "<=", ">=", "~~", "=>",
    "-->", "<->", "->", "=:=", ":=", "++", "--", "+=", "-=", "*=", "/=", "~=", "%%", "%=",
    "..", "::", "<<", ">>",
};

// kLexOps by first byte, each bucket in the table's own order (so the longest
// spelling still wins: two spellings that can both match share their first
// byte), with the lengths taken once. Most bytes start no entry at all.
struct LexOpIndex {
    struct Entry { const char* op; unsigned char len; };
    std::vector<Entry> byFirst[256];
    LexOpIndex() {
        for (const char* op : kLexOps)
            byFirst[(unsigned char)op[0]].push_back({op, (unsigned char)std::strlen(op)});
    }
};
static const LexOpIndex& lexOpIndex() {
    static const LexOpIndex ix;
    return ix;
}

bool Lexer::userOpIsAssignPrefix(const std::string& uo) const {
    size_t e = pos_ + uo.size();
    if (e >= src_.size() || src_[e] != '=') return false;
    // …only for a BUILT-IN spelling a file redeclares; a new one (`%%%=`) is
    // its own operator and then `=`, the assignment metaop over it
    for (const auto& x : lexOpIndex().byFirst[(unsigned char)uo[0]])
        if (uo.size() == x.len && uo.compare(0, x.len, x.op) == 0) return true;
    return false;
}

size_t Lexer::builtinOpLenHere() const {
    size_t best = 0;
    if (pos_ >= src_.size()) return 0;
    for (const auto& e : lexOpIndex().byFirst[(unsigned char)src_[pos_]]) {
        const size_t n = e.len;
        if (n > best && src_.compare(pos_, n, e.op) == 0) best = n;
    }
    return best;
}

// May a `(op)` set operator be glued to what we just lexed? Only after a metaop
// letter (`Z(|)`) or another operator — never after a name, where the parens are
// that name's argument list.
static bool setOpFollows(const std::vector<Token>& out) {
    if (out.empty()) return true;
    const Token& pv = out.back();
    if (pv.kind == Tok::Ident) {
        if (pv.text.empty() || pv.text.size() > 2) return false;
        for (char c : pv.text) if (c != 'Z' && c != 'X' && c != 'R' && c != 'S') return false;
        return true;
    }
    return pv.kind == Tok::Op || pv.kind == Tok::Comma || pv.kind == Tok::LParen ||
           pv.kind == Tok::LBracket || pv.kind == Tok::LBrace;
}

// After a routine declarator (`sub (|) {…}`, `proto f (|)`) a `(` opens a
// SIGNATURE, so `(|)` there is one anonymous capture, not a set operator.
static bool afterRoutineDeclarator(const std::vector<Token>& out) {
    auto isDecl = [](const Token& k) {
        return k.kind == Tok::Ident &&
               (k.text == "sub" || k.text == "method" || k.text == "submethod" ||
                k.text == "multi" || k.text == "proto" || k.text == "only");
    };
    size_t n = out.size();
    return (n >= 1 && isDecl(out[n - 1])) ||
           (n >= 2 && out[n - 1].kind == Tok::Ident && isDecl(out[n - 2]));
}

bool Lexer::tryUserOpToken(std::vector<Token>& out, bool spaced) {
    if (userOps_.empty()) return false;
    // tight after a word, a spelling that STARTS like a word would split one
    // (`MyT+1`); a symbolic one is fine there: `3'bar1'` is a postfix on 3
    const bool afterWord = pos_ > 0 && !spaced &&
        (rakuIdentCont(src_[pos_ - 1]) || (unsigned char)src_[pos_ - 1] >= 0x80);
    // (a non-ASCII start is word-like only when it is a LETTER: `↑↑` after a
    // digit is an infix, `e²ˣ` after one would split a word)
    auto wordish0 = [](const std::string& uo) {
        if ((unsigned char)uo[0] < 0x80) return rakuIdentStart(uo[0]);
        int l; uint32_t cp = cpAt(uo, 0, l);
        return isLetterCP(cp) || isIdentMarkCP(cp);
    };
    if (!out.empty() && out.back().kind == Tok::Op && out.back().text == "." && !spaced) return false;
    // a metaop over a WORD-shaped spelling, `RT+` / `XT*`: one name, which the
    // parser splits into the metaop letters and the declared operator
    if (!afterWord) {
        size_t k = 0;
        while (pos_ + k < src_.size() && (src_[pos_ + k] == 'R' || src_[pos_ + k] == 'X' ||
                                          src_[pos_ + k] == 'Z')) k++;
        if (k > 0)
            for (const std::string& uo : userOps_) {
                if (!rakuIdentStart(uo[0]) || userTerms_.count(uo) ||
                    src_.compare(pos_ + k, uo.size(), uo) != 0) continue;
                std::string all = src_.substr(pos_, k + uo.size());
                for (size_t n = 0; n < all.size(); n++) advance();
                Token t = make(Tok::Ident, all);
                t.spaceBefore = spaced;
                out.push_back(t);
                return true;
            }
    }
    // a declared `(…)` spelling yields where the built-in set operators do: glued
    // to a name it is that name's argument list (`f(|)`), and after a routine
    // declarator a signature — `proto f(|)` in a file that declares
    // `infix:<(|)>` had read as `proto f` and an infix, so the proto took no
    // arguments at all (issue #60)
    const bool parenOpensArgs = afterRoutineDeclarator(out) ||
        (!spaced && !out.empty() && out.back().kind == Tok::Ident && !setOpFollows(out));
    // the longest BUILT-IN operator spelled here: a declared `infix:<..>` must
    // not cut the `..^` of `1..^5` in two (measured once a declared one matches)
    size_t builtinLen = (size_t)-1;
    for (const std::string& uo : userOps_) {
        if (src_.compare(pos_, uo.size(), uo) != 0) continue;
        if (uo[0] == '(' && parenOpensArgs) continue;
        if (builtinLen == (size_t)-1) builtinLen = builtinOpLenHere();
        if (builtinLen > uo.size()) continue;
        if (afterWord && wordish0(uo)) continue;
        bool isTerm = userTerms_.count(uo) != 0;
        // `$v **= 3` in a file that redeclares `infix:<**>`: an ASCII spelling
        // followed by `=` is its compound assignment, which the table lexes whole
        if (!isTerm && userOpIsAssignPrefix(uo)) continue;
        // ends on a word character: the next one must not continue it
        size_t e = pos_ + uo.size();
        if (e < src_.size()) {
            unsigned char last = (unsigned char)uo.back();
            bool wordEnd = last < 0x80 && rakuIdentCont((char)last);
            if (last >= 0x80) {   // the last CODEPOINT decides: a letter, not a `↑`
                size_t b = uo.size() - 1;
                while (b > 0 && ((unsigned char)uo[b] & 0xC0) == 0x80) b--;
                int l; uint32_t cp = cpAt(uo, b, l);
                wordEnd = isLetterCP(cp) || isIdentMarkCP(cp);
            }
            if (wordEnd) {
                if (rakuIdentCont(src_[e])) continue;
                if ((unsigned char)src_[e] >= 0x80) {
                    int l; uint32_t cp = cpAt(src_, e, l);
                    if (isLetterCP(cp) || isIdentMarkCP(cp)) continue;
                }
            }
        }
        for (size_t k = 0; k < uo.size(); k++) advance();
        Token t = make(isTerm ? Tok::Ident : Tok::Op, uo);
        t.spaceBefore = spaced;
        out.push_back(t);
        return true;
    }
    return false;
}

void Lexer::skipWhitespaceAndComments() {
    for (;;) {
        char c = peek();
        bool atLineStart = (col_ == 1);
        // A pending heredoc owns the rest of the line: tokenize() fills its body
        // when it sees the newline that ends the marker line, and processHeredocs
        // reads the body starting from that newline. So stop here rather than
        // consuming it — otherwise anything between the marker and the line end
        // (`q:to/A/;  # note`, or just trailing spaces) carries the skipper into
        // the body, and the heredoc silently loses its first line to the token
        // stream. Only the newline is withheld; the spaces and the comment before
        // it are still skipped by the iterations that got us here.
        if (c == '\n' && !pendingHeredocs_.empty()) return;
        // a version-control CONFLICT MARKER at the start of a line: note it and
        // skip the whole conflict, through its `>>>>>>>` line — the unit then
        // fails with "Found a version control conflict marker" (tokenizeImpl)
        if (atLineStart && c == '<' && src_.compare(pos_, 7, "<<<<<<<") == 0 &&
            (pos_ + 7 >= src_.size() || src_[pos_ + 7] == ' ' || src_[pos_ + 7] == '\n' ||
             src_[pos_ + 7] == '\r')) {
            vcsConflicts_.push_back(line_);
            for (;;) {
                while (!eof() && peek() != '\n') advance();
                if (eof()) break;
                advance();   // the newline
                if (src_.compare(pos_, 7, ">>>>>>>") == 0) {
                    while (!eof() && peek() != '\n') advance();
                    break;
                }
            }
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
            c == '\v' || c == '\f') { // VT (U+000B), FF (U+000C)
            advance();
            continue;
        }
        // Unicode whitespace beyond ASCII (UTF-8 multibyte): NEL, NBSP, OGHAM
        // SPACE, the U+2000..200A run, LINE/PARAGRAPH SEPARATOR, NARROW/MEDIUM/
        // IDEOGRAPHIC spaces. Treated as token separators like ordinary space.
        {
            // The non-breaking spaces — NBSP (U+00A0), FIGURE SPACE (U+2007),
            // NARROW NBSP (U+202F) — separate tokens like any other whitespace,
            // so `my<NBSP>@x` declares @x. Inside a bare `< … >` they are left
            // intact instead: readAngleWords glues tokens that carry no
            // spaceBefore, so skipping them there would split `<a<NBSP>b>` into
            // two words where Rakudo keeps one. (The q-family spellings —
            // `qw[…]`, `«…»` — reach the parser as one raw blob and draw the
            // same line in uniWsLen's `breaking` argument.)
            const bool breaking = angleWords_ > 0;
            unsigned char b0 = (unsigned char)c, b1 = (unsigned char)peek(1), b2 = (unsigned char)peek(2);
            int uws = 0;
            if (b0 == 0xC2 && b1 == 0x85) uws = 2;                            // NEL
            else if (b0 == 0xC2 && b1 == 0xA0) uws = breaking ? 0 : 2;        // NBSP (non-breaking)
            else if (b0 == 0xE1 && b1 == 0x9A && b2 == 0x80) uws = 3;         // OGHAM SPACE MARK
            else if (b0 == 0xE2 && b1 == 0x80 && b2 == 0x87) uws = breaking ? 0 : 3; // FIGURE SPACE (non-breaking)
            else if (b0 == 0xE2 && b1 == 0x80 && b2 == 0xAF) uws = breaking ? 0 : 3; // NARROW NBSP (non-breaking)
            else if (b0 == 0xE2 && b1 == 0x80 &&
                     ((b2 >= 0x80 && b2 <= 0x8A) || b2 == 0xA8 || b2 == 0xA9)) uws = 3; // U+2000..200A, LS, PS
            else if (b0 == 0xE2 && b1 == 0x81 && b2 == 0x9F) uws = 3;         // MEDIUM MATH SPACE (U+205F)
            else if (b0 == 0xE3 && b1 == 0x80 && b2 == 0x80) uws = 3;         // IDEOGRAPHIC SPACE (U+3000)
            if (uws) { for (int k = 0; k < uws; k++) advance(); continue; }
        }
        // unspace: backslash + whitespace run is ignored and JOINS the tokens
        // (`.doit\ ()` parses like `.doit()` — the next token is not spaceBefore).
        // Not inside a bare `< … >` word list: there a backslash is only a
        // character, and `<$\ $|>` is the two words `$\` and `$|`.
        if (c == '\\' && angleWords_ == 0) {
            // unspace also joins across Unicode whitespace, not just ASCII. An
            // unspace run is never word-quote content, so the non-breaking
            // spaces count here unconditionally: `foo\<NBSP>.lc` is `foo().lc`.
            auto uwsAt = [&](int off) -> int {
                unsigned char a0 = (unsigned char)peek(off), a1 = (unsigned char)peek(off + 1), a2 = (unsigned char)peek(off + 2);
                if (a0 == ' ' || a0 == '\t' || a0 == '\n' || a0 == '\r' || a0 == '\v' || a0 == '\f') return 1;
                if (a0 == 0xC2 && (a1 == 0x85 || a1 == 0xA0)) return 2;       // NEL, NBSP
                if (a0 == 0xE1 && a1 == 0x9A && a2 == 0x80) return 3;         // OGHAM
                if (a0 == 0xE2 && a1 == 0x80 && ((a2 >= 0x80 && a2 <= 0x8A) || a2 == 0xA8 || a2 == 0xA9 || a2 == 0xAF)) return 3;
                if (a0 == 0xE2 && a1 == 0x81 && a2 == 0x9F) return 3;
                if (a0 == 0xE3 && a1 == 0x80 && a2 == 0x80) return 3;
                return 0;
            };
            // an embedded comment counts as unspace-able whitespace: `4\#`(quux).sqrt`
            // (…or any Unicode OPEN bracket: `#`〝 comment 〞`)
            auto uniOpenAt = [&](size_t p, uint32_t& cp, int& dlen) -> bool {
                if (p >= src_.size() || (unsigned char)src_[p] < 0x80) return false;
                unsigned char b0 = (unsigned char)src_[p];
                dlen = b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : 2;
                if (p + dlen > src_.size()) return false;
                cp = b0 & (0xFF >> (dlen + 1));
                for (int k = 1; k < dlen; k++) cp = (cp << 6) | ((unsigned char)src_[p + k] & 0x3F);
                return uniGeneralCategory(cp) == "Ps" || cp == 0x301D;
            };
            auto embCommentAt = [&](int off) -> bool {
                if (!(peek(off) == '#' && peek(off + 1) == '`')) return false;
                if (peek(off + 2) == '(' || peek(off + 2) == '[' || peek(off + 2) == '{' || peek(off + 2) == '<') return true;
                uint32_t cp = 0; int dl;
                if (uniOpenAt(pos_ + off + 2, cp, dl)) return true;
                return cp == 0xAB || cp == 0x2039;   // « and ‹ open one too (Pi, not Ps)
            };
            // zero-width unspace before a postfix dot: `"xxxxxx"\.chars`
            if (peek(1) == '.' && !ascii::isdigit((unsigned char)peek(2))) {
                advance(); // backslash only; the '.' stays tight
                unspaceEnd_ = pos_;
                continue;
            }
            // …and before a call's paren, straight after the name or term it
            // calls: `abs\(42)`, `A::foo\(42)`. Anywhere else (`f(\(1))`,
            // `= \(1)`) the backslash makes a Capture, so the byte before it
            // decides.
            // (…and so before a postfix `++`/`--` or a `«…»` subscript: `$x\++`,
            // `%h\«b»`)
            const bool postfixNext = peek(1) == '(' || (peek(1) == '+' && peek(2) == '+') ||
                                     (peek(1) == '-' && peek(2) == '-') ||
                                     ((unsigned char)peek(1) == 0xC2 && (unsigned char)peek(2) == 0xAB);
            if (postfixNext && pos_ > 0 &&
                (rakuIdentCont(src_[pos_ - 1]) || src_[pos_ - 1] == ')' || src_[pos_ - 1] == ']')) {
                advance(); // backslash only; the '(' stays tight
                unspaceEnd_ = pos_;
                continue;
            }
            // `foo \ .lc` — after a NAME and a space the backslash is the
            // Capture prefix of the listop's argument, not an unspace
            bool afterSpacedName = false;
            if (pos_ > 1 && (src_[pos_ - 1] == ' ' || src_[pos_ - 1] == '\t')) {
                size_t k = pos_ - 1;
                while (k > 0 && (src_[k] == ' ' || src_[k] == '\t')) k--;
                size_t e = k + 1;
                while (k > 0 && (rakuIdentCont(src_[k]) || src_[k] == '-')) k--;
                size_t b = (rakuIdentCont(src_[k]) || src_[k] == '-') ? k : k + 1;
                if (b < e && rakuIdentStart(src_[b]) && ascii::isalpha((unsigned char)src_[b]) &&
                    !(b > 0 && std::strchr("$@%&.!^*?:", src_[b - 1])))
                    afterSpacedName = true;
            }
            if (!afterSpacedName && (uwsAt(1) || embCommentAt(1))) {
                advance(); // backslash
                for (;;) {
                    if (int w = uwsAt(0)) {
                        const bool nl = peek() == '\n';
                        for (int k = 0; k < w; k++) advance();
                        // an abbreviated/paragraph pod block (`=for comment`) at the
                        // start of a line runs to the next blank line
                        if (nl && peek() == '=' && src_.compare(pos_, 5, "=for ") == 0) {
                            size_t e = src_.find("\n\n", pos_);
                            size_t stop = e == std::string::npos ? src_.size() : e + 1;
                            while (pos_ < stop) advance();
                            continue;
                        }
                        // a pod block at the start of a line is whitespace too
                        if (nl && peek() == '=' && src_.compare(pos_, 7, "=begin ") == 0) {
                            size_t ne = src_.find('\n', pos_);
                            std::string blk = src_.substr(pos_ + 7, (ne == std::string::npos ? src_.size() : ne) - pos_ - 7);
                            size_t we = blk.find_first_of(" \t\r");
                            std::string name = blk.substr(0, we);
                            std::string endTag = "\n=end " + name;
                            size_t e = src_.find(endTag, pos_);
                            if (!name.empty() && e != std::string::npos) {
                                size_t stop = src_.find('\n', e + endTag.size());
                                if (stop == std::string::npos) stop = src_.size();
                                while (pos_ < stop) advance();
                            }
                        }
                        continue;
                    }
                    // an end-of-line comment inside the run
                    if (peek() == '#' && !embCommentAt(0)) {
                        while (!eof() && peek() != '\n') advance();
                        continue;
                    }
                    if (embCommentAt(0)) {
                        const int startLine = line_;
                        advance(); advance(); // # `
                        uint32_t ucp = 0; int udl = 0;
                        const bool uop = uniOpenAt(pos_, ucp, udl);
                        if (uop || ucp == 0xAB || ucp == 0x2039) {
                            // its closer is the mirrored glyph (U+301D 〝, which has
                            // none, closes with 〞 — the next codepoint — only)
                            int32_t mir = ucp == 0xAB ? 0xBB : ucp == 0x2039 ? 0x203A : uniBidiMirror(ucp);
                            auto enc = [](uint32_t cc) {
                                std::string o;
                                if (cc < 0x800) { o += (char)(0xC0 | (cc >> 6)); o += (char)(0x80 | (cc & 0x3F)); }
                                else if (cc < 0x10000) { o += (char)(0xE0 | (cc >> 12)); o += (char)(0x80 | ((cc >> 6) & 0x3F)); o += (char)(0x80 | (cc & 0x3F)); }
                                else { o += (char)(0xF0 | (cc >> 18)); o += (char)(0x80 | ((cc >> 12) & 0x3F)); o += (char)(0x80 | ((cc >> 6) & 0x3F)); o += (char)(0x80 | (cc & 0x3F)); }
                                return o;
                            };
                            const std::string open = src_.substr(pos_, udl);
                            const std::string close1 = enc(mir >= 0 ? (uint32_t)mir : ucp + 1);
                            const std::string close2 = close1;
                            for (int k = 0; k < udl; k++) advance();
                            int d = 1;
                            while (!eof() && d > 0) {
                                if (src_.compare(pos_, open.size(), open) == 0) { d++; for (size_t k = 0; k < open.size(); k++) advance(); }
                                else if (src_.compare(pos_, close1.size(), close1) == 0 ||
                                         src_.compare(pos_, close2.size(), close2) == 0) { d--; for (size_t k = 0; k < close1.size(); k++) advance(); }
                                else advance();
                            }
                            if (d > 0) runawayTerm(close1, open, startLine);
                            continue;
                        }
                        char ob = peek(), cb = ob == '(' ? ')' : ob == '[' ? ']' : ob == '<' ? '>' : '}';
                        int d = 0;
                        do { if (peek() == ob) d++; else if (peek() == cb) d--; advance(); }
                        while (d > 0 && !eof());
                        if (d > 0) runawayTerm(std::string(1, cb), std::string(1, ob), startLine);
                        continue;
                    }
                    break;
                }
                unspaceEnd_ = pos_; // this movement is not whitespace
                continue;
            }
        }
        // Inside a bare `< … >` word list there are no comments: `<# name ver>`
        // is the three words "#", "name", "ver". Treating the `#` as a comment
        // swallowed the closing `>` and the rest of the line.
        if (c == '#' && angleWords_ == 0) {
            if (trackComments_) commentOffsets_.push_back(pos_);   // fudge probe; see Lexer.h
            // `#`«…»` and every other non-ASCII bracket — `#`『…』`, `#`〈…〉`,
            // `#`（…）` — delimit the same embedded comment: any opener of
            // category Ps (or the « guillemet), closed by its mirrored glyph.
            // A REPEATED opener (`#`«««…»»»`, which a module uses to comment out
            // a whole signature — Terminal::Gauge) closes only on the closer
            // repeated as often. Without this path the `#` fell through to a
            // line comment and ate the code after the closer.
            if ((peek(1) == '`' || peek(1) == '|' || peek(1) == '=') &&
                (unsigned char)peek(2) >= 0xC2) {
                unsigned char b0 = (unsigned char)peek(2);
                size_t dlen = b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : 2;
                uint32_t cp = b0 & (0xFF >> (dlen + 1));
                for (size_t k = 1; k < dlen; k++) cp = (cp << 6) | ((unsigned char)peek(2 + k) & 0x3F);
                int32_t mir = -1;
                if (cp == 0xAB || cp == 0x2039 || uniGeneralCategory(cp) == "Ps") mir = uniBidiMirror(cp);
                if (mir < 0 && uniGeneralCategory(cp) == "Ps") mir = (int32_t)cp + 1;
                if (mir >= 0) {
                    const int startLine = line_;
                    std::string O = src_.substr(pos_ + 2, dlen), C;
                    uint32_t cc = (uint32_t)mir;
                    if (cc < 0x800) { C += (char)(0xC0 | (cc >> 6)); C += (char)(0x80 | (cc & 0x3F)); }
                    else if (cc < 0x10000) { C += (char)(0xE0 | (cc >> 12)); C += (char)(0x80 | ((cc >> 6) & 0x3F)); C += (char)(0x80 | (cc & 0x3F)); }
                    else { C += (char)(0xF0 | (cc >> 18)); C += (char)(0x80 | ((cc >> 12) & 0x3F)); C += (char)(0x80 | ((cc >> 6) & 0x3F)); C += (char)(0x80 | (cc & 0x3F)); }
                    const char kind = peek(1);   // '`', or a declarator's '|' / '='
                    if (kind == '=') { // code before a `#=` on its line: see the plain `#=` branch below
                        size_t b = pos_; bool code = false;
                        while (b > 0 && src_[b - 1] != '\n') { b--; if (src_[b] != ' ' && src_[b] != '\t') { code = true; break; } }
                        if (code) declPod_[-startLine] = std::string();
                    }
                    advance(); advance(); // # `
                    size_t rep = 0;
                    while (!eof() && src_.compare(pos_, O.size(), O) == 0) { for (size_t k = 0; k < O.size(); k++) advance(); rep++; }
                    auto runOf = [&](const std::string& D) {  // how many of D start here
                        size_t k = 0;
                        while (src_.compare(pos_ + k * D.size(), D.size(), D) == 0) k++;
                        return k;
                    };
                    auto eat = [&](const std::string& D) { for (size_t k = 0; k < rep * D.size(); k++) advance(); };
                    int d = 1;
                    std::string txt;   // (a declarator's text: `#|«…»` / `#=«…»`)
                    while (!eof() && d > 0) {
                        if (runOf(O) >= rep)      { eat(O); d++; if (kind != '`') for (size_t k = 0; k < rep; k++) txt += O; }
                        else if (runOf(C) >= rep) { eat(C); if (--d > 0 && kind != '`') for (size_t k = 0; k < rep; k++) txt += C; }
                        else if (kind != '`') txt += advance();
                        else advance();
                    }
                    if (kind != '`' && d == 0) {
                        if (!(kind == '|' && declPodUserFormat())) txt = foldDeclaratorDoc(txt);
                        if (kind == '|') leadPod_[line_] = txt;
                        else declPod_[startLine] = txt;
                    }
                    if (d > 0) {
                        std::string open, close;
                        for (size_t k = 0; k < rep; k++) { open += O; close += C; }
                        runawayTerm(close, open, startLine);
                    }
                    continue;
                }
            }
            // the BRACKETED forms, `#|{ … }` / `#={ … }` (any bracket pair), may
            // span lines: the text is the inside folded (foldDeclaratorDoc), recorded on the line a
            // leading block ENDS on (the declaration follows it) and the line a
            // trailing one STARTS on (it follows its declaration)
            if ((peek(1) == '|' || peek(1) == '=') &&
                (peek(2) == '{' || peek(2) == '(' || peek(2) == '[' || peek(2) == '<')) {
                const bool lead = peek(1) == '|';
                const int startLine = line_;
                if (!lead) { // code before a `#=` on its line: see the plain `#=` branch below
                    size_t b = pos_; bool code = false;
                    while (b > 0 && src_[b - 1] != '\n') { b--; if (src_[b] != ' ' && src_[b] != '\t') { code = true; break; } }
                    if (code) declPod_[-startLine] = std::string();
                }
                advance(); advance();                 // # | or # =
                char open = peek(), close = open == '{' ? '}' : open == '(' ? ')' : open == '[' ? ']' : '>';
                advance();
                std::string txt; int d = 1;
                while (!eof()) {
                    char ch = peek();
                    if (ch == open) d++;
                    else if (ch == close && --d == 0) { advance(); break; }
                    txt += advance();
                }
                // (a leading block is kept as written under declPodUserFormat)
                if (!(lead && declPodUserFormat())) txt = foldDeclaratorDoc(txt);
                if (lead) leadPod_[line_] = txt;
                else declPod_[startLine] = txt;
                continue;
            }
            // embedded comment #`( ... ) / #`[ ... ] / #`{ ... }: skip the balanced
            // bracket group only — the rest of the line still parses. The declarator
            // comments #|[ ... ] / #=[ ... ] take the same multi-line bracket forms.
            if ((peek(1) == '`' || peek(1) == '|' || peek(1) == '=') &&
                (peek(2) == '(' || peek(2) == '[' || peek(2) == '{' || peek(2) == '<')) {
                char open = peek(2), close = open == '(' ? ')' : open == '[' ? ']' : open == '{' ? '}' : '>';
                const int startLine = line_;
                advance(); advance(); advance(); // # ` open
                // A REPEATED opener (`#`{{ … }}`) closes only on the closer
                // repeated as many times, and nesting counts only the full
                // n-char sequences — a lone `{` inside `#`{{ … }}` is literal
                // text (Gnome::N comments out code this way), not a nest.
                size_t rep = 1;
                while (!eof() && peek() == open) { advance(); rep++; }
                auto runAt = [&](char ch) {          // same-char run length here
                    size_t k = 0;
                    while (peek(k) == ch) k++;
                    return k;
                };
                int d = 1;
                while (!eof() && d > 0) {
                    if (peek() == open && runAt(open) >= rep) {
                        for (size_t k = 0; k < rep; k++) advance();
                        d++;
                    }
                    else if (peek() == close && runAt(close) >= rep) {
                        for (size_t k = 0; k < rep; k++) advance();
                        d--;
                    }
                    else advance();
                }
                if (d > 0) runawayTerm(std::string(rep, close), std::string(rep, open), startLine);
                continue;
            }
            // `#`` with no opening bracket after it — a space, a newline, an
            // unspace, `#`!` — is an error in Rakudo, not a line comment
            if (peek(1) == '`')
                throw ParseError("Opening bracket required for #` comment", line_,
                                 "X::Syntax::Comment::Embedded",
                                 {{"line", std::to_string(line_)}, {"filename", "EVAL_0"}});
            // A declarator comment needs whitespace (or a bracket, above) after
            // its `#|` / `#=`: `#|nospace` and `#=nospace` are ordinary
            // comments in Rakudo, documenting nothing.
            const bool docGap = peek(2) == ' ' || peek(2) == '\t' || peek(2) == '\n' || peek(2) == '\r' ||
                                pos_ + 2 >= src_.size();
            if (peek(1) == '|' && docGap) { // leading declarator pod `#| text` — record by line
                advance(); advance(); // # |
                // RAKUDO_POD_DECL_BLOCK_USER_FORMAT keeps the line as the user
                // spaced it, less the one blank after `#|` (declPodUserFormat)
                const bool asWritten = declPodUserFormat();
                if (asWritten) { if (peek() == ' ' || peek() == '\t') advance(); }
                else while (peek() == ' ' || peek() == '\t') advance();
                std::string txt;
                while (!eof() && peek() != '\n') txt += advance();
                while (!asWritten && !txt.empty() && (txt.back() == ' ' || txt.back() == '\t')) txt.pop_back();
                leadPod_[line_] = txt;
                continue;
            }
            if (peek(1) == '=' && docGap) { // trailing declarator pod `#= text` — record by line
                // …and whether CODE precedes it on the line: such a `#=` documents
                // that line's own declaration and never continues the one above
                // (`has $.a; #= x` / `has $.b; #= y` are two docs, not one). Kept
                // under the NEGATED line number, which no real line can be.
                { size_t b = pos_; bool code = false;
                  while (b > 0 && src_[b - 1] != '\n') { b--; if (src_[b] != ' ' && src_[b] != '\t') { code = true; break; } }
                  if (code) declPod_[-line_] = std::string(); }
                advance(); advance(); // # =
                while (peek() == ' ' || peek() == '\t') advance();
                std::string txt;
                while (!eof() && peek() != '\n') txt += advance();
                while (!txt.empty() && (txt.back() == ' ' || txt.back() == '\t')) txt.pop_back();
                declPod_[line_] = txt;
                continue;
            }
            while (!eof() && peek() != '\n') advance();
            continue;
        }
        // POD handling: directives begin with '=' at the start of a line —
        // possibly INDENTED (Raku's virtual margin): `    =begin comment`
        // inside a sub body is pod too (Text::Utils)
        bool podAtMargin = atLineStart;
        if (!podAtMargin && c == '=' && isIdentStart(peek(1))) {
            size_t k = pos_;
            while (k > 0 && src_[k - 1] != '\n' && (src_[k - 1] == ' ' || src_[k - 1] == '\t')) k--;
            podAtMargin = (k == 0 || src_[k - 1] == '\n');
        }
        if (podAtMargin && c == '=' && isIdentStart(peek(1))) {
            // read the directive word
            std::string word;
            advance(); // '='
            while (isIdentCont(peek())) word += advance();
            if (word == "begin") {
                // skip rest of line, capture block name
                std::string name;
                while (peek() == ' ' || peek() == '\t') advance();
                while (isIdentCont(peek())) name += advance();
                while (!eof() && peek() != '\n') advance();
                if (name.empty()) // bare `=begin` with no block identifier
                    throw ParseError("=begin without an identifier", line_,
                                     "X::Syntax::Pod::BeginWithoutIdentifier",
                                     {{"line", std::to_string(line_)}, {"filename", "EVAL_0"}});
                bool capture = (name == "pod"); // collect pod block content for `$=pod` / --doc
                const int beginLine = line_;
                size_t contentStart = eof() ? pos_ : pos_ + 1; // just after this line's newline
                // skip until the matching =end <name> (nested =begin/=end of other names are skipped over)
                int depth = 0; // nested =begin of the SAME name — Date::Names nests =begin comment
                bool ended = false;
                for (;;) {
                    if (eof()) break;
                    if (col_ == 1 && (peek() == ' ' || peek() == '\t')) {
                        // an INDENTED =end matches too — step over the margin
                        size_t k = pos_;
                        while (k < src_.size() && (src_[k] == ' ' || src_[k] == '\t')) k++;
                        if (k < src_.size() && src_[k] == '=') while (peek() != '=') advance();
                    }
                    if (peek() == '=') { // loop top is always a (margin-stripped) line start
                        const Mark s2 = mark();
                        advance();
                        std::string w2;
                        while (isIdentCont(peek())) w2 += advance();
                        if (w2 == "end" || w2 == "begin") {
                            std::string dirName;
                            while (peek() == ' ' || peek() == '\t') advance();
                            while (isIdentCont(peek())) dirName += advance();
                            if (dirName == name) {
                                if (w2 == "begin") depth++;      // same-name block NESTS
                                else if (depth > 0) depth--;     // closes the nested one
                                else { // matching close of OUR block
                                    if (capture) podData_ += renderPod(src_.substr(contentStart, s2.pos - contentStart));
                                    while (!eof() && peek() != '\n') advance();
                                    ended = true;
                                    break;
                                }
                            }
                            // a different name — keep skipping
                        }
                        rewind(s2); // restore; consume the line below
                    }
                    while (!eof() && peek() != '\n') advance();
                    if (!eof()) advance();
                }
                if (!ended) // the block swallowed the rest of the file
                    throw ParseError("Expected \"=end " + name + "\" to terminate \"=begin " +
                                     name + "\"; found end of file instead.", beginLine, true);
                continue;
            } else if (word == "finish") {
                // rest of file (after this line) is the $=finish data block
                while (!eof() && peek() != '\n') advance();
                if (!eof()) advance(); // consume the newline after =finish
                finishData_ = src_.substr(pos_);
                pos_ = src_.size();
                continue;
            } else {
                // A paragraph/abbreviated directive (`=for X`, `=head1 …`, `=foo …`):
                // skip the directive line AND the paragraph body that follows it, up to
                // the next blank line — otherwise that text leaks out as code.
                while (!eof() && peek() != '\n') advance();
                if (!eof()) advance(); // directive line's newline
                for (;;) {
                    if (eof()) break;
                    // blank line? (whitespace-only up to newline) → stop, leave it
                    size_t p = pos_; bool blank = true;
                    while (p < src_.size() && src_[p] != '\n') { if (src_[p] != ' ' && src_[p] != '\t') { blank = false; break; } p++; }
                    if (blank) break;
                    while (!eof() && peek() != '\n') advance();
                    if (!eof()) advance();
                }
                continue;
            }
        }
        break;
    }
}

// Decimal-digit (Unicode general category Nd) value of a codepoint, or -1.
// Nd codepoints occur in contiguous runs of ten (0..9) per script; the table
// lists each run's starting codepoint (the script's digit zero).
static int ndDigitValue(uint32_t cp) { return uniDigitValue(cp); } // shared: Unicode.cpp

// Numeric value of a standalone numeral in category Nl (letter-numbers: Roman,
// cuneiform, …) or No (other-numbers: fractions, circled, Ethiopic, …). Unlike Nd
// digits these do not combine positionally; each is a complete literal. Returns
// true and sets num/den (den>0) when `cp` is such a numeral.
static bool unicodeNumeralValue(uint32_t cp, long long& num, long long& den) {
    // Any Nl/No numeral with a UCD numeric value (⓷ ❷ ⒌ ㊄ Ⅳ ½ …) is a
    // standalone literal. Decimal (Nd) digits combine positionally instead,
    // so they are excluded here and handled by the digit path.
    if (cp < 0x80) return false;
    if (ndDigitValue(cp) >= 0) return false;
    // A CJK ideograph that carries a value (一, 十, 万) is a LETTER, Lo: `万` is
    // a name in Raku, and as a numeral `class 万 {}` declared nothing and `sub
    // 万` was the number 10000. 〇 is Nl and stays a numeral.
    if (uniUnifiedIdeograph(cp)) return false;
    // the QUIET probe: a --slim binary lexes its own embedded source at
    // runtime (grammar programs re-parse), and this classifier runs for every
    // non-ASCII cp — comments included; the throwing table killed it on a »
    return uniNumValueQuiet(cp, num, den);
}

// Fullwidth ASCII letter (Ａ-Ｚ / ａ-ｚ, U+FF21.., U+FF41..) folded to ASCII, or 0.
static char fullwidthLetter(uint32_t cp) {
    if (cp >= 0xFF21 && cp <= 0xFF3A) return (char)('A' + (cp - 0xFF21));
    if (cp >= 0xFF41 && cp <= 0xFF5A) return (char)('a' + (cp - 0xFF41));
    return 0;
}

Token Lexer::lexNumber() {
    std::string num;
    bool isFloat = false;
    // A standalone Nl/No numeral (Roman ↈ, fraction ⅐, Tibetan half ༳, …) is a
    // complete literal on its own — consume exactly this codepoint.
    if ((unsigned char)peek() >= 0x80) {
        long long nn, dd;
        if (unicodeNumeralValue(codepointHere(), nn, dd)) {
            std::string orig; // keep the numeral's own spelling as the token text, so
                              // re-joined source (`:36<utfⅧ>`) still shows the Nl/No char
            for (int k = utf8Len((unsigned char)peek()); k > 0; k--) orig += advance();
            // Nl/No numerals do not combine as digits: another numeral/digit
            // immediately after is malformed (e.g. `𒐀𒐀`, `⓿⓿`) — EXCEPT a
            // SUPERSCRIPT run, which is the power operator on the numeral just
            // read: `²¹²` is 2**12, and `⁰¹²` is 0**12.
            if ((unsigned char)peek() >= 0x80 && !superscriptChar(codepointHere())) {
                uint32_t nx = codepointHere(); long long a, b;
                if (ndDigitValue(nx) >= 0 || unicodeNumeralValue(nx, a, b))
                    throw ParseError("Malformed numeric literal", line_);
            }
            if (dd == 1) { Token t = make(Tok::IntLit, orig); t.ival = nn; return t; }
            Token t = make(Tok::NumLit, orig); // fractional numeral (½): a Rat
            t.nval = (double)nn / (double)dd; t.flag = true; t.ival = nn; t.text2 = std::to_string(dd);
            return t;
        }
    }
    // Consume one decimal digit — ASCII or any Unicode Nd digit (folded to ASCII).
    // Returns false if the current char is not a decimal digit.
    auto takeDigit = [&](std::string& out) -> bool {
        char c = peek();
        if (ascii::isdigit((unsigned char)c)) { out += advance(); return true; }
        if ((unsigned char)c >= 0x80) {
            int v = ndDigitValue(codepointHere());
            if (v >= 0) { out += (char)('0' + v); for (int k = utf8Len((unsigned char)c); k > 0; k--) advance(); return true; }
        }
        return false;
    };
    // C99 hexadecimal floats (roast S02-literals/numeric.t): `0x1.8p+1` is 3e0,
    // `0x.8p0` 0.5e0, `0xABC.dp1` 5497.625e0 — hex digits, an optional hex
    // fraction, a binary exponent in decimal after `p`, correctly rounded to a
    // Num (Inf/0 past the range). A pure lookahead first: anything short of
    // the whole shape (`0x0F75.chr`, `0x1.say`) falls through to the radix
    // literals below, unchanged. (`:0x1p1` is the pair x1p1 => 0.)
    if (peek() == '0' && peek(1) == 'x' && !(pos_ > 0 && src_[pos_ - 1] == ':')) {
        auto hexv = [](char c) {
            return ascii::isdigit((unsigned char)c) ? c - '0'
                 : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        };
        size_t k = 2;
        std::string ints, fracs, expDigits;
        // hex digits with single `_` between them (and one before the first)
        auto hexRun = [&](std::string& out, bool leadUnderscore) {
            if (leadUnderscore && peek(k) == '_' && hexv(peek(k + 1)) >= 0) k++;
            while (hexv(peek(k)) >= 0) {
                out += peek(k++);
                if (peek(k) == '_' && hexv(peek(k + 1)) >= 0) k++;
            }
        };
        hexRun(ints, true);
        bool ok = true;
        if (peek(k) == '.') {
            size_t save = k;
            k++;
            hexRun(fracs, false);
            if (fracs.empty()) { k = save; ok = false; }   // `0x1.say` — a method call
        }
        bool expNeg = false;
        if (ok && (ints.size() + fracs.size()) > 0 && (peek(k) == 'p' || peek(k) == 'P')) {
            size_t e = k + 1;
            if (peek(e) == '+' || peek(e) == '-') { expNeg = peek(e) == '-'; e++; }
            while (ascii::isdigit((unsigned char)peek(e))) {
                expDigits += peek(e++);
                if (peek(e) == '_' && ascii::isdigit((unsigned char)peek(e + 1))) e++;
            }
            // …and no identifier character right after (`0x1p1e1` is no hexfloat),
            // bar the imaginary suffix `i`
            const bool imag = peek(e) == 'i' && !isIdentCont(peek(e + 1));
            if (!expDigits.empty() && (imag || !isIdentCont(peek(e)))) {
                std::string spelling;
                for (size_t q = 0; q < e; q++) spelling += advance();
                long long ex = 0;
                for (char c : expDigits) { ex = ex * 10 + (c - '0'); if (ex > (1LL << 30)) { ex = 1LL << 30; break; } }
                if (expNeg) ex = -ex;
                ex -= 4LL * (long long)fracs.size();       // the fraction's digits, as integer ones
                // no decimal point in what strtod reads: nothing locale-shaped
                const std::string cform = "0x" + (ints.empty() && fracs.empty() ? std::string("0") : ints + fracs) +
                                          "p" + std::to_string(ex);
                const double v = cnum::strtod(cform.c_str(), nullptr);
                if (imag) { advance(); spelling += 'i'; }
                Token t = make(Tok::NumLit, spelling);
                t.nval = v;
                t.flag = false;   // a Num, never a Rat
                return t;
            }
        }
    }
    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'o' || peek(1) == 'b' || peek(1) == 'd') &&
        // `0x` with no digit at all is not a radix literal: `:0x` is the pair
        // shorthand x => 0, and `0x` followed by punctuation lexes as 0 then x
        (ascii::isalnum((unsigned char)peek(2)) || peek(2) == '_' || (unsigned char)peek(2) >= 0x80)) {
        // (Straight after a pair's `:` there is no radix at all — `:0dimension`
        // is dimension => 0; the main loop lexes that form before we get here.)
        char base = peek(1);
        advance(); advance();
        std::string digits;
        bool malformed = false;
        // Consume the whole contiguous digit "word": ASCII alnum, Nd digits, and
        // fullwidth ASCII letters (folded). Any other attached letter/numeral (an
        // Nl/No numeral or a non-radix script — `0xC𐏓FE`, `0b¹0`, `0xΓαfe`) is
        // consumed too but marks the literal malformed (X::Syntax::Confused).
        while (true) {
            char c = peek();
            if (c == '_') { advance(); continue; }
            if ((unsigned char)c < 0x80) {
                if (isIdentCont(c)) { digits += advance(); continue; }
                break;
            }
            uint32_t cp = codepointHere();
            int v = ndDigitValue(cp); char fw = fullwidthLetter(cp);
            if (v >= 0) digits += (char)('0' + v);
            else if (fw) digits += fw;
            else {
                std::string gc = uniGeneralCategory(cp);
                if (!gc.empty() && (gc[0] == 'L' || gc[0] == 'N')) malformed = true; // attached letter/numeral
                else break; // punctuation/space ends the literal
            }
            for (int k = utf8Len((unsigned char)c); k > 0; k--) advance();
        }
        int b = base == 'x' ? 16 : base == 'o' ? 8 : base == 'd' ? 10 : 2;
        // a digit past the base — `0b12`, `0o89`, `0xfg` — is malformed, as the
        // `:2<12>` colon-pair form already says; strtoll used to stop silently
        for (char dc : digits) {
            int dv = ascii::isdigit((unsigned char)dc) ? dc - '0'
                   : ascii::isalpha((unsigned char)dc) ? ascii::tolower((unsigned char)dc) - 'a' + 10 : -1;
            if (dv < 0 || dv >= b) malformed = true;
        }
        // No valid digit after the 0x/0o/0b prefix — e.g. an Nl/No numeral or a
        // non-radix script (`0b¹0`, `0xΓαfe`) — is a malformed literal.
        // (X::Syntax::Confused, the untyped default: the `0b`/`0o`/`0x` PREFIX
        // forms are Confused on Rakudo, where the adverbial `:36<…>` form —
        // parsed in Parser.cpp — is X::Syntax::Malformed.)
        if (digits.empty() || malformed) throw ParseError("Malformed radix number", line_);
        // `0b1.1e10` — a fraction after a PREFIXED literal is a method call on
        // it that no name can start: Rakudo's "Malformed postfix call"
        if (peek() == '.' && ascii::isdigit((unsigned char)peek(1)))
            throw ParseError("Malformed postfix call", line_, "X::Syntax::Malformed",
                             {{"what", "postfix call"}});
        Token t = make(Tok::IntLit, std::string("0") + base + digits); // keep the 0x/0b spelling
        t.ival = std::strtoll(digits.c_str(), nullptr, b);
        return t;
    }
    // A numeric separator `_` is only legal BETWEEN two digits — reject trailing
    // and consecutive underscores (`100_`, `1__0`), matching Rakudo.
    auto isDigitNext = [&](int off) {
        unsigned char d = (unsigned char)peek(off);
        return ascii::isdigit(d) || d >= 0x80; // ASCII digit, or a multibyte (possible Unicode Nd)
    };
    // Underscores are KEPT in the spelling `num` (so `<1.2.1_01>` word-quotes and
    // .raku round-trip preserve them) and stripped only when computing the value.
    // …and CONSECUTIVE underscores get a diagnostic of their own: Rakudo groups
    // that one as X::Comp::Group where a trailing `_` stays an ordinary Confused.
    auto underscoreRun = [&]() {
        if (peek(1) == '_')
            throw ParseError("Only isolated underscores are allowed inside numbers",
                             line_, "X::Comp::Group", {});
        throw ParseError("Cannot use underscore between digits unless it is between two digits", line_);
    };
    while (takeDigit(num) || peek() == '_') {
        if (peek() == '_') { if (!isDigitNext(1)) underscoreRun(); num += advance(); }
    }
    bool hasDot = false, hasExp = false;
    if (peek() == '.' && ascii::isdigit((unsigned char)peek(1))) {
        isFloat = true; hasDot = true;
        num += advance(); // .
        while (takeDigit(num) || peek() == '_') {
            if (peek() == '_') { if (!isDigitNext(1)) underscoreRun(); num += advance(); }
        }
    }
    // (the exponent's sign may be U+2212 MINUS SIGN: `1e−2`)
    const bool uniMinusExp = (peek() == 'e' || peek() == 'E') &&
        (unsigned char)peek(1) == 0xE2 && (unsigned char)peek(2) == 0x88 &&
        (unsigned char)peek(3) == 0x92 && ascii::isdigit((unsigned char)peek(4));
    if ((peek() == 'e' || peek() == 'E') &&
        (ascii::isdigit((unsigned char)peek(1)) || uniMinusExp ||
         ((peek(1) == '+' || peek(1) == '-') && ascii::isdigit((unsigned char)peek(2))))) {
        // an exponent needs DIGITS after the e — `:1e` is the colonpair `e => 1`,
        // not a malformed float
        isFloat = true; hasExp = true;
        num += advance();
        if (uniMinusExp) { advance(); advance(); advance(); num += '-'; }
        else if (peek() == '+' || peek() == '-') num += advance();
        while (ascii::isdigit((unsigned char)peek()) || peek() == '_') {
            if (peek() == '_') { if (!ascii::isdigit((unsigned char)peek(1))) underscoreRun(); }
            num += advance();
        }
    }
    // the numeric VALUE is computed from the underscore-free digits
    std::string bare; for (char c : num) if (c != '_') bare += c;
    // imaginary literal suffix: 4i, 2.5i  (not part of an identifier like `4info`)
    if (peek() == 'i' && !isIdentCont(peek(1))) {
        advance();
        Token t = make(Tok::NumLit, num + "i");
        t.nval = cnum::strtod(bare.c_str(), nullptr);
        return t;
    }
    if (isFloat) {
        Token t = make(Tok::NumLit, num);
        t.nval = cnum::strtod(bare.c_str(), nullptr);
        t.flag = (hasDot && !hasExp); // a decimal literal with no exponent is a Rat (3.14), not a Num
        return t;
    }
    // A decimal integer written with a leading 0 (`069`) does not mean octal in
    // Raku; warn like Rakudo does, suggesting the 0o form when the digits are octal.
    if (bare.size() > 1 && bare[0] == '0' && !warnedLeadingZero_) {
        warnedLeadingZero_ = true;
        bool allOctal = true;
        for (char c : bare) if (c < '0' || c > '7') { allOctal = false; break; }
        std::string suggest = allOctal ? ("0o" + bare.substr(1)) : "0o";
        if (!probing_ && !(slang_ && pos_ < slangFrom_)) // not while measuring, nor a second time in a re-lex
        std::cerr << "Potential difficulties:\n    Leading 0 does not indicate octal in Raku; "
                  << "please use " << suggest << " if you meant that.\n";
    }
    Token t = make(Tok::IntLit, num);
    t.ival = std::strtoll(bare.c_str(), nullptr, 10);
    return t;
}

void Lexer::runawayQuote(const char* construct, const char* finalDelim, int startLine) const {
    ParseError e("Unable to parse expression in " + std::string(construct) +
                     "; couldn't find final " + finalDelim +
                     " (corresponding starter was at line " + std::to_string(startLine) + ")",
                 line_, "X::Comp::FailGoal",
                 {{"dba", construct}, {"goal", finalDelim}});
    e.atEof = true;
    throw e;
}

// How many q/qq/Q forms (not m, rx, s or tr) are being lexed now: one left
// open is X::Comp::AdHoc in Rakudo rather than FailGoal
static thread_local int tQuoteWordDepth = 0;

void Lexer::runawayTerm(const std::string& close, const std::string& open, int startLine) const {
    if (tQuoteWordDepth > 0) {
        ParseError e("Couldn't find terminator " + close + " (corresponding " + open +
                         " was at line " + std::to_string(startLine) + ")",
                     line_, "X::Comp::AdHoc", {});
        e.atEof = true;
        throw e;
    }
    // Rakudo's X::Comp::FailGoal: `dba` names the construct by its opener,
    // `goal` is what would have closed it (the low curly quote „ closes with
    // either of two, hence the class). Still an end-of-input error, so the REPL
    // goes on asking for a continuation line.
    static const std::map<std::string, std::pair<std::string, std::string>> kinds = {
        {"'", {"single quotes", "'"}}, {"\"", {"double quotes", "\""}},
        {"\xE2\x80\x9E", {"low curly double quotes", "<[\xE2\x80\x9D\xE2\x80\x9C]>"}},   // „
        {"\xE2\x80\x9A", {"low curly single quotes", "<[\xE2\x80\x99\xE2\x80\x98]>"}},   // ‚
        {"\xE2\x80\x9C", {"curly double quotes", "\xE2\x80\x9D"}},                        // “
        {"\xE2\x80\x98", {"curly single quotes", "\xE2\x80\x99"}},                        // ‘
    };
    auto it = kinds.find(open);
    ParseError e("Couldn't find terminator " + close + " (corresponding " + open +
                     " was at line " + std::to_string(startLine) + ")",
                 line_, "X::Comp::FailGoal",
                 {{"dba", it != kinds.end() ? it->second.first : std::string("quoted construct")},
                  {"goal", it != kinds.end() ? it->second.second : close}});
    e.atEof = true;
    throw e;
}

// Index just past the balanced group that opens at src[p] — `(…)`, `[…]` or
// `{…}` — with a nested '…'/"…" treated as opaque. npos when it never closes:
// the caller then leaves the bracket to the ordinary scanner rather than
// running away to end of input.
static size_t balancedGroupEnd(const std::string& src, size_t p) {
    static const char opens[] = "([{", closes[] = ")]}";
    const char* which = (p < src.size() && src[p]) ? strchr(opens, src[p]) : nullptr;
    if (!which) return std::string::npos;
    const char open = src[p], close = closes[which - opens];
    int depth = 0;
    for (; p < src.size(); p++) {
        char ch = src[p];
        if (ch == '\\') { p++; continue; }
        if (ch == '"' || ch == '\'') { // a nested string literal is opaque
            char q = ch;
            for (p++; p < src.size() && src[p] != q; p++)
                if (src[p] == '\\') p++;
            if (p >= src.size()) return std::string::npos;
            continue;
        }
        if (ch == open) depth++;
        else if (ch == close && --depth == 0) return p + 1;
    }
    return std::string::npos;
}

// Index just past the variable name and postfix chain that follow an
// interpolation sigil at `p` (the byte after the sigil). This mirrors the chain
// parseInterpString() accepts — `[…]`, `{…}`, `.name(…)`, `.(…)` — because those
// groups are Raku CODE: a quote inside one belongs to that code and must not end
// the string being lexed. Issue #65: `"@strings.join('"|"')"` ended at the quote
// inside the argument list, and the remainder lexed as `| "…"` — a Junction.
// `<…>` is deliberately left out: it cannot contain a delimiter, and scanning to
// its `>` would swallow the rest of a `"$a<$b"` comparison.
// `stopA`/`stopB` are the quote's own delimiters when they are Unicode: any
// byte >= 0x80 continues a name, so `qq｢a $x｣` would otherwise read `x｣` as
// the name and swallow the closer.
size_t interpChainEnd(const std::string& src, size_t p,
                             const std::string& stopA = {}, const std::string& stopB = {}) {
    const size_t n = src.size();
    auto uniNameByte = [&](size_t k) {
        if ((unsigned char)src[k] < 0x80) return false;
        for (const std::string* s : {&stopA, &stopB})
            if (!s->empty() && src.compare(k, s->size(), *s) == 0) return false;
        return true;
    };
    size_t q = p;
    if (q + 1 < n && src[q] && strchr("*!.^?", src[q]) &&
        (ascii::isalpha((unsigned char)src[q + 1]) || src[q + 1] == '_')) q++; // twigil
    const size_t nameStart = q;
    while (q < n && (rakuIdentCont(src[q]) || uniNameByte(q))) q++;
    while (q + 1 < n && rakuIdentJoins(src[q], src[q + 1])) {
        q++;
        while (q < n && rakuIdentCont(src[q])) q++;
    }
    if (q == nameStart) return p; // no name after the sigil: nothing to protect
    for (;;) {
        size_t open = std::string::npos;
        if (q < n && (src[q] == '[' || src[q] == '{' || src[q] == '(')) open = q;
        else if (q + 1 < n && src[q] == '.' &&
                 (src[q + 1] == '[' || src[q + 1] == '{' || src[q + 1] == '(')) open = q + 1;
        if (open != std::string::npos) {
            size_t e = balancedGroupEnd(src, open);
            if (e == std::string::npos) break;
            q = e;
            continue;
        }
        // `.'name'()` / `."name"()` — an indirect method name, parens required
        if (q + 2 < n && src[q] == '.' && (src[q + 1] == '\'' || src[q + 1] == '"')) {
            size_t qe = src.find(src[q + 1], q + 2);
            // (a name with WHITESPACE in it is no method name: `"|$x."f "()"`
            // is a string, a word and another string — misc-interpolation.t)
            bool spaced = false;
            if (qe != std::string::npos)
                for (size_t k = q + 2; k < qe; k++)
                    if (src[k] == ' ' || src[k] == '\t' || src[k] == '\n') { spaced = true; break; }
            if (qe != std::string::npos && !spaced && qe + 1 < n && src[qe + 1] == '(') {
                size_t e = balancedGroupEnd(src, qe + 1);
                if (e == std::string::npos) break;
                q = e;
                continue;
            }
        }
        // `.name`, optionally with a meta-sigil (`.^name`, `.?meth`, `.&f`) and
        // optionally called. A bare `.name` copies through byte for byte — only
        // the parser decides whether it interpolates — but consuming it here lets
        // a LATER link in the chain still be protected.
        if (q + 1 < n && src[q] == '.' &&
            (ascii::isalpha((unsigned char)src[q + 1]) || src[q + 1] == '_' ||
             uniNameByte(q + 1) ||
             ((src[q + 1] == '^' || src[q + 1] == '?' || src[q + 1] == '&') && q + 2 < n &&
              (ascii::isalpha((unsigned char)src[q + 2]) || src[q + 2] == '_' ||
               uniNameByte(q + 2))))) {
            size_t k = q + 1;
            if (src[k] == '^' || src[k] == '?' || src[k] == '&') k++;
            // the same name rule as the variable above: Unicode letters, and
            // `-`/`'` joins ("$n.is-prime()", "$n.mööse()")
            while (k < n && (rakuIdentCont(src[k]) || uniNameByte(k))) k++;
            while (k + 1 < n && rakuIdentJoins(src[k], src[k + 1])) {
                k++;
                while (k < n && (rakuIdentCont(src[k]) || uniNameByte(k))) k++;
            }
            if (k < n && src[k] == '(') {
                size_t e = balancedGroupEnd(src, k);
                if (e == std::string::npos) break;
                k = e;
            }
            q = k;
            continue;
        }
        break;
    }
    return q;
}

Token Lexer::lexQuoted(char quote) {
    const int startLine = line_;
    advance(); // opening quote
    std::string raw;
    // A single-quoted string is normally a plain StrLit. The `\qq[…]` (and `\q[…]`)
    // escape embeds an interpolating fragment inside it, which promotes the whole
    // token to StrInterp; once promoted, the literal (non-fragment) text must be
    // escaped so its own $ @ % & { \ are NOT treated as interpolation triggers.
    bool sqInterp = false;
    auto escInterp = [](const std::string& s) {
        std::string o;
        for (char ch : s) { if (strchr("\\$@%&{", ch)) o += '\\'; o += ch; }
        return o;
    };
    auto litAppend = [&](char ch) { if (sqInterp) raw += escInterp(std::string(1, ch)); else raw += ch; };
    // Rakudo lexes source by GRAPHEMES: a quote immediately followed by a
    // combining mark (U+0300–U+036F) is part of a grapheme cluster — content,
    // not a closer ('&#x27;&#x334;' is a one-grapheme string in uniprop.t)
    auto quoteIsCombined = [&]() {
        unsigned char b0 = (unsigned char)peek(1), b1 = (unsigned char)peek(2);
        return (b0 == 0xCC && b1 >= 0x80) || (b0 == 0xCD && b1 <= 0xAF && b1 >= 0x80);
    };
    while (!eof() && (peek() != quote || quoteIsCombined())) {
        char c = advance();
        if (c == '\\') {
            char n = peek();
            if (quote == '\'') {
                // \qq[…] / \q[…] : an embedded interpolation escape. The bracketed
                // text (any of [] {} () <> delimiters) is processed as double-quoted.
                if (n == 'q') {
                    size_t k = (peek(1) == 'q') ? 2 : 1;   // \qq vs \q
                    char open = peek(k);
                    const char* opens = "[{(<", *closes = "]})>", *pp = open ? strchr(opens, open) : nullptr;
                    if (pp) {
                        char close = closes[pp - opens];
                        for (size_t j = 0; j <= k; j++) advance(); // consume q[q] + opening bracket
                        if (!sqInterp) { raw = escInterp(raw); sqInterp = true; }
                        // the fragment goes in as the code it is, a `{qq[…]}` block,
                        // so it ends where its bracket does: `'a\qq[$x]b'` is a5b,
                        // not a read of `$xb`
                        raw += k == 2 ? "{qq" : "{q";
                        raw += open;
                        int depth = 1;
                        while (!eof() && depth > 0) {
                            char b = peek();
                            if (b == open) depth++;
                            else if (b == close && --depth == 0) { advance(); break; }
                            raw += advance();
                        }
                        raw += close;
                        raw += '}';
                        continue;
                    }
                }
                // single quotes: only \' and \\ are special
                // (an escaped backslash before a q is text: `'\\qq[x]'` is \qq[x],
                // so the string is an interpolating one now, where it shows as text)
                if (n == '\\' && peek(1) == 'q' && !sqInterp) { raw = escInterp(raw); sqInterp = true; }
                if (n == '\'' || n == '\\') { litAppend(advance()); }
                else { raw += sqInterp ? "\\\\" : "\\"; }
            } else {
                // double quotes: keep escape raw, parser/interp resolves
                raw += '\\';
                if (!eof()) raw += advance();
            }
        } else if (quote != '\'' && (c == '$' || c == '@' || c == '%' || c == '&')) {
            // An interpolated variable's postfix chain is Raku code, so a quote
            // inside it — `"@a.join("-")"`, `"%h{"k"}"` — is that code's own quote,
            // not this string's closer. Copy the chain whole; parseInterpString()
            // does the actual parsing later. With no chain to protect this is just
            // the sigil, exactly as the literal branch would have appended it.
            raw += c;
            // `"$( expr )"`: the contextualizer's parens hold code, quotes and all
            if (c == '$' && peek() == '(') {
                size_t e = balancedGroupEnd(src_, pos_);
                if (e != std::string::npos) while (pos_ < e) raw += advance();
            }
            for (size_t end = interpChainEnd(src_, pos_); pos_ < end; ) raw += advance();
            // `"@a<"` — an array/hash's angle subscript opens CODE, and one
            // with no `>` anywhere after it swallows the string's own closer:
            // Rakudo's runaway-quote compile error (S02-literals/quoting.t)
            if ((c == '@' || c == '%') && !eof() && peek() == '<' && raw.size() > 1 &&
                (ascii::isalnum((unsigned char)raw.back()) || raw.back() == '_') &&
                src_.find('>', pos_) == std::string::npos)
                throw ParseError(std::string("Unable to parse expression in double quotes; couldn't find final ") +
                                 quote, line_, "X::Comp::AdHoc", {});
        } else if (c == '{' && quote != '\'') {
            // Interpolation code block: capture the balanced { … } as a unit so a
            // nested string ("…"/'…') inside it doesn't prematurely close the outer
            // string. The interpolation parser re-lexes the captured content later.
            raw += c;
            copyCodeBlock(raw);
        } else {
            litAppend(c);
        }
    }
    if (eof()) // no closer before end of input — the literal never ended
        runawayQuote(quote == '\'' ? "single quotes" : "double quotes",
                     quote == '\'' ? "\"'\"" : "'\"'", startLine);
    advance(); // closing quote
    return make((quote == '\'' && !sqInterp) ? Tok::StrLit : Tok::StrInterp, raw);
}

// q/qq/Q interpolation-feature adverbs (q:c, qq:!s, q:closure, :qq, …): one rule
// for every delimiter form. The Unicode-delimiter and «» paths used to carry
// their own partial copies (long-form adverbs ignored; all-features-negated
// still interpolating), so the ladder lives here once. `feats` comes in as the
// form's default feature set and leaves as the effective one; the return value
// says whether any feature adverb was present at all.
static bool quoteFeatAdverbs(const std::string& adverbs, std::string& feats) {
    bool anyFeat = false;
    auto toggle = [&](const char* name, char f) {
        if (adverbs.find(":" + std::string(name) + " ") != std::string::npos) {
            anyFeat = true;
            if (feats.find(f) == std::string::npos) feats += f;
        }
        if (adverbs.find(":!" + std::string(name) + " ") != std::string::npos) {
            anyFeat = true;
            size_t at = feats.find(f);
            if (at != std::string::npos) feats.erase(at, 1);
        }
    };
    toggle("s", 's'); toggle("scalar", 's');
    toggle("a", 'a'); toggle("array", 'a');
    toggle("h", 'h'); toggle("hash", 'h');
    toggle("f", 'f'); toggle("function", 'f');
    toggle("c", 'c'); toggle("closure", 'c');
    toggle("b", 'b'); toggle("backslash", 'b');
    if (adverbs.find(":qq ") != std::string::npos || adverbs.find(":double ") != std::string::npos) {
        anyFeat = true; feats = "sahfcb";   // `Q:double` is `Q:qq`
    }
    return anyFeat;
}

// The quote-form keywords, and the pre-scan that finds a unit declaring one as a
// routine. Rakudo lets the declared `&tr` win over `tr///`; here the lexer runs
// before any scope is known, so the source is read for the declarations once.
bool Lexer::isQuoteKeyword(const std::string& w) {
    static const std::set<std::string> kQuoteWords = {
        "q", "qq", "Q", "rx", "m", "ms", "mm", "s", "S", "ss", "SS", "tr", "TR",
        "qw", "Qw", "qqw", "qww", "qqww", "qx", "qqx", "qto", "qqto", "Qto",
        "qs", "qa", "qh", "qc", "qb", "qf", "Qww", "Qx",
    };
    return kQuoteWords.count(w) > 0;
}

bool Lexer::keywordStartsAt(const std::string& src, size_t p) {
    if (p == 0) return true;
    const char b = src[p - 1];
    return !rakuIdentCont(b) && (b == 0 || !std::strchr("-'.!$@%&:^<", b));
}

// Whether `p` is the first non-blank byte of its line (where pod can start)
static bool atLineStart(const std::string& src, size_t p) {
    while (p > 0 && (src[p - 1] == ' ' || src[p - 1] == '\t')) p--;
    return p == 0 || src[p - 1] == '\n';
}

// Past the span a bracket at `pos` opens — `(…)`, `[[…]]`, `«…»`, nesting —
// or npos when no bracket opens there.
static size_t bracketedEnd(const std::string& src, size_t pos) {
    static const char* const kPairs[][2] = {
        {"(", ")"}, {"[", "]"}, {"{", "}"}, {"<", ">"}, {"\xC2\xAB", "\xC2\xBB"}};
    for (auto& pr : kPairs) {
        const size_t ol = std::strlen(pr[0]);
        if (src.compare(pos, ol, pr[0]) != 0) continue;
        std::string o, c;                       // `#`((…))`: the opener repeats
        while (src.compare(pos + o.size(), ol, pr[0]) == 0) { o += pr[0]; c += pr[1]; }
        int depth = 0;
        for (size_t i = pos; i < src.size();) {
            if (src.compare(i, o.size(), o) == 0) { depth++; i += o.size(); }
            else if (src.compare(i, c.size(), c) == 0) { i += c.size(); if (--depth == 0) return i; }
            else i++;
        }
        return src.size();
    }
    return std::string::npos;
}

// Where code resumes after the pod directive at `pos` (an `=` first on its
// line, a letter after it): `=begin NAME` runs to its `=end NAME` line,
// `=finish` to the end of the source, and an abbreviated or paragraph block
// (`=for`, `=head1`, `=item`, `=comment`, …) to the first blank line.
static size_t podBlockEnd(const std::string& src, size_t pos) {
    auto lineEnd = [&](size_t p) { size_t e = src.find('\n', p); return e == std::string::npos ? src.size() : e; };
    size_t we = pos + 1;
    while (we < src.size() && (rakuIdentCont(src[we]) || src[we] == '-')) we++;
    const std::string word = src.substr(pos + 1, we - pos - 1);
    if (word == "finish") return src.size();
    if (word == "begin") {
        size_t nb = std::min(src.find_first_not_of(" \t", we), src.size()), ne = nb;
        while (ne < src.size() && (rakuIdentCont(src[ne]) || src[ne] == '-' || src[ne] == ':')) ne++;
        const std::string name = src.substr(nb, ne - nb);
        for (size_t l = lineEnd(pos); l < src.size(); l = lineEnd(l + 1)) {
            const size_t a = src.find_first_not_of(" \t", l + 1);
            if (a == std::string::npos) break;
            if (src.compare(a, 4, "=end") != 0 || (a + 4 < src.size() && rakuIdentCont(src[a + 4]))) continue;
            const size_t b = std::min(src.find_first_not_of(" \t", a + 4), src.size());
            if (src.compare(b, name.size(), name) == 0 &&
                (b + name.size() >= src.size() || !rakuIdentCont(src[b + name.size()])))
                return lineEnd(a);
        }
        return src.size();
    }
    for (size_t l = lineEnd(pos); l < src.size(); l = lineEnd(l + 1)) {
        const size_t a = src.find_first_not_of(" \t\r", l + 1);
        if (a == std::string::npos || src[a] == '\n') return l + 1;   // a blank line
    }
    return src.size();
}

// Whether the `<` at `pos` opens a WORD LIST (`set <a b>`, `(<x y>)`), not
// less-than: it starts a line or follows an opener, a comma, `=`, `;` or a bare
// word (a listop), with blank space between. Glued to a term it subscripts.
static bool angleOpensWords(const std::string& src, size_t pos) {
    size_t b = pos;
    while (b > 0 && (src[b - 1] == ' ' || src[b - 1] == '\t')) b--;
    if (b == 0 || (src[b - 1] && std::strchr("([{,=;\n", src[b - 1]))) return true;
    if (b == pos) return false;
    size_t w = b;
    while (w > 0 && (rakuIdentCont(src[w - 1]) || src[w - 1] == '-')) w--;
    return w < b && !ascii::isdigit((unsigned char)src[w]) && Lexer::keywordStartsAt(src, w);
}

// Past a quote word's span at `pos` — `q{…}`, `qq[…]`, `Q(…)`, `qw<…>`, `q/…/` —
// or npos. (`q:to/END/` is a heredoc, and `Q｢…｣` the ｢…｣ rule's.)
static size_t quoteWordSpanEnd(const std::string& src, size_t pos) {
    size_t w = pos;
    while (w < src.size() && std::strchr("qQwx", src[w]) && src[w]) w++;
    static const std::set<std::string> kWords = {"q", "qq", "Q", "qw", "qqw", "qww", "qqww", "qx", "qqx", "Qw"};
    if (w == pos || !kWords.count(src.substr(pos, w - pos)) || w >= src.size()) return std::string::npos;
    if (src[w] == '/') {
        size_t e = w + 1;
        while (e < src.size() && src[e] != '/') e += (src[e] == '\\' && e + 1 < src.size()) ? 2 : 1;
        return std::min(e + 1, src.size());
    }
    return bracketedEnd(src, w);
}

std::vector<bool> Lexer::codeBytes(const std::string& src) {
    std::vector<bool> code(src.size(), true);
    auto text = [&](size_t a, size_t b) { for (b = std::min(b, src.size()); a < b; a++) code[a] = false; };
    std::vector<std::string> heredocs;   // the terminators of heredocs opened on this line
    size_t pos = 0;
    while (pos < src.size()) {
        const char c = src[pos];
        // A heredoc's body, from the line after its `:to/END/` to the line that
        // is END: a test that carries a program as a heredoc read that
        // program's `sub q(…)` as this file's, and its later `q[…]` was a call.
        if (c == '\n' && !heredocs.empty()) {
            const size_t from = ++pos;
            for (const std::string& t : heredocs)
                while (pos < src.size()) {
                    size_t e = src.find('\n', pos);
                    if (e == std::string::npos) e = src.size();
                    size_t a = src.find_first_not_of(" \t", pos);
                    const bool last = a < e && src.compare(a, t.size(), t) == 0 &&
                                      src.find_first_not_of(" \t\r", a + t.size()) >= e;
                    pos = e < src.size() ? e + 1 : e;
                    if (last) break;
                }
            heredocs.clear();
            text(from, pos);
            continue;
        }
        if (c == ':' && (src.compare(pos, 3, ":to") == 0 || src.compare(pos, 8, ":heredoc") == 0) &&
            pos > 0 && rakuIdentCont(src[pos - 1])) {   // (`q:to`, `qq:to`, `Q:heredoc`)
            size_t d = pos + (src[pos + 1] == 't' ? 3 : 8);
            const char o = d < src.size() ? src[d] : 0;
            const char cl = o == '<' ? '>' : o == '[' ? ']' : o == '{' ? '}' : o;
            if (o == '/' || o == '<' || o == '[' || o == '{' || o == '\'' || o == '"') {
                const size_t e = src.find(cl, d + 1);
                if (e != std::string::npos && e > d + 1 && src.find('\n', d) > e) {
                    heredocs.push_back(src.substr(d + 1, e - d - 1));
                    text(pos, e + 1);
                    pos = e + 1;
                    continue;
                }
            }
        }
        // a comment: to the end of the line, or a bracketed one (`#`( … )`, and
        // the declarator forms `#|{ … }` / `#=[ … ]`)
        if (c == '#' && !(pos && src[pos - 1] == '\\')) {
            size_t e = std::string::npos;
            if (pos + 2 < src.size() && (src[pos + 1] == '`' || src[pos + 1] == '|' || src[pos + 1] == '='))
                e = bracketedEnd(src, pos + 2);
            if (e == std::string::npos) e = std::min(src.find('\n', pos), src.size());
            text(pos, e);
            pos = e;
            continue;
        }
        if (c == '=' && pos + 1 < src.size() && ascii::isalpha((unsigned char)src[pos + 1]) && atLineStart(src, pos)) {
            const size_t e = podBlockEnd(src, pos);
            text(pos, e);
            pos = e;
            continue;
        }
        // A word list is text, and a quote in it is a word: `set <T* ' ">` opens no string
        if (c == '<' && pos + 1 < src.size() && !std::strchr("<=-~", src[pos + 1]) && angleOpensWords(src, pos)) {
            const size_t e = src.find('>', pos + 1);
            if (e != std::string::npos && e < src.find('\n', pos)) { text(pos, e + 1); pos = e + 1; continue; }
        }
        // Quoted text. A regression test carries the program `'sub q($x) { … }'`
        // as a STRING to be EVAL'd. A `'` that continues an identifier (`don't`)
        // is not a quote; skipping from one of those only loses a declaration,
        // which is the safe way to be wrong here.
        if ((c == '\'' || c == '"') && !(pos && rakuIdentCont(src[pos - 1]) && c == '\'')) {
            size_t e = pos + 1;
            while (e < src.size() && src[e] != c) e += (src[e] == '\\' && e + 1 < src.size()) ? 2 : 1;
            text(pos, e + 1);
            pos = e + 1;
            continue;
        }
        // …and a ｢…｣ span, whichever quote word opens it (the brackets nest):
        // `Q｢class Q { … }｣` is text
        if (src.compare(pos, 3, "\xEF\xBD\xA2") == 0) {
            const size_t from = pos;
            int depth = 0;
            while (pos < src.size()) {
                if (src.compare(pos, 3, "\xEF\xBD\xA2") == 0) { depth++; pos += 3; }
                else if (src.compare(pos, 3, "\xEF\xBD\xA3") == 0) { pos += 3; if (--depth == 0) break; }
                else pos++;
            }
            text(from, pos);
            continue;
        }
        if ((c == 'q' || c == 'Q') && keywordStartsAt(src, pos)) {
            const size_t e = quoteWordSpanEnd(src, pos);
            if (e != std::string::npos) { text(pos, e); pos = e; continue; }
        }
        pos++;
    }
    return code;
}

// Every `sub NAME` DECLARATION in `src`, reported to `cb`. Textual, because it
// runs before anything has been lexed, so it is deliberately narrow: only code
// counts (codeBytes: not comments, pod, strings or heredocs), and the name must be followed by what a declaration puts
// there — a signature, a body, or a trait. Prose in a comment ("declare sub tr
// to see it") therefore does not count, and neither does `subset` or `&sub`.
void Lexer::scanDeclaredSubNames(
    const std::string& src,
    const std::function<void(const std::string& name, size_t at, size_t scopeEnd)>& cb) {
    // Declarations are buffered per BLOCK, because a block's end is not known
    // until its `}` is reached. `open` is a stack of brace depths; level 0 is the
    // unit itself and closes at end of source.
    struct Pending { std::string name; size_t at; };
    std::vector<std::vector<Pending>> open(1);
    const std::vector<bool> code = codeBytes(src);
    size_t pos = 0;
    while (pos < src.size()) {
        if (!code[pos]) { pos++; continue; }   // comments, pod, quoted text, heredocs
        // Brace tracking counts code braces only. It can still be fooled by a brace
        // inside a construct this textual pass does not understand (a regex); an
        // underflow therefore falls back to unit level rather than guessing, and a
        // scope that comes out too NARROW merely leaves the quote reading in place,
        // which is where this wants to be wrong.
        if (src[pos] == '{') { open.emplace_back(); pos++; continue; }
        if (src[pos] == '}') {
            if (open.size() > 1) {
                for (auto& d : open.back()) cb(d.name, d.at, pos);
                open.pop_back();
            }
            pos++;
            continue;
        }
        // A TYPE of a quote keyword's name declares it too: `my role Q[&f] {}`
        // makes `Q[{ 1 }]` a parameterization, not a Q[…] quote (Rakudo).
        // (only where one of those words can start: this runs at every byte)
        if (src[pos] == 'r' || src[pos] == 'c' || src[pos] == 'g') {
            for (const char* kw : {"role", "class", "grammar"}) {
                const size_t kl = std::strlen(kw);
                if (src.compare(pos, kl, kw) != 0 || pos + kl >= src.size() ||
                    !ascii::isspace((unsigned char)src[pos + kl]) ||
                    !keywordStartsAt(src, pos))   // not `$.class is rw` (#302)
                    continue;
                size_t i = pos + kl;
                while (i < src.size() && ascii::isspace((unsigned char)src[i])) i++;
                // the whole name, in any script: `class Q̲x` (Q, U+0332, x)
                // declares no `Q`, and stopping at the mark made every later
                // `Q { … }` in the file the name of an undeclared type
                size_t b = i;
                if (uniIdentCharAt(src, b, true)) i = uniIdentEnd(src, b, false);
                if (i > b) open.back().push_back({src.substr(b, i - b), pos});
                break;
            }
        }
        if (src.compare(pos, 3, "sub") != 0) { pos++; continue; }
        if (!keywordStartsAt(src, pos)) { pos += 3; continue; }   // `subst`, `my-sub`, `&sub`, `.sub`
        size_t i = pos + 3;
        if (i >= src.size() || !ascii::isspace((unsigned char)src[i])) { pos += 3; continue; } // `subset`, `submethod`
        while (i < src.size() && ascii::isspace((unsigned char)src[i])) i++;
        size_t b = i;
        while (i < src.size() && (ascii::isalnum((unsigned char)src[i]) || src[i] == '_' || src[i] == '-' ||
                                  (unsigned char)src[i] >= 0x80)) {   // …and `sub q̲`, likewise
            const size_t l = (unsigned char)src[i] >= 0x80 ? uniIdentCharAt(src, i) : 1;
            if (!l) break;
            i += l;
        }
        std::string name = src.substr(b, i - b);
        size_t after = i;
        while (after < src.size() && (src[after] == ' ' || src[after] == '\t')) after++;
        // A signature, a body, or a NAMED trait. Accepting any word here was too
        // loose by half: the prose "sub tr should not…" in a comment and the text
        // "sub q in a string" both read as declarations, and the second one turned
        // `q{…}` into a call to an undefined routine for the rest of the file.
        bool declares = false;
        if (after < src.size()) {
            if (src[after] == '(' || src[after] == '{') declares = true;
            else {
                size_t tb = after;
                while (after < src.size() && ascii::isalpha((unsigned char)src[after])) after++;
                std::string trait = src.substr(tb, after - tb);
                declares = trait == "is" || trait == "of" || trait == "returns" ||
                           trait == "will" || trait == "where" || trait == "does" || trait == "handles";
            }
        }
        if (!name.empty() && declares) open.back().push_back({name, pos});
        pos = i ? i : pos + 3;
    }
    // whatever is still open — the unit, and any block whose `}` this textual
    // pass never found — runs to the end of the source
    for (auto& lvl : open)
        for (auto& d : lvl) cb(d.name, d.at, src.size());
}

void Lexer::scanQuoteWordSubs(const std::string& src,
                              std::map<std::string, std::vector<std::pair<size_t, size_t>>>& into) {
    scanDeclaredSubNames(src, [&](const std::string& n, size_t at, size_t end) {
        if (isQuoteKeyword(n) && at < end) into[n].push_back({at, end});
    });
}

// Whether the `sub` declaration at `at` carries `is export`. Traits sit between
// the signature and the body, so the header is read up to its first `{` or `;`
// outside the signature's brackets.
static bool subDeclIsExported(const std::string& src, size_t at) {
    int depth = 0;
    for (size_t i = at + 3; i < src.size(); i++) {
        const char c = src[i];
        if (c == '(' || c == '[') depth++;
        else if ((c == ')' || c == ']') && depth > 0) depth--;
        else if (depth == 0 && (c == '{' || c == ';')) return false;
        else if (depth == 0 && src.compare(i, 2, "is") == 0 && !rakuIdentCont(src[i - 1]) &&
                 i + 2 < src.size() && ascii::isspace((unsigned char)src[i + 2])) {
            size_t j = i + 2;
            while (j < src.size() && ascii::isspace((unsigned char)src[j])) j++;
            if (src.compare(j, 6, "export") == 0 && (j + 6 >= src.size() || !rakuIdentCont(src[j + 6])))
                return true;
        }
    }
    return false;
}

void Lexer::scanQuoteWordSubNames(const std::string& src, std::set<std::string>& into) {
    // Only a name the import can bring in: a sub marked `is export`. The
    // module's other subs are its own lexicals, and its `sub q` made `q{…}` a
    // call in every file that used it (#194). An `EXPORT` sub can hand out any
    // of them, and the text does not say which, so with one every name counts.
    std::vector<std::string> unexported;
    bool exportSub = false;
    scanDeclaredSubNames(src, [&](const std::string& n, size_t at, size_t) {
        const bool isSub = src.compare(at, 3, "sub") == 0;
        if (isSub && n == "EXPORT") exportSub = true;
        if (!isQuoteKeyword(n)) return;
        if (!isSub || subDeclIsExported(src, at)) into.insert(n);
        else unexported.push_back(n);
    });
    if (exportSub) into.insert(unexported.begin(), unexported.end());
}

bool Lexer::quoteWordShadowedAt(const std::string& w, size_t at) const {
    auto it = notQuoteWords_.find(w);
    if (it == notQuoteWords_.end()) return false;
    for (auto& r : it->second) if (at >= r.first && at < r.second) return true;
    return false;
}

static bool prevIsClearTerm(const std::vector<Token>& out);
// After a term, a word this file declares as an INFIX is that operator, never
// a quote: with `our &infix:<qq> = …` (or `sub infix:<qq>`), `(1, 2) qq (3, 4)`
// is the call, where `qq (…)` in term position stays a string.
bool Lexer::declaredInfixWordAfterTerm(const std::vector<Token>& out) const {
    if (infixWordsInSrc_.empty() || out.empty() || !prevIsClearTerm(out)) return false;
    size_t e = pos_;
    while (e < src_.size() && (ascii::isalnum((unsigned char)src_[e]) || src_[e] == '_' || src_[e] == '-')) e++;
    if (e == pos_) return false;
    return infixWordsInSrc_.count(src_.substr(pos_, e - pos_)) > 0;
}

// A Perl 5 TRAILING modifier — `/…/i`, `m/…/g`, `s/…/…/x` — is Raku's leading
// adverb written the old way. Rakudo's old_rx_mods looks at the one character
// tight against the closer, whatever follows it (`/a/ix` and `/a/sin` both name
// the first letter), and names its Raku spelling instead of letting the letter
// parse as something else: `/hello/i` was the regex with postfix `i` applied,
// silently case-sensitive, and `m/a/is` called Test's `is` (#168). Any other
// letter is somebody else's problem (a term, usually).
void Lexer::rejectP5RegexMods() {
    if (eof()) return;
    static const std::pair<char, const char*> kP5Mod[] = {
        {'m', "^^ and $$ anchors"}, {'s', ". or \\N"},
        {'x', "normal default whitespace"}, {'i', ":i"},
        {'g', ":g"}, {'c', ":c or :p"},
        {'e', "interpolated {...} or s{} = ... form"}};
    for (auto& [mod, use] : kP5Mod)
        if (peek() == mod) {
            std::string spell(1, mod);
            advance();
            throw ParseError("Unsupported use of /" + spell + ". In Raku please use: " +
                             use + ".", line_, "X::Obsolete",
                             {{"old", "/" + spell}, {"replacement", use}});
        }
}

bool Lexer::tryQuoteForm(Token& out) {
    size_t p = pos_;
    std::string w;
    // longest quote-form keyword is 4 chars ("qqww"): a longer alpha run can
    // never match, so stop early instead of building every identifier's prefix
    while (p < src_.size() && ascii::isalpha((unsigned char)src_[p])) {
        if (w.size() >= 5) return false;
        w += src_[p]; p++;
    }
    // A letter or mark beyond ASCII continues the NAME (`Q̲x` is Q, U+0332, x),
    // and is never a delimiter: no quote word starts here
    if ((unsigned char)src_[p] >= 0x80 && uniIdentCharAt(src_, p)) return false;
    bool isRegex = (w == "rx" || w == "m" || w == "ms" || w == "mm");
    bool isSubst = (w == "s" || w == "S" || w == "ss" || w == "SS");
    // transliteration tr/from/to/ (Raku dropped y///). `TR///` is the
    // non-mutating form: it ANSWERS the transliterated string and leaves the
    // target alone, exactly as `S///` does for substitution.
    bool isTrans = (w == "tr" || w == "TR");
    bool isWords = (w == "qw" || w == "Qw" || w == "Qww" || w == "qqw" || w == "qww" || w == "qqww"); // word-list quotes
    bool isExec = (w == "qx" || w == "qqx" || w == "Qx"); // shell-execute quotes: qx/env/
    // a q, qq or Q form left open is Rakudo's plain panic (X::Comp::AdHoc);
    // a bare '…' or "…" left open is X::Comp::FailGoal (runawayTerm)
    struct QuoteWordScope {
        int& d; bool on;
        QuoteWordScope(int& dd, bool o) : d(dd), on(o) { if (on) d++; }
        ~QuoteWordScope() { if (on) d--; }
    } quoteWordScope(tQuoteWordDepth, !isRegex && !isSubst && !isTrans);
    // Q-shorthands: Qs/Qa/Qh/Qc/Qb/Qq — `Q` with one feature adverb glued on
    const std::string word0 = w;   // as written: `qb`, before the shorthand is unfolded
    std::string shortAdv;
    if (w.size() == 2 && (w[0] == 'Q' || w[0] == 'q') && std::strchr(w[0] == 'Q' ? "sahcbqf" : "sahcbf", w[1])) {
        shortAdv = std::string(":") + w[1] + " ";
        w = w.substr(0, 1);
    }
    // …and the heredoc ones: `qqto/END/` is `qq:to/END/`, likewise qto / Qto
    else if (w == "qto" || w == "qqto" || w == "Qto") {
        shortAdv = ":to ";
        w = w.substr(0, w.size() - 2);
    }
    // y/// is Perl's; Raku refuses it at compile time with X::Obsolete
    if (w == "y" && p < src_.size() && src_[p] == '/' &&
        !(pos_ > 0 && (ascii::isalnum((unsigned char)src_[pos_ - 1]) || std::strchr(".$@%&-_'", src_[pos_ - 1])))) {
        size_t a = src_.find('/', p + 1), b = a == std::string::npos ? a : src_.find('/', a + 1);
        size_t nl = src_.find('\n', p);
        if (b != std::string::npos && (nl == std::string::npos || b < nl))
            throw ParseError("Unsupported use of y///. In Raku please use: tr///.",
                             line_, "X::Obsolete", {{"old", "y///"}, {"replacement", "tr///"}});
    }
    if (w != "q" && w != "qq" && w != "Q" && !isRegex && !isSubst && !isWords && !isTrans && !isExec) return false;
    // A sigilless TERM of this name is declared above — `my \m`, a `\m`
    // parameter, `constant m`. The NAME wins over the quote construct, which is
    // the reading Rakudo gives once the declaration is in scope: with `m`
    // undeclared it reports the same runaway this used to. PDF::Content::Ops
    // takes CMYK components as `\c, \m, \y, \k` and then writes
    // `[ c, m, y, k ]`, where the `m` opened a match with `,` for a delimiter
    // and swallowed the rest of the expression.
    if (isTermName(word0)) return false;
    // A routine of this name is declared in the unit (or imported): the call wins
    // over the quote construct, which is the reading Rakudo gives once the routine
    // is in scope. `sub tr(&body)` then makes `tr { td 'a' }` a table row rather
    // than a transliteration whose delimiters are braces.
    //
    // An ADVERB is where Rakudo draws the line, and so does this: `s:g/l/L/` and
    // `q:to/END/` stay quotes even with `&s` and `&q` imported, while `s/l/L/`
    // and `q{…}` become calls. Measured against Rakudo, both directions.
    if (!notQuoteWords_.empty() && quoteWordShadowedAt(word0, pos_)) {
        bool adverbFollows = p < src_.size() && src_[p] == ':' &&
                             p + 1 < src_.size() && src_[p + 1] != ':' &&
                             (ascii::isalpha((unsigned char)src_[p + 1]) || src_[p + 1] == '!');
        if (!adverbFollows) return false;
    }
    // A PAREN is never a quote delimiter: parens carry arguments, so `q(x)`,
    // `qq(x)`, `Q(x)`, `qw(a b)`, `m(a)` and `rx(a)` are CALLS, which is why
    // Rakudo answers `q("11000")` with "Undeclared routine q" and calls a
    // declared one instead. We used to read them as quotes with `(` `)` for
    // delimiters, so a program that declared `sub q` could never call it —
    // every other bracket pair still delimits, and `s:s,foo,bar,` is untouched.
    // …but only when the paren is ADJACENT. Whitespace turns it back into a
    // delimiter, which roast states outright: `isa-ok(rx (o), Regex)` next to
    // `throws-like 'rx(o)', X::Undeclared::Symbols, 'rx () requires whitespace
    // if the delims are parens'` (S05-metasyntax/regex.t), and
    // `ok ss (foo) = 'bar'` in S05-substitution/subst.t.
    if (p < src_.size() && src_[p] == '(') return false;
    // …nor the closer of the « » word list the word stands in: `«a q»` is
    // the words a and q
    if (guilleWords_ > 0 && src_.compare(p, guilleClose_.size(), guilleClose_) == 0) return false;
    // …nor is an apostrophe that an identifier character follows: it joins the
    // NAME, as `don't` does, so `qq'a {1} b'` is the identifier `qq'a`
    if (p + 1 < src_.size() && src_[p] == '\'' &&
        (ascii::isalpha((unsigned char)src_[p + 1]) || src_[p + 1] == '_'))
        return false;
    // adverbs between keyword and delimiter, e.g. m:i/.../ , s:g/.../.../ —
    // whitespace before/between adverbs is allowed (`q :w /a b/`); a quote form
    // only commits if a delimiter follows, so a stray `q :foo` still falls back
    std::string adverbs;
    // (a q, qq or Q may have a line end there too, as before its delimiter)
    auto skipWsBeforeAdverb = [&]() {
        size_t ws = p;
        const bool nlOk = w == "q" || w == "qq" || w == "Q";
        while (ws < src_.size() && (src_[ws] == ' ' || src_[ws] == '\t' ||
                                    (nlOk && (src_[ws] == '\n' || src_[ws] == '\r')))) ws++;
        if (ws > p && ws + 1 < src_.size() && src_[ws] == ':' &&
            (ascii::isalpha((unsigned char)src_[ws + 1]) || src_[ws + 1] == '!')) p = ws;
    };
    skipWsBeforeAdverb();
    while (p < src_.size() && src_[p] == ':') {
        size_t q = p + 1;
        std::string a;
        if (q < src_.size() && src_[q] == '!') a += src_[q++]; // negated adverb (:!s)
        while (q < src_.size() && ascii::isalnum((unsigned char)src_[q])) a += src_[q++];
        if (a.empty() || a == "!") break;
        std::string arg; // parenthesized adverb argument: :x(2), :nth(3), :nth(1,3,5)
        if (q < src_.size() && src_[q] == '(') {
            int d = 0;
            do { char c = src_[q]; if (c == '(') d++; else if (c == ')') d--; arg += c; q++; } while (q < src_.size() && d > 0);
        }
        adverbs += ":" + a + arg + " ";
        p = q;
        skipWsBeforeAdverb();
    }
    if (!shortAdv.empty()) adverbs = shortAdv + adverbs; // Qs → Q:s
    const bool explicitAdverbs = !adverbs.empty(); // the implicit :samespace below is not one
    if (w == "ss" || w == "SS") adverbs = ":samespace " + adverbs; // ss/// == s:samespace///
    if (w == "ms") adverbs = ":s " + adverbs;                       // ms// == m:sigspace//
    // whitespace is allowed before a bracketing delimiter: `s:g [ pat ] = repl`,
    // and before `/` too (`s :g /pat//`, `qw /a b/` — Rakudo accepts both)
    // (a q/qq/Q may even have its delimiter on the NEXT line: `q\n<…>`)
    { const bool nlOk = (w == "q" || w == "qq" || w == "Q");
      size_t ws = p;
      while (ws < src_.size() && (src_[ws] == ' ' || src_[ws] == '\t' ||
                                  (nlOk && (src_[ws] == '\n' || src_[ws] == '\r')))) ws++;
      if (ws > p && ws < src_.size() &&
          (src_[ws] == '(' || src_[ws] == '[' || src_[ws] == '{' || src_[ws] == '<' ||
           src_[ws] == '/')) p = ws;
      // …and before a quote or a Unicode delimiter once an ADVERB has been seen:
      // `q :to '' x 2` (the quine of issue #31 — a heredoc a blank line ends) and
      // `q :w «a b»`. The adverb is what makes the form unambiguous; a bare
      // `q 'x'` stays a call to a declared `sub q`, the same reading the
      // adjacent-paren rule above gives `q('x')`, since a one-pass lexer cannot
      // know what is declared.
      // A quote form (q, qq, Q and the word lists) takes them with no adverb
      // too, `qq ｢a｣` and `q "a"`: a declared `sub q` returned above.
      else if (ws > p && ws < src_.size() &&
               (!adverbs.empty() || w == "q" || w == "qq" || w == "Q" || isWords) &&
               !isRegex && !isSubst && !isTrans &&
               (src_[ws] == '\'' || src_[ws] == '"' || (unsigned char)src_[ws] >= 0x80))
          p = ws; }
    if (p >= src_.size()) return false;
    // A bare `Q` has NO escapes, not even of its own closing delimiter:
    // `Q[a escape\]` is the text `a escape\` (roast S17-procasync's quoting tests)
    bool rawQ = word0 == "Q";
    for (const char* a : {":b ", ":backslash ", ":q ", ":qq ", ":single ", ":double "})
        if (adverbs.find(a) != std::string::npos) rawQ = false;
    // What the delimited text BECOMES is decided by the FORM, not by which
    // delimiter carried it: qx runs a shell command, :w splits a word list, :to
    // names a heredoc terminator. The Unicode-delimiter branches below stopped
    // short of this and handed back a plain string, so `qw«a b»` called an
    // undeclared `qw` and `q:to«END»` never opened a heredoc. Answers false when
    // the form asks for none of the three — the caller then builds the string.
    // `open`/`close` are the delimiters as written, a repeated run whole.
    auto quoteFormTail = [&](const std::string& raw, const std::string& open,
                             const std::string& close) -> bool {
        // `q:x/…/` and `qq:x/…/` are the adverb spellings of qx and qqx —
        // of the plain quotes only: on a regex or a substitution `:x` is a
        // count (`s:x(2)/a/b/`), or no adverb at all (`rx:x/a/` is refused
        // below), and never a shell command
        if (isExec || ((w == "q" || w == "qq" || w == "Q") &&
                       (adverbs.find(":x ") != std::string::npos || adverbs.find(":exec ") != std::string::npos))) { // qx = literal command, qqx = interpolated command
            // single-quote semantics for qx / q:x (`\\` is one backslash);
            // Qx keeps every backslash, qqx unescapes when it interpolates
            std::string cmd = raw;
            if (w == "qx" || w == "q") {
                cmd.clear();
                for (size_t k = 0; k < raw.size(); k++) {
                    if (raw[k] == '\\' && k + 1 < raw.size() && raw[k + 1] == '\\') k++;
                    cmd += raw[k];
                }
            }
            out = make((w == "qqx" || w == "qq") ? Tok::StrInterp : Tok::StrLit, cmd);
            out.text2 = "qx";
            return true;
        }
        const bool heredocAdv = adverbs.find(":to ") != std::string::npos ||
                                adverbs.find(":heredoc ") != std::string::npos;
        // the :w / :words adverb makes any q-form a word list: `q:w /a b/`
        // (with :to/:heredoc too, but then the BODY is the word list: see below)
        if (!heredocAdv && (isWords || adverbs.find(":w ") != std::string::npos ||
            adverbs.find(":words ") != std::string::npos ||
            adverbs.find(":ww ") != std::string::npos ||
            adverbs.find(":quotewords ") != std::string::npos)) {
            out = make(Tok::QwList, raw);
            // the FORM decides quote protection (ww) and interpolation (qq):
            // the parser splits the words differently for each — qqww{ "\n" || }
            // is two words, the first a real newline (Text::Utils' suite)
            bool interpF  = (w == "qq" || w == "qqw" || w == "qqww");
            bool protectF = (w == "qww" || w == "qqww" || w == "Qww" ||
                             adverbs.find(":ww ") != std::string::npos ||
                             adverbs.find(":quotewords ") != std::string::npos);
            // …and a feature adverb changes what the words interpolate:
            // `qqw:!s[a $x]` keeps `$x`, `qww:c[a {1+1}]` runs the block,
            // `qqw:!b[a\tb]` keeps the backslash. The effective set rides on
            // the token (below); with none, the parser takes the form's own.
            // Under a lone `{` delimiter the braces are text, so the closure
            // feature goes with them.
            std::string feats = interpF ? "sahfcb" : "";
            const bool anyFeat = quoteFeatAdverbs(adverbs, feats);
            if (anyFeat && open == "{" && feats.find('c') != std::string::npos)
                feats.erase(feats.find('c'), 1);
            // a BRACE delimiter makes inner braces nesting, not closures (as
            // `qq{…}` has it): `qqw{a {1+1} c}` is ("a", "{1+1}", "c"). Only a
            // LONE brace: `qqw{{a {1+1} c}}` interpolates ("a", "2", "c").
            // (An explicit feature set has dropped `c` for it instead.)
            if ((w == "qq" || w == "qqw" || w == "qqww") && open == "{" && !anyFeat) {
                std::string esc;
                for (size_t k = 0; k < raw.size(); k++) {
                    if (raw[k] == '\\' && k + 1 < raw.size()) { esc += raw[k]; esc += raw[++k]; continue; }
                    if (raw[k] == '{' || raw[k] == '}') esc += '\\';
                    esc += raw[k];
                }
                out.text = esc;
            }
            out.text2 = protectF ? (interpF ? "qqww" : "qww")
                                 : (interpF ? "qqw"  : "qw");
            // An EXPLICIT `:v`/`:val` asks for allomorphs, which the q-family
            // does not give on its own: `qw:v[1 2/3]` is IntStr RatStr in
            // Rakudo where `qw[1 2/3]` is two Strs. The form names the split
            // and the interpolation, so it cannot carry this as well — the
            // adverb rides along as a `:v` suffix the parser strips off.
            if (adverbs.find(":v ") != std::string::npos ||
                adverbs.find(":val ") != std::string::npos) out.text2 += ":v";
            if (anyFeat) out.text2 += "\x02" + feats;
            // A `q` word list has `q`'s escapes: `\\` is one backslash and a
            // backslashed delimiter is the delimiter, so `qw[a \] b]` is
            // ("a", "]", "b"). Only the parser can apply them, since inside a
            // qww's quoted span the span's own rules hold instead, so the
            // delimiters ride along after a \x1F; their absence (Q and the qq
            // forms) means no q escapes.
            if (w[0] == 'q' && !interpF) out.text2 += "\x1F" + open + "\x1F" + close;
            return true;
        }
        // heredoc: q:to/MARKER/ — the delimited text is the terminator; body follows at line end
        if (adverbs.find(":to ") != std::string::npos || adverbs.find(":heredoc ") != std::string::npos) {
            heredocMarker_ = raw;
            heredocPending_ = true;
            heredocInterp_ = (w == "qq");
            heredocEscapes_ = (w == "q");   // Q:to keeps every backslash; q:to unescapes
            // A heredoc may carry interpolation adverbs of its own: `qq:!c:to/CODE/`
            // interpolates variables but NOT `{…}` blocks — Test::Output's suite builds
            // Raku source that way, and running those blocks while merely BUILDING the
            // string is the difference between a test and a syntax-shaped accident.
            heredocFeats_.clear();
            if (heredocInterp_) {
                std::string feats = "sahfcb";
                auto drop = [&](const char* nm, char f) {
                    if (adverbs.find(":!" + std::string(nm) + " ") != std::string::npos) {
                        size_t at = feats.find(f);
                        if (at != std::string::npos) feats.erase(at, 1);
                    }
                };
                drop("s", 's'); drop("scalar", 's'); drop("a", 'a'); drop("array", 'a');
                drop("h", 'h'); drop("hash", 'h'); drop("f", 'f'); drop("function", 'f');
                drop("c", 'c'); drop("closure", 'c'); drop("b", 'b'); drop("backslash", 'b');
                if (feats != "sahfcb") heredocFeats_ = feats;
            }
            else {
                // A `q`/`Q` heredoc with POSITIVE interpolation adverbs —
                // `q:s:to/END/` interpolates scalars, `Q:c:s:to/END/` scalars
                // and closures. Only `qq:to` turned interpolation on, so these
                // came out as their own literal source text: FEN::Result's
                // show-state printed "$.active-color", and
                // Image::Markup::Utilities emitted its whole SVG template
                // verbatim. The adverbs ADD to an otherwise inert quote, which
                // is the mirror image of the `:!x` subtraction above.
                std::string feats;
                auto add = [&](const char* nm, char f) {
                    if (adverbs.find(":" + std::string(nm) + " ") != std::string::npos &&
                        feats.find(f) == std::string::npos) feats += f;
                };
                add("s", 's'); add("scalar", 's'); add("a", 'a'); add("array", 'a');
                add("h", 'h'); add("hash", 'h'); add("f", 'f'); add("function", 'f');
                add("c", 'c'); add("closure", 'c'); add("b", 'b'); add("backslash", 'b');
                if (!feats.empty()) {
                    heredocInterp_ = true;
                    heredocFeats_  = feats;
                    // `q` already unescapes; `Q` keeps every backslash unless
                    // `:b` was the adverb that asked for it.
                    heredocEscapes_ = (w == "q") || feats.find('b') != std::string::npos;
                }
            }
            out = make(heredocInterp_ ? Tok::StrInterp : Tok::StrLit, ""); // body filled at line end
            // `q :heredoc :w "EOF"` — the body, once read, splits into words;
            // and so does a word-list FORM's: `qqw:to/END/`, `qww:to/END/`.
            // Those read as plain strings, uninterpolated even under qqw.
            if (isWords || adverbs.find(":w ") != std::string::npos || adverbs.find(":words ") != std::string::npos ||
                adverbs.find(":ww ") != std::string::npos || adverbs.find(":quotewords ") != std::string::npos) {
                heredocFeats_.clear();
                out = make(Tok::QwList, "");
                const bool interpF  = (w == "qq" || w == "qqw" || w == "qqww");
                const bool protectF = (w == "qww" || w == "qqww" || w == "Qww" ||
                                       adverbs.find(":ww ") != std::string::npos ||
                                       adverbs.find(":quotewords ") != std::string::npos);
                heredocInterp_ = interpF;
                out.text2 = protectF ? (interpF ? "qqww" : "qww") : (interpF ? "qqw" : "qw");
                if (adverbs.find(":v ") != std::string::npos || adverbs.find(":val ") != std::string::npos)
                    out.text2 += ":v";
                std::string feats = interpF ? "sahfcb" : "";
                if (quoteFeatAdverbs(adverbs, feats)) out.text2 += "\x02" + feats;
                // a `q` heredoc's `\\` is the parser's to unescape, word by word,
                // like any `q` word list's: done here over the whole body, a
                // qww's "…" span would see its backslashes twice. There is no
                // delimiter to escape, so the two delimiters are empty.
                if (w[0] == 'q' && !interpF) { heredocEscapes_ = false; out.text2 += "\x1F\x1F"; }
            }
            return true;
        }
        return false;
    };
    // `m°b°`, `s€a€b€` — a match or substitution takes a Unicode SYMBOL or
    // punctuation character as its delimiter too (S05-metasyntax/delimiters.t),
    // the same one closing, when every closer it needs is on this line
    if ((isRegex || w == "s" || w == "ss") && (unsigned char)src_[p] >= 0xC2) {
        unsigned char b0 = (unsigned char)src_[p];
        size_t dlen = b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : 2;
        uint32_t cp = b0 & (0xFF >> (dlen + 1));
        for (size_t k = 1; k < dlen && p + k < src_.size(); k++) cp = (cp << 6) | ((unsigned char)src_[p + k] & 0x3F);
        std::string cat = uniGeneralCategory(cp);
        if (!cat.empty() && (cat[0] == 'S' || cat[0] == 'P') &&
            cat != "Ps" && cat != "Pe" && cat != "Pi" && cat != "Pf" && p + dlen <= src_.size()) {
            const std::string D = src_.substr(p, dlen);
            size_t need = isSubst ? 2 : 1, q = p + dlen;
            while (q < src_.size() && src_[q] != '\n' && need) {
                if (src_[q] == '\\') { q += 2; continue; }
                if (src_.compare(q, dlen, D) == 0) { need--; q += dlen; } else q++;
            }
            if (need == 0) {
                while (pos_ < p) advance();
                for (size_t k = 0; k < dlen; k++) advance();
                auto readTo = [&]() {
                    std::string raw;
                    while (!eof() && src_.compare(pos_, dlen, D) != 0) {
                        if (peek() == '\\') { raw += advance(); if (!eof()) raw += advance(); continue; }
                        raw += advance();
                    }
                    for (size_t k = 0; k < dlen && !eof(); k++) advance();
                    return raw;
                };
                std::string pat = readTo();
                if (isSubst) {
                    std::string repl = readTo();
                    rejectP5RegexMods();
                    out = make(Tok::SubstLit, adverbs + pat);
                    out.text2 = repl;
                    return true;
                }
                rejectP5RegexMods();
                out = make(Tok::RegexLit, adverbs + pat);
                out.flag = (w == "rx");
                if (w == "m" || w == "mm" || w == "ms") out.ival = 1;
                return true;
            }
            // …and a SYMBOL delimiter (not punctuation, which might be an
            // operator) that never closes is Rakudo's grouped compile error —
            // the runaway regex plus whatever it tripped over on the way
            // (`m☃.☄`, S02-literals/quoting-unicode.t)
            if (cat[0] == 'S' && w == "m" && !explicitAdverbs)
                throw ParseError("Couldn't find terminator " + D + " (corresponding " + D +
                                 " was at line " + std::to_string(line_) + ")",
                                 line_, "X::Comp::Group", {});
        }
    }
    // A qq-family quote interpolates, so a variable's postfix chain inside it is
    // Raku code and may legitimately carry this quote's delimiter:
    // `qq{@a.join("}")}`. Scan such a chain as a unit, exactly as lexQuoted()
    // does for `"…"`. Regex/subst parts are excluded — their own quote and
    // character-class handling below owns that text.
    // …and so is a `{…}` closure, once the form has the closure feature:
    // `qq[a {"]"} b]` is `a ] b` in Rakudo, where the `]` in the block's string
    // ended the quote. A heredoc's delimited text is its terminator, not a body.
    // (Which delimiter carries the quote matters too: see `closureDelim` below.)
    bool interpChain = false, closures = false, backslashes = false;
    if (!isRegex && !isSubst && !isTrans) {
        std::string feats = (w.rfind("qq", 0) == 0) ? "sahfcb" : "";
        quoteFeatAdverbs(adverbs, feats);
        interpChain = feats.find_first_of("sah") != std::string::npos;
        backslashes = feats.find('b') != std::string::npos;
        closures = feats.find('c') != std::string::npos &&
                   adverbs.find(":to ") == std::string::npos &&
                   adverbs.find(":heredoc ") == std::string::npos;
    }
    // arbitrary Unicode delimiter: `Q:b♥…♥` — the same codepoint closes.
    // Every q-family form (not m/s/tr). `q｢…｣` is one of these: the standalone
    // ｢…｣ quote handled elsewhere never sees the `q`, so excluding the pair
    // here left `q:to｢END｣` as an undeclared call.
    if (!isRegex && !isSubst && !isTrans && (unsigned char)src_[p] >= 0x80) {
        unsigned char b0 = (unsigned char)src_[p];
        int dlen = b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : 2;
        if (p + dlen <= src_.size()) {
            std::string D = src_.substr(p, dlen);
            const std::string DC = uniDelimCloser(D);
            // A BRACKETING pair nests, as it does in every Raku quote:
            // `q｢a ｢b｣ c｣` is `a ｢b｣ c`, where the first ｣ used to end the
            // string and leave ` c｣` behind as code. A repeated opener is one
            // delimiter, `Q｢｢a｣b｣｣` (only an equally long closer run ends it,
            // only an equally long opener run nests). A lone symbol closes
            // itself and nests nothing.
            const bool nests = DC != D;
            while (pos_ < p) advance();
            const int startLine = line_;
            std::string open = D, shut = DC;
            for (int k = 0; k < dlen; k++) advance(); // opening delimiter
            while (nests && src_.compare(pos_, D.size(), D) == 0) {
                for (int k = 0; k < dlen; k++) advance();
                open += D; shut += DC;
            }
            auto at = [&](const std::string& s) { return src_.compare(pos_, s.size(), s) == 0; };
            auto take = [&](std::string& raw, const std::string& s) {
                for (size_t k = 0; k < s.size(); k++) raw += advance();
            };
            std::string raw;
            int depth = 0;
            for (;;) {
                if (eof()) runawayTerm(shut, open, startLine);
                // a backslashed delimiter is text, never a nesting step or the
                // end — except in a bare `Q`, which has no escapes at all
                if (peek() == '\\' && !rawQ) {
                    raw += advance();
                    if (eof()) continue;
                    if (at(open)) take(raw, open);
                    else if (at(shut)) take(raw, shut);
                    else if (at(D)) take(raw, D);
                    else if (at(DC)) take(raw, DC);
                    else raw += advance();
                    continue;
                }
                // code inside the quote — a variable's postfix chain, a `{…}`
                // closure — owns its strings: `qq｢@a.join("｣")｣`, `qq｢a {"｣"} b｣`
                const char ch = peek();
                if (interpChain && (ch == '$' || ch == '@' || ch == '%' || ch == '&')) {
                    raw += advance();
                    for (size_t e = interpChainEnd(src_, pos_, D, DC); pos_ < e; ) raw += advance();
                    continue;
                }
                if (closures && ch == '{') { raw += advance(); copyCodeBlock(raw); continue; }
                if (nests && at(open)) { depth++; take(raw, open); continue; }
                if (at(shut)) {
                    if (depth == 0) break;
                    depth--; take(raw, shut); continue;
                }
                raw += advance();
            }
            for (size_t k = 0; k < shut.size(); k++) advance(); // closing delimiter
            if (quoteFormTail(raw, open, shut)) return true;
            bool interp = (w == "qq");
            std::string feats = interp ? "sahfcb" : "";
            bool anyFeat = quoteFeatAdverbs(adverbs, feats);
            // `q…` collapses \\ → \ and a backslashed delimiter to the delimiter,
            // as the ASCII-delimited `q[…]` below does
            if (!anyFeat && w == "q") raw = qUnescape(raw, open, shut);
            if (anyFeat) out = feats.empty() ? make(Tok::StrLit, raw)
                                             : make(Tok::StrInterp, "\x02" + feats + "\x02" + raw);
            else if (interp) out = make(Tok::StrInterp, raw);
            else out = make(Tok::StrLit, raw);
            return true;
        }
    }
    // A BARE lower-case `m`/`rx`/`s` takes any of the other documented
    // delimiters too — `m^b^`, `s$a$b$`, `m;b;` (S05-metasyntax/delimiters.t)
    // — when it sits tight against the keyword and its closer (twice more for
    // `s`) is on the same line. The adverbed forms above take them already;
    // `S`/`TR` stay conservative, where `S%pat%` and `S % $x` are one lexer
    // decision apart. A `=` that starts `=>` is a pair, never a delimiter.
    // The q family and its word lists take the same set on the same terms:
    // `q+{{planet}}+` is how Template::Mustache's spec tests write a lambda
    // whose body is full of braces, and `q;abc;`, `q,abc,` and `q.abc.` are
    // quotes too, as Rakudo reads them: a sigilless term NAMED q is one the
    // lexer has seen declared (refreshTermNames: `my \q`, `\q`, `|q`,
    // `constant q`), and the quote is never asked for it.
    const bool qForm = w == "q" || w == "qq" || w == "Q" || isWords;
    auto bareRxDelim = [&](char dc) -> bool {
        if (!((isRegex && w != "mm") || w == "s" || w == "ss" || qForm)) return false;
        if (!std::strchr("^$%@&=?*+;.,\"`", dc) || dc == '\0') return false;
        if (dc == '=' && p + 1 < src_.size() && (src_[p + 1] == '>' || src_[p + 1] == '=')) return false;
        size_t need = isSubst ? 2 : 1, q = p + 1;
        // (a q-form's text may run over lines: `q,two\nlines,`)
        for (; q < src_.size() && (qForm || src_[q] != '\n') && need; q++) {
            if (src_[q] == '\\') { q++; continue; }
            if (src_[q] == dc) need--;
        }
        return need == 0;
    };
    // A Unicode BRACKET delimits the regex family too: `rx｢\d+｣`, `m⟨x⟩`,
    // `s｢a｣ = "b"`, `tr｢a..c｣｢A..C｣`, after whitespace as well (`m ｢x｣`), as
    // Rakudo reads them all. It nests like an ASCII bracket, and from here on
    // the delimiters are held as strings, `dS` and `closeS`; a doubled opener
    // is one delimiter (`rx｢｢x｣｣`). The q-family took its Unicode delimiters
    // above, and a lone symbol (`m°b°`) closes itself in the branch before.
    std::string dS, closeS;
    if (isRegex || isSubst || isTrans) {
        size_t q = p;
        while (q < src_.size() && (src_[q] == ' ' || src_[q] == '\t')) q++;
        const unsigned char b0 = q < src_.size() ? (unsigned char)src_[q] : 0;
        const size_t dlen = b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : 2;
        if (b0 >= 0xC2 && q + dlen <= src_.size()) {
            const std::string D = src_.substr(q, dlen), DC = uniDelimCloser(D);
            if (DC != D) {
                p = q; dS = D; closeS = DC;
                for (size_t r = p + dlen; src_.compare(r, dlen, D) == 0; r += dlen) { dS += D; closeS += DC; }
            }
        }
    }
    const bool uniDelim = !dS.empty();
    auto atS = [&](const std::string& t) { return src_.compare(pos_, t.size(), t) == 0; };
    char d = uniDelim ? '\0' : src_[p];
    char close = '\0';
    bool bracket = true;
    if (!uniDelim) switch (d) {
        case '(': close = ')'; break;
        case '{': close = '}'; break;
        case '[': close = ']'; break;
        case '<': close = '>'; break;
        // `~` is a legal delimiter for every quote form and is common in code
        // that quotes text full of slashes: Apache::LogFormat builds its
        // compiler with `q~…~`, Data::Dump::Tree renames accessors with
        // `s~^(.).~$0.~`. It is only ever read as one here when it sits TIGHT
        // behind the keyword, and a declared `&q`/`&s` already wins over the
        // quote (quoteWordShadowedAt), which is where `$a ~ $b` lives.
        case '/': case '|': case '!': case '~': close = d; bracket = false; break;
        // qx`pwd` — the backtick is the shell form's natural delimiter
        case '`': if (!isExec && !bareRxDelim(d)) return false; close = d; bracket = false; break;
        case ',': // comma delimiter: bare `m,pat,` is documented Raku; bare
            // `s,`/`S,` stays a term/call — Rakudo disambiguates those via
            // declared-symbol lookup (`foo(S,S)` passes type args, roast
            // subsignature.t), which a one-pass lexer cannot do. With
            // adverbs (`s:s,foo,bar,`) the form is unambiguous.
            if (!(isRegex || ((isSubst || isTrans) && !adverbs.empty()) || bareRxDelim(d))) return false;
            close = d; bracket = false; break;
        // A NUL byte is a legal delimiter too: roast EVALs `(q\0foo bar\0)`.
        case '\0': if (isRegex || isSubst || isTrans) return false; close = d; bracket = false; break;
        case '\'': case '"': // q'…' / q:to'END' — quote or heredoc terminator in quotes
            if ((isSubst || isTrans) && !(d == '"' && bareRxDelim(d))) return false; // s'…' isn't a substitution delimiter here
            close = d; bracket = false; break;
        default:
            // ADVERBED regex/subst forms take ANY documented-legal delimiter:
            // everything but whitespace, alphanumerics, ':' (adverb clash) and
            // '#' (comment) — `m:i;pat;`, `s:g=a=b=`, … . Bare forms keep the
            // conservative set above: without Rakudo's declared-symbol lookup
            // the lexer cannot tell `S%pat%` from `S % $x` (infix %).
            // '_' is a WORD character, never a delimiter — C's ispunct says
            // otherwise, and `ss`/`SS` carry an implicit :samespace that makes
            // `adverbs` non-empty, so every identifier starting with a quote
            // keyword plus underscore (SS_CENTER, m_A, q_x) lexed as a quote
            // and swallowed the rest of the line. Rakudo reads all of those as
            // undeclared routines, i.e. as plain identifiers.
            if ((isRegex || isSubst || isTrans) && explicitAdverbs &&
                (unsigned char)d < 0x80 && ascii::ispunct((unsigned char)d) &&
                d != ':' && d != '#' && d != '_' &&
                // a CLOSING bracket never opens a quote: `self<ms>` is an angle
                // subscript, and `ms>` inside it read as `m:s` delimited by `>`,
                // swallowing Intl::LanguageTag's next 20 lines into a regex
                d != '>' && d != ')' && d != ']' && d != '}') { close = d; bracket = false; break; }
            if (bareRxDelim(d)) { close = d; bracket = false; break; }
            // the SHELL forms take any punctuation too: `qx=cmd=` (roast
            // S02-literals/quoting.t) — `qx` is no name a term would carry
            if (isExec && (unsigned char)d < 0x80 && ascii::ispunct((unsigned char)d) &&
                d != ':' && d != '#' && d != '_' && d != '>' && d != ')' && d != ']' && d != '}' && d != ';' && d != ',')
                { close = d; bracket = false; break; }
            return false;
    }
    if (!uniDelim) { dS = std::string(1, d); closeS = std::string(1, close); }
    // A bracketed substitution needs TWO groups: s(pat)(repl) / S[a][b], OR the
    // assignment form s[pat] = repl. If neither follows, this is really a call like
    // S(5) or s($x) — not a substitution — so let it lex as an identifier instead.
    bool assignForm = false;
    std::string assignOp; // s[pat] OP= repl : "" = plain `=`, else the op (`+`, `x`, …)
    if (isSubst && bracket) {
        int depth = 0; size_t q = p;
        while (q < src_.size()) {
            if (src_.compare(q, dS.size(), dS) == 0) { depth++; q += dS.size(); }
            else if (src_.compare(q, closeS.size(), closeS) == 0) { depth--; q += closeS.size(); if (depth == 0) break; }
            else q++;
        }
        while (q < src_.size() && ascii::isspace((unsigned char)src_[q])) q++;
        // any assignment operator: `=`, `+=`, `x=`, `~=`, `//=`, … (not `==`/`=~`/`=>`)
        size_t r = q; std::string op;
        while (r < src_.size() && (ascii::isalnum((unsigned char)src_[r]) || strchr("+-*/~%.|&^", src_[r]))) op += src_[r++];
        if (r < src_.size() && src_[r] == '=' && (r + 1 >= src_.size() || (src_[r + 1] != '=' && src_[r + 1] != '~' && src_[r + 1] != '>')))
            { assignForm = true; assignOp = op; }
        // a Unicode bracket has ONLY the assignment form: `s｢a｣｢b｣` is
        // Rakudo's "Missing assignment operator", not a two-group substitution
        else if (uniDelim)
            throw ParseError("Missing assignment operator", line_, "X::Syntax::Missing",
                             {{"what", "assignment operator"}});
        else if (q >= src_.size() || src_[q] != d) return false;
    }
    // A lone `{` DELIMITER makes every inner `{` a nesting step, never a
    // closure, whatever the adverbs say: Rakudo reads `qq:c{a {1+1} b}` as
    // `a {1+1} b`, because the opener is tried before any escape. A doubled
    // `{{` opener frees the single `{` again (`qq{{a {1+1} b}}` is `a 2 b`).
    // `reps` is only known once the opener is read; readPart runs for reps == 1.
    auto closureDelim = [&](int reps) { return closures && !(d == '{' && reps == 1); };
    // regex/subst PATTERN: '...'/{...}/<...>/[...] protect the delimiter, a
    // bracketing one as well: `m{ '}' }`, `m{ ｢x}y｣ }`, `rx｢ a '｣' b ｣`,
    // `m｢ <[x｣]> ｣`. (Brackets used to skip this, so the first `}` ended
    // `m{ '}' }` inside its quote.)
    bool patQuoteAware = isRegex || isSubst;
    bool codeBlocks = (isRegex || isSubst); // regex/subst may contain { ... } embedded code
    // Perl-5 regex mode (rx:P5/…/) uses Perl bracket semantics where `[` does not
    // nest like Raku char classes, so don't shield the delimiter inside `[ ]` there.
    bool p5 = adverbs.find("P5") != std::string::npos || adverbs.find("Perl5") != std::string::npos;
    int startLine = line_; // set again below, once the opening delimiter is consumed
    // `isRepl` marks the SECOND half of s/pat/repl/ — Rakudo names that part
    // rather than reporting a plain missing terminator.
    auto readPart = [&](bool quoteAware, bool blocks, bool isRepl = false) -> std::string {
        std::string raw;
        int depth = 1;
        bool closed = false;
        char q = 0;
        int bd = 0; // { } embedded-code-block nesting
        int sd = 0; // [ ] nesting: a char class <-[/]> / group shields the delimiter
        bool inClass = false; // …and inside a class the brackets are MEMBERS, not nesting
        bool classOpen = false; // just opened a P5 class: a `]` here is a member
        size_t commentAt = std::string::npos; // where a `#` comment ate the closing delimiter
        while (!eof()) {
            char ch = peek();
            if (ch == '\\' && !rawQ) { classOpen = false; advance(); raw += '\\'; if (!eof()) raw += advance(); continue; }
            if (interpChain && (ch == '$' || ch == '@' || ch == '%' || ch == '&')) {
                raw += advance();
                for (size_t e = interpChainEnd(src_, pos_); pos_ < e; ) raw += advance();
                continue;
            }
            if (ch == '{' && closureDelim(1)) { raw += advance(); copyCodeBlock(raw); continue; }
            // inside a { ... } code block (regex pattern OR subst replacement): it is
            // Raku, so track string quotes — a brace in a string ('}' / "}") is not a
            // block delimiter and must not miscount the nesting
            if (blocks && bd > 0) {
                if (q) { if (ch == q) q = 0; raw += advance(); continue; }
                if (skipCodeCharClass(raw)) continue;
                if ((ch == '\'' && !codeNameApostrophe(raw, peek(1))) || ch == '"') { q = ch; raw += advance(); continue; }
                if (ch == '{') bd++;
                else if (ch == '}') bd--;
                raw += advance();
                continue;
            }
            if (quoteAware && q) {
                // `{ … }` in a "…" atom is code, whose strings may hold a `"`
                if (q == '"' && ch == '{' && !isRepl) { raw += advance(); copyCodeBlock(raw); continue; }
                if (ch == q) q = 0;
                raw += advance(); continue;
            }
            // A Perl-5 pattern has no quote construct and no group form of `[ ]`:
            // the brackets ARE the character class and everything in it — quotes
            // included — is a member. HTTP::Tinyish's header token
            //   rx:P5/[^][\x00-\x1f\x7f()<>@,;:\\"\/?={} \t]+/
            // opened a string at that `"`, which then ran to the end of the file
            // and was reported as an unterminated string 30 lines later. A `]`
            // in first position (`[]…]`, `[^]…]`) is a member as well.
            if (quoteAware && p5 && !isRepl) {
                if (inClass) {
                    if (ch == ']' && !classOpen) inClass = false; // …and only this ends it
                    if (ch != '^') classOpen = false;             // first position survives only across `^`
                    raw += advance(); continue;
                }
                if (ch == '[') { inClass = true; classOpen = true; raw += advance(); continue; }
                if (ch == '\'' || ch == '"') { raw += advance(); continue; } // a literal character
            }
            // quotes open only outside a CHAR CLASS — there a quote is a MEMBER
            // (<-["]> = anything but a double quote). Inside a plain GROUP they
            // quote as usual, and must: `rx/ [ ']' ] /` read the `]` as the
            // group's closer and the second quote opened a string to end of file.
            // (The other two scanners — the bare `/…/` one and tryRuleDecl —
            // already had this rule.)
            if (quoteAware && !inClass && (ch == '\'' || ch == '"') && ch != close &&
                !(ch == '\'' && rxNameApostrophe(raw, peek(1)))) { q = ch; raw += advance(); continue; }
            if (quoteAware && !inClass && (unsigned char)ch >= 0x80 && skipUniQuote(raw)) continue;
            // a `#` comment runs to the end of the line: a delimiter inside it
            // is commentary, not the end of the pattern
            if (quoteAware && !p5 && !isRepl && !inClass && ch == '#') {
                size_t at = raw.size();
                skipRegexComment(raw);
                // the comment swallowed the closer: remember where the pattern was
                if (commentAt == std::string::npos && raw.find(closeS, at) != std::string::npos) commentAt = at;
                continue;
            }
            // …and a `{` inside a character class is a member, not a block:
            // `rx/ <[{"]> /` opened one that never closed, and the scan ran on
            if (blocks && !inClass && ch == '{') { bd++; raw += advance(); continue; } // enter code block
            // Raku regex/subst pattern: `[ ... ]` groups & char classes (incl. <-[/]>) shield the delimiter
            // Inside a CHARACTER CLASS a `[` is a literal member, not a nested
            // group: `<-[^$\\.*+?()[\]{}|]>` (ECMA262Regex's pattern-character)
            // counted that `[` as an opener, so the class never closed and the
            // scan swallowed the rest of the FILE — which is why the error landed
            // 400 lines later at the last `}`. A class opens with `<[`, `<-[`,
            // `<+[` or `+[`/`-[` inside a set expression, and cannot nest.
            if (quoteAware && !p5 && ch == '[') {
                if (inClass) { raw += advance(); continue; }   // a member
                if (rxClassOpener(raw)) inClass = true;
                sd++; raw += advance(); continue;
            }
            if (quoteAware && !p5 && ch == ']' && sd > 0) {
                sd--; if (inClass) inClass = false;
                raw += advance(); continue;
            }
            if (sd == 0 && bracket && atS(dS)) { depth++; for (size_t k = 0; k < dS.size(); k++) raw += advance(); continue; }
            // `$/` in a REPLACEMENT is the match variable, not the end of the
            // replacement: HTTP::Tinyish writes `s/…/$/[0]/`, where reading the
            // `/` of `$/` as the delimiter left `[0]/;` as stray code and the
            // error surfaced far away as an unterminated string.
            if (isRepl && atS(closeS) && !raw.empty() && raw.back() == '$') { raw += advance(); continue; }
            if (sd == 0 && atS(closeS)) {
                if (--depth == 0) { for (size_t k = 0; k < closeS.size(); k++) advance(); closed = true; break; }
                for (size_t k = 0; k < closeS.size(); k++) raw += advance();
                continue;
            }
            raw += advance();
        }
        if (!closed) {
            if (isRepl)
                throw ParseError("Malformed replacement part; couldn't find final " + closeS,
                                 line_, true);
            // `m/foo (#) bar /` — the comment took the `)` AND the delimiter; Rakudo
            // reports the group left open where the comment began
            if (commentAt != std::string::npos) {
                int pd = 0;
                for (size_t k = 0; k < commentAt; k++) {
                    if (raw[k] == '\\') { k++; continue; }
                    if (raw[k] == '(') pd++; else if (raw[k] == ')') pd--;
                }
                if (pd > 0)
                    throw ParseError("Unable to parse regex; couldn't find final ')'", startLine, "X::Comp::Group",
                                     {{"panic", "X::Comp::AdHoc"}, {"panic-msg", "Unable to parse regex; couldn't find final ')'"}});
            }
            runawayTerm(closeS, dS, startLine);
        }
        return raw;
    };
    while (pos_ < p) advance(); // consume keyword + adverbs
    startLine = line_;
    for (size_t k = 0; k < dS.size(); k++) advance(); // opening delimiter
    // repeated bracket delimiters: q{{ … }} / q[[[ … ]]] — only an equally long
    // run of closers ends the quote; shorter runs are literal content
    int reps = 1;
    while (bracket && !isRegex && !isSubst && !isTrans && peek() == d) { advance(); reps++; }
    if (reps > 1) { dS = std::string(reps, d); closeS = std::string(reps, close); }
    std::string raw;
    if (reps > 1) {
        int rdepth = 1;
        bool closed = false;
        // `qq{{…}}` interpolates its lone-brace closures, so a `{{`/`}}` run —
        // text here — must reach parseInterpString backslashed, the one literal
        // brace it knows: `qq{{a {{1}} {2} b}}` is `a {{1}} 2 b`. Without the
        // backslash feature (`Q:c{{…}}`) there is no such spelling.
        const bool litBraces = d == '{' && closureDelim(reps) && backslashes;
        auto runText = [&](char c, bool afterBackslash) {
            for (int k = 0; k < reps; k++) {
                if (litBraces && (k > 0 || !afterBackslash)) raw += '\\';
                raw += c;
            }
        };
        while (!eof()) {
            char ch = peek();
            // `\\` is one escape, and so is a backslash before a WHOLE run:
            // `q[[a \]] b]]` is `a ]] b`, while in `q{{a \} b}}` the lone `}`
            // was never the delimiter and `\}` stays as written. A bare `Q`
            // has no escapes at all. Any other escaped character is text, as
            // readPart has it: `qq{{a \{1} b}}` opens no closure.
            if (ch == '\\' && !rawQ) {
                raw += advance();
                if (peek() == '\\') { raw += advance(); continue; }
                bool run = false;
                for (char dc : {close, d}) {
                    int n = 0; while (peek(n) == dc) n++;
                    if (n >= reps) { for (int k = 0; k < reps; k++) advance(); runText(dc, true); run = true; break; }
                }
                if (!run && !eof()) raw += advance();
                continue;
            }
            if (interpChain && (ch == '$' || ch == '@' || ch == '%' || ch == '&')) {
                raw += advance();
                for (size_t e = interpChainEnd(src_, pos_); pos_ < e; ) raw += advance();
                continue;
            }
            if (ch == d) {
                int run = 0; while (peek(run) == d) run++;
                if (run >= reps) { for (int k = 0; k < reps; k++) advance(); runText(d, false); rdepth++; continue; }
            }
            // (after the run check: in `qq{{…}}` a `{{` nests, a lone `{` is code)
            if (ch == '{' && closureDelim(reps)) { raw += advance(); copyCodeBlock(raw); continue; }
            if (ch == close) {
                int run = 0; while (peek(run) == close) run++;
                if (run >= reps) {
                    for (int k = 0; k < reps; k++) advance();
                    if (--rdepth == 0) { closed = true; break; }
                    runText(close, false);
                    continue;
                }
            }
            raw += advance();
        }
        if (!closed) // `q[[ … ` — only a run of `reps` closers ends it
            runawayTerm(std::string(reps, close), std::string(reps, d), startLine);
    }
    else raw = readPart(patQuoteAware, codeBlocks);
    // qx / :w / :to are decided by the form
    if (quoteFormTail(raw, dS, closeS)) return true;
    if (isSubst || isTrans) {
        std::string repl;
        if (assignForm) { // s[pat] OP= repl : the RHS applied per match
            while (!eof() && ascii::isspace((unsigned char)peek())) advance();
            for (size_t k = 0; k < assignOp.size() && !eof(); k++) advance(); // skip the op prefix
            if (peek() == '=') advance();
            while (!eof() && ascii::isspace((unsigned char)peek())) advance();
            std::string rhs; bool wasStr = false; char rq = peek();
            if (rq == '"' || rq == '\'') {
                wasStr = true;
                const int rqLine = line_;
                advance(); // opening quote
                while (!eof() && peek() != rq) {
                    if (peek() == '\\') { rhs += advance(); if (!eof()) rhs += advance(); }
                    else rhs += advance();
                }
                if (eof())
                    runawayQuote(rq == '\'' ? "single quotes" : "double quotes",
                                 rq == '\'' ? "\"'\"" : "'\"'", rqLine);
                advance(); // closing quote
            } else {
                // capture the RHS expression up to a statement/argument boundary
                // …except that a parenless LIST OPERATOR owns the commas after it:
                // `s{a} = join "|", 1, 2` replaces with "1|2", where `s{a} = $x, 1`
                // ends at the comma. Only the shape can tell them apart here, so a
                // top-level comma stops the scan unless what we have so far is a
                // bare `name ARG` call (no parens, not a statement keyword).
                auto listopSoFar = [](const std::string& r) {
                    size_t b = 0; while (b < r.size() && ascii::isspace((unsigned char)r[b])) b++;
                    if (b >= r.size() || !(ascii::isalpha((unsigned char)r[b]) || r[b] == '_')) return false;
                    size_t e = b;
                    while (e < r.size() && (ascii::isalnum((unsigned char)r[e]) || r[e] == '_' ||
                                            r[e] == '-' || r[e] == '\'' || r[e] == ':')) e++;
                    if (e >= r.size() || !ascii::isspace((unsigned char)r[e])) return false; // `foo(…)` / bare term
                    static const std::set<std::string> kNotListops = {
                        "do", "if", "unless", "while", "until", "for", "given", "when",
                        "my", "our", "has", "state", "anon", "sub", "return", "loop"};
                    if (kNotListops.count(r.substr(b, e - b))) return false;
                    while (e < r.size() && ascii::isspace((unsigned char)r[e])) e++;
                    return e < r.size() && r[e] != '{'; // a block argument is not a list
                };
                int pd = 0, bd = 0, brd = 0;
                while (!eof()) {
                    char ch = peek();
                    if (pd == 0 && bd == 0 && brd == 0 && ch == ',' && listopSoFar(rhs)) {
                        rhs += advance(); continue;
                    }
                    if (pd == 0 && bd == 0 && brd == 0 &&
                        (ch == ',' || ch == ';' || ch == ')' || ch == '}' || ch == ']')) break;
                    if (ch == '(') pd++; else if (ch == ')') pd--;
                    else if (ch == '{') bd++; else if (ch == '}') bd--;
                    else if (ch == '[') brd++; else if (ch == ']') brd--;
                    rhs += advance();
                }
                while (!rhs.empty() && ascii::isspace((unsigned char)rhs.back())) rhs.pop_back();
            }
            if (assignOp.empty()) {
                // plain `= "str"` keeps its raw content (which may be a `{…}` code
                // replacement or an interpolated string); `= EXPR` becomes code.
                // A single-quoted one is no template: `s[X] = '\x41'` puts in
                // the four characters, so it goes in as code too.
                repl = wasStr && rq != '\'' ? rhs : wasStr ? ("{'" + rhs + "'}") : ("{" + rhs + "}");
            } else {
                // `OP= X` → `$/ OP (X)` per match; re-quote a string operand.
                std::string operand = wasStr ? ("\"" + rhs + "\"") : rhs;
                repl = "{ $/ " + assignOp + " (" + operand + ") }";
            }
        } else if (bracket) { // s[..][..] / tr[..][..] : skip ws, expect a fresh bracket pair
            while (!eof() && ascii::isspace((unsigned char)peek())) advance();
            startLine = line_; // the replacement's own opener is what a runaway names
            if (atS(dS)) { for (size_t k = 0; k < dS.size(); k++) advance(); repl = readPart(false, !isTrans); }
        } else {
            repl = readPart(false, !isTrans, /*isRepl=*/true); // replacement (tr: raw, not brace-aware)
        }
        // …and the OVERLAP adverbs make no sense on a substitution: the second
        // of two overlapping matches covers text the first one has already
        // replaced, so there is nothing coherent to substitute. Rakudo refuses
        // it at compile time, and so does this (S05-substitution/subst.t).
        if (!isTrans) {
            static const std::pair<const char*, const char*> kBadSubst[] = {
                {":overlap ", "overlap"}, {":ov ", "ov"},
                {":exhaustive ", "exhaustive"}, {":ex ", "ex"}};
            for (auto& [pat, name] : kBadSubst)
                if (adverbs.find(pat) != std::string::npos)
                    throw ParseError(std::string("Adverb ") + name +
                                     " not allowed on substitution", line_,
                                     "X::Syntax::Regex::Adverb",
                                     {{"adverb", name}, {"construct", "substitution"}});
        }
        // tr: a range is `a..c`; Perl's `a-c` is refused, and so is a `..` with
        // nothing on its left (a hyphen at either end, or escaped, is literal)
        if (isTrans)
            for (const std::string* side : {&raw, &repl}) {
                const std::string& t = *side;
                for (size_t k = 0; k < t.size(); k++) {
                    if (t[k] == '\\') { k++; continue; }
                    if (k == 0 && t.compare(0, 2, "..") == 0)
                        throw ParseError("Range missing start character on the left", line_, "X::AdHoc", {});
                    if (t[k] == '-' && k > 0 && k + 1 < t.size() && t[k - 1] != '.' && t[k + 1] != '.' &&
                        t[k - 1] != '-' && t[k + 1] != '-' && t[k - 1] != ' ' && t[k + 1] != ' ')
                        throw ParseError("Unsupported use of - as character range; in Raku please use .. "
                                         "(or \\- if you mean a literal hyphen)", line_, "X::Obsolete",
                                         {{"old", "- as character range"},
                                          {"replacement", ".. (or \\- if you mean a literal hyphen)"}});
                }
            }
        rejectP5RegexMods();
        // tr/y: tag the pattern with a sentinel so the interpreter transliterates
        out = make(Tok::SubstLit, (isTrans ? std::string("\x01") : std::string()) + adverbs + raw);
        out.text2 = repl;
        out.flag = (w == "S" || w == "SS" || w == "TR"); // uppercase: non-mutating, returns the new string
        return true;
    }
    if (isRegex || true) {
        // a COMPILE-time adverb (`:i`, `:s`, `:r`, …) needs a value known at
        // compile time: `m:i(@*ARGS[0])/foo/` is X::Value::Dynamic
        static const char* kCompileTime[] = {"i", "ignorecase", "ii", "samecase", "m", "ignoremark", "mm",
                                             "samemark", "s", "sigspace", "ss", "samespace", "r", "ratchet"};
        for (const char* nm : kCompileTime) {
            std::string pat = std::string(":") + nm + "(";
            size_t at = adverbs.find(pat);
            if (at == std::string::npos) continue;
            size_t k = at + pat.size();
            int d = 1; bool dyn = false;
            for (; k < adverbs.size() && d > 0; k++) {
                char ch = adverbs[k];
                if (ch == '(') d++; else if (ch == ')') d--;
                else if (ch == '$' || ch == '@' || ch == '%' || ch == '&') dyn = true;
            }
            if (dyn)
                throw ParseError(std::string("Adverb ") + nm + " value must be known at compile time",
                                 line_, "X::Value::Dynamic", {{"what", std::string("Adverb ") + nm}});
        }
    }
    if (isRegex) {
        // matcher-only adverbs are illegal on an rx// literal (no match to drive)
        if (w == "rx" || w == "m") {
            // an adverb nobody defines is refused by name
            static const std::set<std::string> kKnown = {
                "i", "ignorecase", "ii", "samecase", "m", "ignoremark", "mm", "samemark",
                "s", "sigspace", "ss", "samespace", "r", "ratchet", "P5", "Perl5",
                "c", "continue", "p", "pos", "ov", "overlap", "ex", "exhaustive",
                "g", "global", "nth", "x", "a", "ignoreaccent", "aa", "sameaccent",
                "st", "nd", "rd", "th", "bytes", "codes", "chars", "graphs"};
            for (size_t k = 0; k < adverbs.size(); k++) {
                if (adverbs[k] != ':') continue;
                size_t e = k + 1;
                if (e < adverbs.size() && adverbs[e] == '!') e++;
                size_t ns = e;
                while (e < adverbs.size() && ascii::isdigit((unsigned char)adverbs[e])) e++;
                size_t nameStart = e;
                while (e < adverbs.size() && (ascii::isalnum((unsigned char)adverbs[e]) || adverbs[e] == '_' ||
                                              adverbs[e] == '-'))
                    e++;
                std::string name = adverbs.substr(nameStart, e - nameStart);
                // an rx// drives no match, so it takes only what shapes the
                // pattern — `:i`, `:s`, `:r`, `:m` and their long names (and
                // `:P5`, which Rakudo refuses there but this engine keeps);
                // `rx:x/a/`, `rx:2nd/a/` and `rx:samecase/a/` are refused
                if (w == "rx" && !name.empty() &&
                    !(name == "i" || name == "ignorecase" || name == "s" || name == "sigspace" || name == "r" ||
                      name == "ratchet" || name == "m" || name == "ignoremark" || name == "P5" || name == "Perl5"))
                    throw ParseError("Adverb " + name + " not allowed on rx", line_, "X::Syntax::Regex::Adverb",
                                     {{"adverb", name}, {"construct", w}});
                if (name.empty() || (nameStart > ns && (name == "st" || name == "nd" || name == "rd" ||
                                                        name == "th" || name == "x"))) continue;
                if (!kKnown.count(name))
                    throw ParseError("Adverb " + name + " not allowed on " + w, line_,
                                     "X::Syntax::Regex::Adverb",
                                     {{"adverb", name}, {"construct", w}});
            }
        }
        if (w == "rx") {
            static const std::pair<const char*, const char*> kBad[] = {
                {":g ", "g"}, {":global ", "global"}, {":nth(", "nth"}, {":x(", "x"}};
            for (auto& [pat, name] : kBad)
                if (adverbs.find(pat) != std::string::npos)
                    throw ParseError(std::string("Adverb ") + name +
                                     " not allowed on rx", line_,
                                     "X::Syntax::Regex::Adverb",
                                     {{"adverb", name}, {"construct", "rx"}});
        }
        rejectP5RegexMods();
        out = make(Tok::RegexLit, adverbs + raw);
        out.flag = (w == "rx"); // rx// is a Regex object, never an implicit $_ match
        // …and the explicit `m//` is the opposite: ALWAYS a match against $_, even
        // where a bare `/…/` would be the Regex object (`my $m = m/b/` is a Match)
        if (w == "m" || w == "mm" || w == "ms") out.ival = 1;
        return true;
    }
    bool interp = (w == "qq");
    // interpolation-feature adverbs (q:c / Q:s / qq:!s / q:s …) pick which
    // features interpolate: s=scalars a=arrays h=hashes f=&calls c={blocks}
    // b=backslashes. Encoded as a "\x02feats\x02" prefix for parseInterpString.
    {
        std::string feats = interp ? "sahfcb" : "";
        if (quoteFeatAdverbs(adverbs, feats)) {
            // `qq:c{a {1+1} b}` / `Q:c{…}`: the lone `{` delimiter still wins
            if (d == '{' && reps == 1 && feats.find('c') != std::string::npos)
                feats.erase(feats.find('c'), 1);
            if (feats.empty()) { out = make(Tok::StrLit, raw); return true; }
            out = make(Tok::StrInterp, "\x02" + feats + "\x02" + raw);
            return true;
        }
    }
    // `q…` has single-quote semantics: collapse \\ → \ and \<delimiter> → <delimiter>
    // (qq handles escapes at interpolation time; Q leaves everything literal).
    // (an escaped backslash before a q, `q[a\\qq[x]]`, is text, so with no
    // real `\q…` escape beside it the string is read for none later)
    bool qTextOnly = false;
    if (w == "q") {
        bool cookedQ = false, realQ = false;
        for (size_t k = 0; k + 1 < raw.size(); k++)
            if (raw[k] == '\\') {
                if (raw[k + 1] == '\\') { if (k + 2 < raw.size() && raw[k + 2] == 'q') cookedQ = true; k++; }
                else if (raw[k + 1] == 'q') realQ = true;
            }
        qTextOnly = cookedQ && !realQ;
        raw = qUnescape(raw, dS, closeS);
    }
    // `qq{…}` — with `{}` as the DELIMITER, a nested `{block}` is literal text
    // (only $/@/% still interpolate); so it is under `qq:c{…}` above. A doubled
    // `qq{{…}}` interpolates its single-brace blocks again.
    if (interp && d == '{' && reps == 1) { out = make(Tok::StrInterp, "\x02sahfb\x02" + raw); return true; }
    out = make(interp ? Tok::StrInterp : Tok::StrLit, raw);
    // a bare `Q…` is fully RAW: no embedded `\q…[…]` escape is read in it later
    if (w == "Q" && shortAdv.empty() && adverbs.find_first_not_of(' ') == std::string::npos) out.text2 = "Q";
    if (qTextOnly && !interp) out.text2 = "Q";
    // q:o/…/ and q:format/…/ (6.e) build a Format object, not a plain string.
    if (adverbs.find(":o ") != std::string::npos || adverbs.find(":format ") != std::string::npos)
        out.flag = true;
    return true;
}

bool Lexer::p5AssignAhead(size_t off) const {
    while (peek(off) == ' ' || peek(off) == '\t') off++;
    return peek(off) == '=' && peek(off + 1) != '=' && peek(off + 1) != '>' &&
           peek(off + 1) != '~';
}

Token Lexer::lexIdentOrVar() {
    char sig = peek();
    // Perl 5 variable forms are compile-time errors (X::Syntax::Perl5Var).
    // Punctuation vars only reject when directly assigned, so the legal
    // readings ($.foo, $?FILE, %!attr, my $;, anonymous $, contextualizers)
    // stay untouched. Inside a `< … >` word list everything is words.
    if (sig == '$' && angleWords_ == 0) {
        char c1 = peek(1);
        // `${۳}` — Perl 5's braced capture variable (any decimal digits)
        if (c1 == '{') {
            size_t q = pos_ + 2; long long val = 0; int nd = 0;
            while (q < src_.size()) {
                int l; uint32_t cp = cpAt(src_, q, l);
                int dv = ndDigitValue(cp);
                if (dv < 0) break;
                val = val * 10 + dv; nd++; q += l;
            }
            if (nd && q < src_.size() && src_[q] == '}') {
                std::string old = src_.substr(pos_, q + 1 - pos_);
                std::string repl = "$" + std::to_string(val > 0 ? val - 1 : 0);
                throw ParseError("Unsupported use of " + old + ". In Raku please use: " + repl + ".",
                                 line_, "X::Obsolete", {{"old", old}, {"replacement", repl}});
            }
        }
        if (c1 == '^' && ascii::isupper((unsigned char)peek(2)) &&
            !(ascii::isalnum((unsigned char)peek(3)) || peek(3) == '_'))
            throw ParseError("Unsupported use of $^" + std::string(1, peek(2)) +
                             " variable; in Raku please use a different construct",
                             line_, "X::Syntax::Perl5Var", {});
        if (c1 == '#' && (isIdentStart(peek(2)) || peek(2) == '$'))
            throw ParseError("Unsupported use of $# variable; in Raku please "
                             "use .end or .elems on the array",
                             line_, "X::Syntax::Perl5Var", {});
        // `$/ = "\n\n"` — assigning a literal newline string to $/ is the Perl 5
        // input-record-separator idiom ($/ itself stays a normal variable)
        if (c1 == '/') {
            size_t off = 2;
            while (peek(off) == ' ' || peek(off) == '\t') off++;
            if (peek(off) == '=' && peek(off + 1) != '=' && peek(off + 1) != '>') {
                off++;
                while (peek(off) == ' ' || peek(off) == '\t') off++;
                if (peek(off) == '"') {
                    size_t q = off + 1;
                    int esc = 0;
                    while (peek(q) == '\\' && (peek(q + 1) == 'n' || peek(q + 1) == 'r')) { q += 2; esc++; }
                    if (esc && peek(q) == '"')
                        throw ParseError("Unsupported use of $/ variable as input "
                                         "record separator; in Raku please use "
                                         "the filehandle's .nl-in attribute",
                                         line_, "X::Syntax::Perl5Var", {});
                }
            }
        }
        static const std::string p5punct = "\"$;&`',.\\|?@";
        // …except `$? = 7` OPENING a parameter, `sub f($? = 7)`: an anonymous
        // optional with a default, right after the `(` or `,` that starts it
        bool paramStart = false;
        if (c1 == '?') {
            size_t b = pos_;
            while (b > 0 && (src_[b - 1] == ' ' || src_[b - 1] == '\t')) b--;
            paramStart = b > 0 && (src_[b - 1] == '(' || src_[b - 1] == ',');
        }
        if (c1 && !paramStart && p5punct.find(c1) != std::string::npos && p5AssignAhead(2)) {
            std::string sugg = c1 == '\\'
                ? "; in Raku please use the .nl-out attribute on a filehandle"
                : "; in Raku please use a different construct";
            throw ParseError("Unsupported use of $" + std::string(1, c1) +
                             " variable" + sugg, line_, "X::Syntax::Perl5Var", {});
        }
    }
    else if ((sig == '@' || sig == '%') && angleWords_ == 0 &&
             (peek(1) == '-' || peek(1) == '+' || (sig == '%' && peek(1) == '!')) &&
             p5AssignAhead(2)) {
        throw ParseError("Unsupported use of " + std::string(1, sig) +
                         std::string(1, peek(1)) +
                         " variable; in Raku please use the named captures directly",
                         line_, "X::Syntax::Perl5Var", {});
    }
    if (sig == '$' || sig == '@' || sig == '%' || sig == '&') {
        std::string name;
        name += advance(); // sigil
        // contextualizer: $@foo $%h $$x $(...) @(...) %(...) and $[...] (itemized array)
        if (sig != '&' && (peek() == '$' || peek() == '@' || peek() == '%' || peek() == '(' ||
                           (sig == '$' && peek() == '['))) {
            return make(Tok::Op, name);
        }
        // optional twigil
        char tw = peek();
        // …before a name in any script: `$.ч`, `$!é`, `$*𝐯`, `$^ш`
        if ((tw == '*' || tw == '.' || tw == '!' || tw == '^' || tw == '?' ||
             tw == ':' || tw == '=' || tw == '~') &&
            (isIdentStart(peek(1)) || unicodeLetterAt(1))) {
            name += advance();
        }
        if (ascii::isdigit((unsigned char)peek())) {
            while (ascii::isdigit((unsigned char)peek())) name += advance();
        } else if ((unsigned char)peek() >= 0x80 && name.size() == 1 && name[0] == '$' &&
                   uniDigitValue(codepointHere()) >= 0) {
            // `$١` — a match variable numbered in any script's digits is `$1`
            while ((unsigned char)peek() >= 0x80 && uniDigitValue(codepointHere()) >= 0) {
                name += (char)('0' + uniDigitValue(codepointHere()));
                for (int n = utf8Len((unsigned char)peek()); n > 0 && !eof(); n--) advance();
            }
        } else if (isIdentStart(peek()) || unicodeLetterHere()) {
            const size_t nameStart = pos_;
            consumeIdentChars(name);
            // allow embedded - or ' between identifier chars
            while (rakuIdentJoins(peek(), peek(1))) {
                name += advance();
                consumeIdentChars(name);
            }
            // `$x₁` under Slang::Subscripts: the slang's `identifier` reaches the
            // variable name too (Rakudo: variable → desigilname → name → identifier)
            if (slangArmed() && slang_->identifier) slangExtendVarName(name, nameStart);
            // package-qualified variable: $Foo::Bar::baz
            while (peek() == ':' && peek(1) == ':' && (isIdentStart(peek(2)) || (unsigned char)peek(2) >= 0x80)) {
                name += advance(); name += advance();
                consumeIdentChars(name);
            }
            // `my $foo::` — a TRAILING `::` is part of the name, and names a
            // different variable from `$foo` (S02-names/symbolic-deref.t). Only
            // a scalar ending there: `%Foo::` is the stash, read elsewhere.
            if (sig == '$' && peek() == ':' && peek(1) == ':' &&
                (peek(2) == ';' || peek(2) == ' ' || peek(2) == '\t' || peek(2) == '\n' ||
                 peek(2) == ')' || peek(2) == ',' || peek(2) == '\0')) {
                name += advance(); name += advance();
            }
            // `$a::::b` — an empty package segment is a null name component
            if (peek() == ':' && peek(1) == ':' && peek(2) == ':' && peek(3) == ':')
                throw ParseError("Name component may not be null", line_,
                                 "X::Syntax::Name::Null", {});
        } else if (peek() == '/' || peek() == '!' || peek() == '~') {
            name += advance(); // special vars $/ $! $~
        } else if ((unsigned char)peek() == 0xC2 && (unsigned char)peek(1) == 0xA2) {
            name += advance(); name += advance(); // `$\xC2\xA2` — the match CURSOR
        }
        // operator-name suffix: &infix:<cmp>  &prefix:<->  &infix:«+»  &infix:<<∈>>
        if (peek() == ':' && peek(1) == '<' && peek(2) == '<') {
            name += advance(); name += advance(); name += advance(); // :<<
            while (!eof() && !(peek() == '>' && peek(1) == '>')) name += advance();
            if (peek() == '>') { name += advance(); name += advance(); }
        }
        else if (peek() == ':' && peek(1) == '<') {
            name += advance(); name += advance(); // :<
            // (`&infix:<(\<&)>` names `(<&)`: see readOpNameInAngles for the escapes)
            while (!eof() && peek() != '>') {
                if (peek() == '\\' && (peek(1) == '<' || peek(1) == '>' || peek(1) == '\\')) advance();
                name += advance();
            }
            if (peek() == '>') name += advance();
        }
        // `&infix:«<=>»` — the guillemet spelling of the same name. Its content is
        // the operator verbatim, so it normalises to the `:<…>` form the rest of
        // the compiler looks up (`&infix:«<=>»` and `&[<=>]` are one symbol).
        else if (peek() == ':' && (unsigned char)peek(1) == 0xC2 && (unsigned char)peek(2) == 0xAB) {
            advance(); advance(); advance(); // : «
            std::string op;
            while (!eof() && !((unsigned char)peek() == 0xC2 && (unsigned char)peek(1) == 0xBB))
                op += advance();
            if (!eof()) { advance(); advance(); } // »
            name += ":<" + op + ">";
        }
        // `&infix:[EXPR]` — the operator named by an expression; the parser
        // builds the lookup (see computedOpName)
        else if (peek() == ':' && peek(1) == '[' && name.size() > 1 && name[0] == '&') {
            name += advance(); // :
            int d = 0;
            while (!eof()) {
                char c = peek();
                if (c == '[') d++;
                else if (c == ']' && --d == 0) { name += advance(); break; }
                name += advance();
            }
        }
        // `&term:<•>` is the code variable a bare `•` calls: its name is `&•`
        if (name.compare(0, 7, "&term:<") == 0 && name.size() > 8 && name.back() == '>')
            name = "&" + name.substr(7, name.size() - 8);
        return make(Tok::Var, name);
    }
    // version literal: v0.48  v6  v1.2.3+  v6.*  — parts are digits or '*'
    // separated by '.', optional trailing '+'; `.WHAT` etc. stays a method call
    // …unless it is a sigilless NAME: `my \v1 = 42` declares one, and after
    // that `v1` is the term (rakudo#3919)
    bool sigillessV = false;
    if (peek() == 'v' && ascii::isdigit((unsigned char)peek(1))) {
        size_t q = pos_ + 1;
        while (q < src_.size() && (ascii::isalnum((unsigned char)src_[q]) || src_[q] == '_')) q++;
        const std::string word = src_.substr(pos_, q - pos_);
        size_t b = pos_;
        while (b > 0 && (src_[b - 1] == ' ' || src_[b - 1] == '\t')) b--;
        bool allDigits = true;
        for (size_t k = 1; k < word.size(); k++) if (!ascii::isdigit((unsigned char)word[k])) allDigits = false;
        sigillessV = allDigits && (q >= src_.size() || src_[q] != '.') &&
                     ((b > 0 && src_[b - 1] == '\\') || isTermName(word));
    }
    if (peek() == 'v' && ascii::isdigit((unsigned char)peek(1)) && !sigillessV) {
        std::string ver;
        advance(); // v (not stored)
        for (;;) {
            while (ascii::isdigit((unsigned char)peek()) || peek() == '*' ||
                   ascii::isalpha((unsigned char)peek()) || peek() == '_') ver += advance();
            // a dotted part continues the version if it's digits, '*' or any
            // word, as Rakudo reads it: `v6.e.PREVIEW`, `v1.2._.01`, and so
            // `v1.2.WHAT` is the version v1.2.WHAT there too (method calls on a
            // version literal need parentheses)
            if (peek() == '.' && (ascii::isdigit((unsigned char)peek(1)) || peek(1) == '*' ||
                                  ascii::isalpha((unsigned char)peek(1)) || peek(1) == '_'))
                ver += advance();
            else break;
        }
        if (peek() == '+') ver += advance();
        // …and a trailing `-` (`v1.2.3-`), when nothing a subtraction would
        // take follows it
        else if (peek() == '-') {
            // what comes after the `-` (spaces skipped) must not be an operand
            size_t k = 1;
            while (peek(k) == ' ' || peek(k) == '\t') k++;
            char n = peek(k);
            bool operand = ascii::isdigit((unsigned char)n) || n == '$' || n == '(' || n == '@' ||
                           n == '%' || n == '-' || n == '_' || n == '"' || n == '\'' ||
                           (k == 1 && ascii::isalpha((unsigned char)n));
            if (!operand) ver += advance();
        }
        // `v1(...)` is a CALL of a routine named v1, not a version literal — a
        // version is never invoked, and lexing it as one made `sub v1 {…}; v1()`
        // die with "Cannot invoke non-Callable value of type Version".
        bool plain = ver.find('.') == std::string::npos &&
                     ver.find('*') == std::string::npos && ver.find('+') == std::string::npos;
        if (peek() == '(' && plain) return make(Tok::Ident, "v" + ver);
        // `v1 => 1` is a PAIR whose key is the identifier, not a version: the
        // fat arrow auto-quotes the bareword to its left, and `%h<v1>` has to
        // find it. Rakudo lexes it that way too.
        if (plain) {
            size_t k = 0;
            while (peek(k) == ' ' || peek(k) == '\t') k++;
            if (peek(k) == '=' && peek(k + 1) == '>') return make(Tok::Ident, "v" + ver);
        }
        return make(Tok::VersionLit, ver);
    }
    // bareword identifier (may start with a Unicode letter, e.g. π, αβγ)
    std::string name;
    if (unicodeLetterHere()) { int n = utf8Len((unsigned char)peek()); for (int i=0;i<n && !eof();i++) name += advance(); }
    else name += advance();
    consumeIdentChars(name);
    while (rakuIdentJoins(peek(), peek(1))) {
        name += advance();
        consumeIdentChars(name);
    }
    // allow :: package separators
    while (peek() == ':' && peek(1) == ':') {
        name += advance(); name += advance();
        consumeIdentChars(name);
    }
    // A flip-flop's trailing `^` belongs to the OPERATOR: `ff^` / `fff^` (and the
    // `^ff^` form, whose leading caret is glued on in lexOperator). Without this
    // they lex as three tokens and the `^` reads as a prefix on the right operand.
    if ((name == "ff" || name == "fff") && peek() == '^') {
        name += advance();
        return make(Tok::Ident, name);
    }
    // `infix:['+']` — an operator name computed from an expression; it lexes
    // as the code variable `&infix:[…]`, which the parser turns into the lookup
    auto notDeclared = [&] {   // …but a DECLARATION names the operator: `multi sub infix:["plus"]`
        size_t b = pos_ - name.size();
        while (b > 0 && (src_[b - 1] == ' ' || src_[b - 1] == '\t')) b--;
        size_t e = b;
        while (b > 0 && ascii::isalpha((unsigned char)src_[b - 1])) b--;
        const std::string w = src_.substr(b, e - b);
        return w != "sub" && w != "multi" && w != "proto" && w != "only" &&
               w != "method" && w != "submethod" && w != "my" && w != "our";
    };
    if ((name == "infix" || name == "prefix" || name == "postfix" || name == "circumfix" ||
         name == "postcircumfix") && peek() == ':' && peek(1) == '[' && notDeclared()) {
        name = "&" + name + advance();   // :
        int d = 0;
        while (!eof()) {
            char c = peek();
            if (c == '[') d++;
            else if (c == ']' && --d == 0) { name += advance(); break; }
            name += advance();
        }
        return make(Tok::Var, name);
    }
    // `infix:«<=»(1, 2)`, `infix:<<∈>>(…)`: the guillemet and double-angle spellings
    // of an operator's name, called, are its `:<…>` name, as `&infix:«<=»` is
    if ((name == "infix" || name == "prefix" || name == "postfix") && peek() == ':' && notDeclared()) {
        const bool guil = (unsigned char)peek(1) == 0xC2 && (unsigned char)peek(2) == 0xAB;
        const std::string closer = guil ? "\xC2\xBB" : ">>";
        const size_t from = pos_ + 3, to = guil || src_.compare(pos_ + 1, 2, "<<") == 0 ? src_.find(closer, from)
                                                                                          : std::string::npos;
        if (to != std::string::npos && to > from &&
            src_.find_first_of(" \t\n", from) >= to && (to + 2 >= src_.size() || src_[to + 2] == '(')) {
            name += ":<" + src_.substr(from, to - from) + ">";
            while (pos_ < to + 2) advance();
            return make(Tok::Ident, name);
        }
    }
    // word-operator compound assignment: `div= mod= gcd= lcm=` (one Op token, tight `=`)
    if ((name == "div" || name == "mod" || name == "gcd" || name == "lcm") &&
        peek() == '=' && peek(1) != '=' && peek(1) != ':') {
        name += advance();
        return make(Tok::Op, name);
    }
    return make(Tok::Ident, name);
}

bool Lexer::tryRuleDecl(std::vector<Token>& out, bool spaced) {
    // method-call position (.token) is not a rule declaration
    if (!out.empty() && out.back().kind == Tok::Op && out.back().text == ".") return false;
    // …and neither is a PRIVATE method's name: `method !regex()` / `self!rule`
    if (!out.empty() && out.back().kind == Tok::Op && out.back().text == "!") return false;
    // Nor is it one after a routine declarator: in `sub rule($n) {…}` the word is
    // the routine's NAME. Reading it as a rule declaration swallowed the signature
    // and body, and every routine declared after it went missing.
    if (!out.empty() && out.back().kind == Tok::Ident &&
        (out.back().text == "sub" || out.back().text == "method" ||
         out.back().text == "submethod")) return false;
    // …nor a sigilless parameter's: `-> \labels, \token { … }` (rakudo#5027)
    if (!out.empty() && out.back().kind == Tok::Op && out.back().text == "\\") return false;
    // …nor a colon pair's key: `f :token{ … }` passes a block named `token`
    if (!spaced && !out.empty() && out.back().kind == Tok::Op && out.back().text == ":") return false;
    const Mark save = mark();
    std::string kw;
    while (!eof() && ascii::isalpha((unsigned char)peek())) kw += advance();
    // (the keyword is a WHOLE word: `token_ {`, `rules {` and `regex-x {` name something else)
    if ((kw != "token" && kw != "rule" && kw != "regex") || isIdentCont(peek()) || rakuIdentJoins(peek(), peek(1))) { rewind(save); return false; }
    while (!eof() && (peek() == ' ' || peek() == '\t')) advance();
    // optional rule name (ident, may include - ' :sym<...>)
    std::string name;
    if (isIdentStart(peek()) || unicodeLetterHere()) {
        // the Unicode-aware identifier rules: `token número { … }`
        if (unicodeLetterHere()) { for (int n = utf8Len((unsigned char)peek()); n > 0 && !eof(); n--) name += advance(); }
        else name += advance();
        consumeIdentChars(name);
        while (rakuIdentJoins(peek(), peek(1))) { name += advance(); consumeIdentChars(name); }
        // protoregex multi variant: `:sym<dec>`, `:<null>`, or `:foo('x')`
        while (peek() == ':' && (peek(1) == '<' || isIdentStart(peek(1)))) {
            name += advance(); // ':'
            // the adverb key takes embedded - and ' like any identifier:
            // `token match:character-class` stopped at "character", leaving
            // `-class` in the stream and the body un-lexed as a regex — which is
            // why IO::Glob (and so Config) failed lines later with "expected ]"
            while (isIdentCont(peek()) || rakuIdentJoins(peek(), peek(1)))
                name += advance(); // adverb key (e.g. sym, character-class)
            char open = peek();
            if (open == '<' || open == '(') {
                char close = open == '<' ? '>' : ')';
                int ad = 0;
                do { char ch = peek(); if (ch == open) ad++; else if (ch == close) ad--; name += advance(); } while (!eof() && ad > 0);
            } else if ((unsigned char)peek() == 0xC2 && (unsigned char)peek(1) == 0xAB) {
                // guillemet «…» delimiter (e.g. `token a:sym«=>» { … }`): read to the matching »
                name += advance(); name += advance(); // «
                while (!eof() && !((unsigned char)peek() == 0xC2 && (unsigned char)peek(1) == 0xBB)) name += advance();
                if (!eof()) { name += advance(); name += advance(); } // »
            }
        }
    }
    while (!eof() && (peek() == ' ' || peek() == '\t' || peek() == '\n')) advance();
    // optional signature: `token NAME(Str $indent) { … }` — capture the balanced
    // parameter list onto the name (parseClass parses out the param var names) so
    // parameterised subrule calls `<NAME($x)>` can bind arguments.
    if (peek() == '(') {
        int pd = 0;
        do { char ch = peek(); if (ch == '(') pd++; else if (ch == ')') pd--; name += advance(); } while (!eof() && pd > 0);
        while (!eof() && (peek() == ' ' || peek() == '\t' || peek() == '\n')) advance();
    }
    // TRAITS between the name and the body — `my token stamp is export {…}`,
    // `token t is pure {…}`. Without stepping over them the lexer bailed here,
    // the body was never captured as a RegexLit, and the parser's fallback
    // registered the name with an EMPTY pattern: every `<stamp>` then matched
    // the empty string and said True, inside the declaring module as much as in
    // an importer. Apache::LogFormat's test library exports `<timefmt>` so, and
    // asserted a whole log line against a pattern that matched nothing.
    while (peek() == 'i' && peek(1) == 's' && (peek(2) == ' ' || peek(2) == '\t')) {
        const Mark before = mark();
        advance(); advance();                                    // is
        while (!eof() && (peek() == ' ' || peek() == '\t')) advance();
        if (!isIdentStart(peek())) { rewind(before); break; }
        while (isIdentCont(peek()) || rakuIdentJoins(peek(), peek(1))) advance();
        if (peek() == '(' || peek() == '<') {                     // is export(:TAG) / is foo<a b>
            char open = peek(), close = open == '(' ? ')' : '>';
            int ad = 0;
            do { char ch = peek(); if (ch == open) ad++; else if (ch == close) ad--; advance(); }
            while (!eof() && ad > 0);
        }
        while (!eof() && (peek() == ' ' || peek() == '\t' || peek() == '\n')) advance();
    }
    if (peek() != '{') { rewind(save); return false; }
    advance(); // {
    // Read the `{ … }`-delimited regex body with the same quote/block/char-class
    // awareness as the rx{…}/m{…} reader (see readPart): a `}` inside a string
    // ('}'), an embedded code block ({…}), or a char class/group ([…]) must not
    // be counted as the closing delimiter.
    std::string body;
    int depth = 1;   // delimiter nesting (only the outer { } pair)
    char q = 0;      // active quote char inside the regex
    int bd = 0;      // embedded { } code-block nesting
    int sd = 0;      // [ ] group / <[…]> char-class nesting (shields the delimiter)
    bool inClass = false; // …and inside a class the brackets are MEMBERS, not nesting
    while (!eof()) {
        char ch = peek();
        if (ch == '\\') { body += advance(); if (!eof()) body += advance(); continue; }
        if (bd > 0) { // inside an embedded { } code block — it is Raku, so a brace
            // in a string ('}' / "}") is NOT a block delimiter; track quotes too
            if (q) { if (ch == q) q = 0; body += advance(); continue; }
            if (skipCodeCharClass(body)) continue;
            if ((ch == '\'' && !codeNameApostrophe(body, peek(1))) || ch == '"') { q = ch; body += advance(); continue; }
            // …and a `#` comment runs to the end of the line, braces and all:
            // Template::Mustache's `<?{ # XXX … }>` assertion carries a `}`
            // in its commentary, which closed the block one line early.
            if (ch == '#') { while (!eof() && peek() != '\n') body += advance(); continue; }
            if (ch == '{') bd++; else if (ch == '}') bd--;
            body += advance(); continue;
        }
        if (q) {
            // `{ … }` in a "…" atom is code, whose strings may hold a `"`
            if (q == '"' && ch == '{') { body += advance(); copyCodeBlock(body); continue; }
            if (ch == q) q = 0;
            body += advance(); continue;
        }
        // `< word list >` (space after `<` = the enumerated-alternation form):
        // every char inside is a literal WORD member — a quote/brace/bracket
        // must not engage the scanners (HTTP::MediaType's tchar list holds
        // ' ` # { characters as words)
        if (sd == 0 && ch == '<' && (peek(1) == ' ' || peek(1) == '\t')) {
            int ad = 0;
            // …an ESCAPED bracket is a member too: `< # ^ / \< $ >` (Template::
            // Mustache's section sigils) counted its `\<` as nesting and read
            // to the end of the file for the matching `>`
            do {
                char c2 = peek();
                if (c2 == '\\') { body += advance(); if (!eof()) body += advance(); continue; }
                if (c2 == '<') ad++; else if (c2 == '>') ad--;
                body += advance();
            }
            while (!eof() && ad > 0);
            continue;
        }
        // quotes open only outside a CHAR CLASS — there a quote character is
        // a MEMBER (<-["]> = "anything but a double quote"), not a string
        // opener. Inside a plain GROUP they quote as usual, and must: the `]`
        // in `[ ']'+ ]` (Form's numeric fields) is a literal bracket, and
        // reading it as the group's closer left a stray quote that ate the
        // statements after the regex without a word of complaint.
        if ((ch == '\'' || ch == '"') && !inClass && !(ch == '\'' && rxNameApostrophe(body, peek(1)))) { q = ch; body += advance(); continue; }
        // a `#` comment at regex level runs to the end of the line, braces and all
        if (ch == '#' && !inClass) { skipRegexComment(body); continue; }
        // Inside a CHARACTER CLASS a `[` is a literal member, not a nested group:
        // `token pattern-character { <-[^$\\.*+?()[\]{}|]> }` (ECMA262Regex) left
        // the class open forever, so the scan ate the rest of the file and the
        // error surfaced 400 lines later at the final `}`. A class opens `<[`,
        // `<-[` or `<+[` (also `+[`/`-[` in a set expression) and cannot nest.
        if (ch == '[') {
            if (inClass) { body += advance(); continue; }        // a member
            // The two characters before the `[`, blanks skipped on BOTH sides of
            // the set operator: `<+[\S] -[#]>`, `<+alnum - [#]>` and `<+[a]-[b]>`
            // are all one class.
            auto backNonBlank = [&](size_t from, size_t& at) -> char {
                size_t k = from;
                while (k > 0 && (body[k - 1] == ' ' || body[k - 1] == '\t')) k--;
                at = k;
                return k > 0 ? body[k - 1] : '\0';
            };
            size_t at1 = 0, at2 = 0;
            char prev = backNonBlank(body.size(), at1);
            // Reading ` -[` as a plain group left a `#` inside it unshielded, so
            // it opened a comment that ate the token's closing brace and the
            // error surfaced at end of file. Net::HTTP::URL's path and query
            // tokens are written that way, which is as far as Net::HTTP,
            // LendingClub and WebService::Slack::Webhook all got.
            char prev2 = at1 > 0 ? backNonBlank(at1 - 1, at2) : '\0';
            // …and a set operator may continue a NAMED member as readily as a
            // bracketed one: `<+alnum -[#]>` ends its first member in a letter.
            bool afterMember = prev2 == '<' || prev2 == ']' ||
                               ascii::isalnum((unsigned char)prev2) || prev2 == '_';
            // A class opens as `<[`, `<-[`, `<+[`, the zero-width `<?[` / `<![`
            // (Docker::File's `<?[[]>`), or a set-op continuation `]+[` / `]-[`.
            // The char alone cannot decide: in `a?[b]` the `?` is a quantifier
            // and the `[` a plain group.
            if (prev == '<' ||
                ((prev == '-' || prev == '+') && afterMember) ||
                ((prev == '?' || prev == '!') && prev2 == '<'))
                inClass = true;
            sd++; body += advance(); continue;
        }
        if (ch == ']' && sd > 0) { sd--; if (inClass) inClass = false; body += advance(); continue; }
        // Braces are the delimiter / code blocks only outside a char class or
        // group ([ … ]), where <[{}]> and similar hold literal brace characters.
        if (sd == 0 && ch == '{') { bd++; body += advance(); continue; }
        if (sd == 0 && ch == '}') { depth--; if (depth == 0) { advance(); break; } body += advance(); continue; }
        body += advance();
    }
    Token kt = make(Tok::Ident, kw); kt.spaceBefore = spaced; out.push_back(kt);
    Token nt = make(Tok::Ident, name); nt.spaceBefore = true; out.push_back(nt);
    Token bt = make(Tok::RegexLit, body); bt.spaceBefore = true; out.push_back(bt);
    return true;
}

// A quote form (m// s/// q// ...) is NOT a quote when the previous token is a
// method/sub call dot or a declarator keyword — there the word is a name.
// Is the token stream sitting inside a declaration's header — after the
// declarator that opens it and before the `{` (or `;`) that ends it? Used to
// tell the `is` TRAIT from Test's `is` sub, which are spelled the same and take
// opposite things next. A header is short by construction, so the walk back is
// bounded rather than running to the top of the file.
static const std::set<std::string> declarator = {
    "class", "role", "grammar", "module", "package", "subset", "enum",
    "sub", "method", "submethod", "multi", "proto", "macro",
    "token", "rule", "regex", "my", "our", "has", "state", "anon", "constant",
};
static bool inDeclHeader(const std::vector<Token>& out) {
    size_t lim = out.size() > 48 ? out.size() - 48 : 0;
    for (size_t i = out.size(); i-- > lim;) {
        const Token& t = out[i];
        // a statement boundary means the declarator (if any) was a previous
        // statement's: `sub f is export { }; is q{a}, 'a';` must keep its quote
        if (t.kind == Tok::Semicolon || t.kind == Tok::LBrace || t.kind == Tok::RBrace)
            return false;
        if (t.kind == Tok::Ident && declarator.count(t.text)) return true;
    }
    return false;
}

static bool quoteBlockedHere(const std::vector<Token>& out, bool spaced, bool tightOpen = false) {
    if (out.empty()) return false;
    const Token& pv = out.back();
    if (pv.kind == Tok::Op && (pv.text == "." || pv.text == ".&" || pv.text == "->")) return true;
    // …and a PRIVATE method's name: `method !q { … }` declares `!q`, no `q{…}` quote
    if (pv.kind == Tok::Op && pv.text == "!" && !spaced && out.size() >= 2 && out[out.size() - 2].kind == Tok::Ident &&
        (out[out.size() - 2].text == "method" || out[out.size() - 2].text == "submethod")) return true;
    // …and after the dispatch-modifier forms `.*` `.+` `.?` `.^` `.=`, whose
    // name is a METHOD too: `$obj.*m;` must not open an `m;…;` match
    if (pv.kind == Tok::Op && !spaced && out.size() >= 2 &&
        (pv.text == "*" || pv.text == "+" || pv.text == "?" || pv.text == "^" || pv.text == "=")) {
        const Token& dot = out[out.size() - 2];
        if (dot.kind == Tok::Op && dot.text == "." && !pv.spaceBefore) return true;
    }
    // A name TIGHT after ':' is an adverb pair — `:y(2)` is y => 2, never a `y///`
    // transliteration; `:q<x>` is q => 'x'. (A spaced `$fh.say: q/hi/` stays a quote.)
    if (pv.kind == Tok::Op && pv.text == ":" && !spaced) return true;
    // …and so is one tight after the digits of `:4m`, which is m => 4: with a
    // comma next, `make-time(:4m, :5s)` opened an `m,…,` match (the tests of
    // Timezones::ZoneInfo write their times that way)
    if (pv.kind == Tok::IntLit && !spaced && !pv.spaceBefore && out.size() >= 2 &&
        out[out.size() - 2].kind == Tok::Op && out[out.size() - 2].text == ":")
        return true;
    // A name TIGHT after `|` or `\` is a capture/sigilless PARAMETER name —
    // `-> \s, |q { … }` (Log::Async wraps a method with exactly this); the `q`
    // must not open a q{…} quote that swallows the block.
    // …but only where `|` is a PREFIX: after a term it is the junction infix,
    // and `q/a/|q/b/` is two quotes (integration/advent2014-day13.t)
    // …and a quote word with its bracket TIGHT after it is the quote, which no
    // parameter name is followed by: `(|qw[a b], |qqww[c])` slips two lists
    if (pv.kind == Tok::Op && (pv.text == "|" || pv.text == "\\") && !spaced && !tightOpen) {
        if (pv.text == "|" && out.size() >= 2) {
            Tok k = out[out.size() - 2].kind;
            if (k == Tok::StrLit || k == Tok::StrInterp || k == Tok::IntLit || k == Tok::NumLit ||
                k == Tok::RParen || k == Tok::RBracket || k == Tok::QwList || k == Tok::RegexLit)
                return false;
        }
        return true;
    }
    if (pv.kind == Tok::Ident) {
        static const std::set<std::string> decl = {
            "method", "submethod", "sub", "multi", "proto", "token", "rule",
            "regex", "macro", "my", "our", "has", "anon", "state", "class", "role",
            "grammar", // `grammar Q { … }` — Q is a name here, not the Q{…} quote op
            // …and the rest of the declarators that NAME a thing, for the same
            // reason: `module Q { … }` and `package Q { … }` lost the block to a
            // Q{…} quote, and `enum Q <a b c>` lost the value list to a Q<…> one.
            "module", "package", "subset", "enum", "constant",
        };
        if (decl.count(pv.text)) return true;
        // A TYPE follows these, never a quote. `class R does Q { … }` and
        // `sub f() returns Q { … }` both read `Q {` as a quote and swallowed the
        // block — the class silently lost its role, the sub its body.
        if (pv.text == "does" || pv.text == "returns") return true;
        // `is` is two different words: the trait, which is followed by a type or
        // a trait name, and Test's `is $got, $expected`, which is followed by a
        // term — and `is q{abc}, 'abc'` is a real thing in a test file. Only the
        // trait appears inside a declaration's HEADER, so that is the question to
        // ask; `class R is Q { … }` had been losing its parent to a Q{…} quote.
        if (pv.text == "is") return inDeclHeader(out);
    }
    return false;
}

// Identifiers after which a TERM follows — keywords and the listops that take
// matchers or lists — so a `/` starts a regex and a `<` a word list. ONE set:
// regexContext and angleTermContext each kept their own, and `any <# x>`
// treated the `#` as a comment while `any /x/` was a regex.
static const std::set<std::string> kTermAfterIdent = {
    "if", "unless", "while", "until", "when", "given", "return", "and", "or",
    // `with`/`without`/`orwith` test a term exactly as `if` does — and PDF::Class
    // reads its roman-numeral table with `with %%Roman-Numerals{$r0}`, where the
    // `%%` is the hash contextualizer and not divisibility.
    "with", "without", "orwith",
    "not", "so", "say", "print", "put", "note", "grep", "map", "first",
    "gather", "take", "ok", "nok", "is", "isnt", "like", "unlike", "split",
    "comb", "join", "for", "elsif", "where", "die", "warn", "dd",
    // a grammar action makes a matcher: `token term:sym<*> { <sym>
    // { make /<-[\/]>*?/ } }` (Path::Finder's glob parser). Dividing
    // what `make` returns is not a thing, so this cannot cost a division.
    "make",
    // a value-answering phaser takes a term: `BEGIN / ^ \w+ $ /`
    "BEGIN", "CHECK", "INIT", "ENTER",
    // junction constructors take matchers: `.grep(none /a/)`
    "any", "all", "one", "none",
    // the set-family constructors take a word list: `set <m l c v y h re>`
    // (PDF::Content::Ops' operator categories). Without them the `<` lexed as
    // a comparison and the parser had to rebuild the list out of operator
    // tokens — which works until a word is `#`, `'` or `"`, and then the quote
    // it was never meant to open ran to the end of the file.
    "set", "bag", "mix",
    // both sides of a flip-flop are usually regexes:
    // `if /^Start/ ff /^End/` (Font::AFM). All eight spellings, since
    // the `^` marks lex as part of the operator token.
    "ff", "fff", "ff^", "fff^", "^ff", "^fff", "^ff^", "^fff^",
};

// Names this file declares as TERMS: `constant NAME`, `my \name`, and a
// sigilless PARAMETER `(\name)`. Two readings turn on knowing them — a `/`
// after one divides rather than opening a regex, and a quote keyword that is
// also such a name (`\m`) is the name. Incremental: `termScan_` remembers how
// far `out` has been walked, so this is one pass over the token stream however
// often it is asked.
void Lexer::refreshTermNames(const std::vector<Token>& out) {
    while (termScan_ < out.size()) {
        const Token& d = out[termScan_];
        if (d.kind == Tok::LBrace) { termDepth_++; termScan_++; continue; }
        if (d.kind == Tok::RBrace) {
            if (termDepth_ > 0) termDepth_--;
            while (!termNames_.empty() && termNames_.back().first > termDepth_) {
                auto it = termNameCount_.find(termNames_.back().second);
                if (--it->second == 0) termNameCount_.erase(it);
                termNames_.pop_back();
            }
            termScan_++;
            continue;
        }
        if (d.kind == Tok::LParen) { termParen_++; termScan_++; continue; }
        if (d.kind == Tok::RParen) { if (termParen_ > 0) termParen_--; termScan_++; continue; }
        if (termScan_ + 1 >= out.size()) break; // the name may not be lexed yet
        const Token& nm = out[termScan_ + 1];
        // …and a CAPTURE parameter `|name`, which is sigilless too:
        // `-> \s, |q { $cap = q; … }` (where `q;` must not open a quote).
        // Only where a parameter can stand, so `$a |b` stays a junction.
        const Token* pv = termScan_ > 0 ? &out[termScan_ - 1] : nullptr;
        const bool capture = d.kind == Tok::Op && d.text == "|" && pv &&
            (pv->kind == Tok::LParen || pv->kind == Tok::Comma ||
             (pv->kind == Tok::Op && (pv->text == "->" || pv->text == "<->")));
        // (…and a TYPE declared by that name, `my subset Q of Int`, after
        // which `Q.^name` is the type: Rakudo reads the name, not a quote)
        const std::string& dw = d.text;
        const bool typeDecl = dw == "class" || dw == "role" || dw == "subset" || dw == "enum" ||
                              dw == "grammar" || dw == "module" || dw == "package";
        if (nm.kind == Tok::Ident &&
            ((d.kind == Tok::Ident && (dw == "constant" || typeDecl)) ||
             (d.kind == Tok::Op && d.text == "\\") || capture)) {
            // A `\name` inside PARENS is a signature parameter: it belongs to the
            // block about to open, not to the scope the signature sits in. Recorded
            // one level down, it goes out of scope with that block — which is the
            // whole point: PDF::Content::Ops takes `\m` as a CMYK component in one
            // method and writes `m/^Device…/` as a match two hundred lines later.
            termNames_.push_back({termDepth_ + (termParen_ > 0 ? 1 : 0), nm.text});
            termNameCount_[nm.text]++;
        }
        termScan_++;
    }
}

bool Lexer::isTermName(const std::string& n) const {
    return termNameCount_.count(n) != 0;
}

// Is `t` one declared postfix or several in a row? The lexer reads `!!` whole
// where the parser splits it back into two `!` (splitPostfixRun).
bool Lexer::postfixRun(const std::string& t) const {
    if (t.empty()) return false;
    for (const std::string& pf : userPostfixOps_)
        if (!pf.empty() && t.compare(0, pf.size(), pf) == 0 &&
            (pf.size() == t.size() || postfixRun(t.substr(pf.size()))))
            return true;
    return false;
}

// Words that are a term by themselves, and what stands before a method's name
static const std::set<std::string> termWords = {
    "True", "False", "Nil", "Inf", "NaN", "self", "now", "time", "rand",
    "pi", "e", "tau", "\xCF\x80", "\xCF\x84"};
static const std::set<std::string> methodDot = {".", ".^", ".?", ".&", ".=", "!", ".*", ".+"};
bool isWordInfixName(std::string_view n);   // InterpreterCalls.cpp: the word infixes' one list

// `%h<<k>>` comes as one token behind its container, spelled as a hyper of `k`
static bool angleKeyToken(const std::vector<Token>& out, size_t i) {
    const std::string& t = out[i].text;
    return i > 0 && out[i].kind == Tok::Op && !out[i].spaceBefore && t.size() > 4 && t.compare(0, 2, "<<") == 0 &&
           t.compare(t.size() - 2, 2, ">>") == 0 && (ascii::isalnum((unsigned char)t[2]) || t[2] == '_') &&
           (out[i - 1].kind == Tok::Var || out[i - 1].kind == Tok::RBracket || out[i - 1].kind == Tok::RBrace || angleKeyToken(out, i - 1));
}

bool Lexer::regexContext(const std::vector<Token>& out) {
    if (out.empty()) return true;
    const Token& pv = out.back();
    // a declared postfix tight behind a term ends that term: `9! / 8 / 7` and
    // `50pct / 5` divide. Postfixes chain (`3!! / 2` with only `!` declared).
    if ((pv.kind == Tok::Op || pv.kind == Tok::Ident) && !userPostfixOps_.empty() && postfixRun(pv.text)) {
        for (size_t i = out.size() - 1; i > 0; i--) {
            const Token& t = out[i];
            const Token& b = out[i - 1];
            if (b.off + t.text.size() != t.off) break;   // not tight: a prefix
            if (b.kind == Tok::Op) {
                if (b.text == "++" || b.text == "--" || postfixRun(b.text)) continue;
                break;
            }
            if (b.kind == Tok::IntLit || b.kind == Tok::NumLit || b.kind == Tok::StrLit ||
                b.kind == Tok::StrInterp || b.kind == Tok::Var || b.kind == Tok::Ident ||
                b.kind == Tok::RParen || b.kind == Tok::RBracket || b.kind == Tok::RBrace ||
                b.kind == Tok::QwList)
                return false;
            break;
        }
    }
    switch (pv.kind) {
        case Tok::Op:
            // postfix ++/-- and subscript/comparison closers => division follows, not a regex.
            // «…» is a quote-word list like <…>, so a `/` right after « is a word char.
            return pv.text != "++" && pv.text != "--" &&
                   pv.text != ">" && pv.text != "<" && pv.text != ">>" && pv.text != "<<" &&
                   pv.text != ">=" && pv.text != "<=" &&
                   pv.text != "*" && // Whatever term: `* / 2` is a WhateverCode DIVISION
                   pv.text != "\xE2\x88\x9E" && // ∞ is a TERM lexed as an Op: `∞ / ∞` is DIVISION
                   pv.text != "\xC2\xAB" && pv.text != "\xC2\xBB" && // « »
                   !angleKeyToken(out, out.size() - 1);
        case Tok::LParen: case Tok::LBrace: case Tok::LBracket:
        case Tok::Comma: case Tok::Semicolon: case Tok::FatArrow:
            return true;
        case Tok::Ident: {
            if (kTermAfterIdent.count(pv.text) > 0) return true;
            // Rakudo: a bare NAME, whitespace, `/` opens a REGEX — the name is a
            // listop and the regex its first argument. highlighter's suite writes
            // `test-hi / << b.r >> /, \("<em>", "</em>"), …`, and the slash was a
            // division: "Missing required term after infix". Tight `w/2` stays a
            // division, as does a name that ENDS a term: a method name, a
            // term-word (`pi / 2`), a constant or sigilless declared in this
            // file. Narrower than Rakudo on one point — the regex has to close on
            // the same line — so a sub used as a constant (`width / 2`) keeps
            // dividing here, where Rakudo would refuse it.
            if (out.size() >= 2) {
                const Token& pp = out[out.size() - 2];
                if (pp.kind == Tok::Op && (pp.text == "." || pp.text == ".^" || pp.text == ".?" ||
                                           pp.text == ".=" || pp.text == ".&" || pp.text == "!"))
                    return false;
            }
            if (pv.text.empty() || termWords.count(pv.text)) return false;
            if (!(pv.text[0] >= 'a' && pv.text[0] <= 'z')) return false;
            if (pos_ == 0 || !(src_[pos_ - 1] == ' ' || src_[pos_ - 1] == '\t')) return false;
            refreshTermNames(out);
            if (isTermName(pv.text)) return false;
            // the first `/` or newline ahead: only a slash on THIS line closes it.
            // (Searching for the slash alone ran to the next one anywhere in the
            // file, for every `%` after a name — `my %h` made lexing quadratic.)
            size_t close = src_.find_first_of("/\n", pos_ + 1);
            return close != std::string::npos && src_[close] == '/';
        }
        default:
            return false; // IntLit/NumLit/Var/RParen/RBracket/StrLit/RegexLit => division
    }
}

// A Unicode-quoted span inside a regex, `‘/’` / `“…”` / `｢…｣`: a literal, so a
// delimiter inside it is not the pattern's end. At its opener, append the
// whole span to `raw` and answer true.
bool Lexer::skipUniQuote(std::string& raw) {
    // (the span nests, so `/ ｢a ｢/｣ b｣ /` is one literal)
    const size_t end = uniQuoteSpanEnd(src_, pos_);
    if (!end) return false;
    while (pos_ < end) raw += advance();
    return true;
}

bool Lexer::trySetOp(Token& out) {
    // current char is '('
    static const std::set<std::string> inners = {
        "|", "&", "-", "^", ".", "+", "elem", "cont", "<=", "<", ">=", ">",
        "==", "!=", "<>", "!elem", "(+)", "<+>", "<->",
        "<+", ">+",   // 6.c's baggy (<+) / (>+), removed in 6.d
    };
    size_t p = pos_ + 1;
    std::string inner;
    while (p < src_.size() && src_[p] != ')' && (p - pos_) < 8) { inner += src_[p]; p++; }
    if (p < src_.size() && src_[p] == ')' && inners.count(inner)) {
        for (size_t k = pos_; k <= p; k++) advance();
        // compound set-op assign: `(|)=` `(&)=` … (like ∪=)
        static const std::set<std::string> combiners = {"|", "&", "-", "^", ".", "+"};
        if (combiners.count(inner) && peek() == '=' && peek(1) != '=') {
            advance();
            out = make(Tok::Op, "(" + inner + ")=");
            return true;
        }
        out = make(Tok::Op, "(" + inner + ")");
        return true;
    }
    return false;
}

// Unicode operator spellings the top-level tokenizer maps to ASCII. A hyper's
// inner is gathered as raw bytes by BOTH marker forms, so both must apply this
// or `»÷»` / `>>÷>>` reaches the runtime as an operator nothing implements.
Token Lexer::lexOperator(bool termBefore) {
    // hyper metaop with guillemet brackets: »op« / «op» / »op» / «op«  (2-byte UTF-8
    // « = C2 AB, » = C2 BB). Normalise to the ASCII >>op<< form the parser already
    // understands. Only reached in operator position, so it never shadows a «…» word
    // list (those are lexed where a term is expected).
    auto guill = [&](int off, bool& right) -> bool {
        if ((unsigned char)peek(off) != 0xC2) return false;
        unsigned char c1 = (unsigned char)peek(off + 1);
        if (c1 == 0xBB) { right = true;  return true; } // »
        if (c1 == 0xAB) { right = false; return true; } // «
        return false;
    };
    // a spelling this file declared, wrapped: `»T-«`, `«==⨧»`
    { bool ro, rc;
      if (guill(0, ro))
          for (const std::string& uo : userOps_) {
              if (userTerms_.count(uo) || src_.compare(pos_ + 2, uo.size(), uo) != 0 ||
                  !guill(2 + (int)uo.size(), rc)) continue;
              for (size_t k = 0; k < uo.size() + 4; k++) advance();
              return make(Tok::Op, std::string(ro ? ">>" : "<<") + uo + (rc ? ">>" : "<<"));
          }
    }
    { bool ro;
      // A word-form infix inner (`»min«`, `«max»`) is hyper too — but ONLY for
      // known word infixes, so guillemet word-lists (`«x»`, `«ab»`) stay lists.
      static const std::set<std::string> kWordInfix = {
          "min", "max", "gcd", "lcm", "div", "mod", "x", "xx", "eq", "ne",
          "lt", "gt", "le", "ge", "leg", "cmp", "unicmp", "before", "after"};
      if (guill(0, ro) && (unsigned char)peek(2) < 0x80 &&
          (ascii::isalpha((unsigned char)peek(2)) || peek(2) == '_')) {
          const Mark save = mark();
          std::string open = ro ? ">>" : "<<";
          advance(); advance(); // opening guillemet
          std::string word; bool rc;
          while (!eof() && ((unsigned char)peek() < 0x80) &&
                 (ascii::isalpha((unsigned char)peek()) || peek() == '_') && word.size() < 8)
              word += advance();
          if ((kWordInfix.count(word) || userWordInfix_.count(word)) && guill(0, rc)) {
              std::string close = rc ? ">>" : "<<";
              advance(); advance(); // closing guillemet
              return make(Tok::Op, open + word + close);
          }
          rewind(save); // not a word-infix hyper — fall through
      }
      // Only a *symbolic* inner counts as hyper (`«+»`); an alphanumeric inner is a
      // guillemet word-list (`«x»`, `«ab»`), handled elsewhere — so require the first
      // inner char to be non-word. A MULTIBYTE inner gets the same test by
      // codepoint: `»÷»` and `«×»` are hyper (÷ is C3 B7, past the old ASCII-only
      // guard), while `«κνιγα»` stays a word list because κ is a letter.
      bool uniSymInner = false;
      { bool ro2;
        if (guill(0, ro2) && (unsigned char)peek(2) >= 0x80) {
            const Mark save = mark();
            advance(); advance(); // opening guillemet
            bool rc2;
            uniSymInner = !eof() && !guill(0, rc2) && !unicodeLetterHere();
            rewind(save);
        }
      }
      // an `R`-metaop inner is hyper too: `«R~«` is the reversed op — the R is
      // alphanumeric, so it needs its own gate ahead of the symbolic-inner rule
      // (roast S03-metaops/hyper.t; the ASCII `>>R~<<` form already worked)
      bool rMetaInner = false;
      { bool ro3;
        if (guill(0, ro3) && peek(2) == 'R' && (unsigned char)peek(3) < 0x80 &&
            !ascii::isalnum((unsigned char)peek(3)) && peek(3) != '_' && peek(3) != ' ')
            rMetaInner = true;
      }
      if ((guill(0, ro) && (unsigned char)peek(2) < 0x80 &&
          !ascii::isalnum((unsigned char)peek(2)) && peek(2) != '_' && peek(2) != ' ') ||
          (uniSymInner && guill(0, ro)) || (rMetaInner && guill(0, ro))) {
        const Mark save = mark();
        std::string open = ro ? ">>" : "<<";
        advance(); advance(); // opening guillemet
        std::string inner; bool rc;
        if (rMetaInner) inner += advance(); // the metaop's R, before the symbols
        while (!eof() && !guill(0, rc) && !ascii::isspace((unsigned char)peek()) &&
               !ascii::isalnum((unsigned char)peek()) && inner.size() < 4)
            inner += advance();
        if (!inner.empty() && guill(0, rc)) {
            std::string close = rc ? ">>" : "<<";
            advance(); advance(); // closing guillemet
            // (an inner `÷` `×` `−` `≥` `≤` `≠` stays as written: `»×»` applies
            // `&infix:<×>`, which runs the built-in `*` unless the program
            // binds one — see uniOpWritten in Ast.h)
            return make(Tok::Op, open + inner + close);
        }
        rewind(save); // not a hyper — fall through to the generic multibyte op
      }
    }
    // multibyte (UTF-8) operator, e.g. set ops ∪ ∩ ∈ ⊆
    if ((unsigned char)peek() >= 0x80) {
        unsigned char c0 = (unsigned char)peek();
        int len = (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
        std::string s;
        for (int k = 0; k < len && !eof(); k++) s += advance();
        // `⇒` (U+21D2) is the fat arrow, the same token `=>` makes — it builds a
        // Pair, so it has to reach the parser AS one and not as an operator
        // named by three raw bytes (sheet HM-17). The token text stays "=>",
        // which is what the metaop spellings below compare against.
        if (s == "\xE2\x87\x92") return make(Tok::FatArrow, "=>");
        // metaop assign on set-combiners: ∩= ∪= ∖= ⊖= ⊎= ⊍= (X= for infix X)
        static const std::set<std::string> combines = {
            "\xE2\x88\xA9", "\xE2\x88\xAA", "\xE2\x88\x96",
            "\xE2\x8A\x96", "\xE2\x8A\x8E", "\xE2\x8A\x8D"};
        if (combines.count(s) && peek() == '=' && peek(1) != '=') { advance(); s += "="; }
        return make(Tok::Op, s);
    }
    // hyper binary metaop: >>OP>> / <<OP<< / >>OP<< / <<OP>>  (e.g. @a >>->> @b)
    if ((peek() == '>' && peek(1) == '>') || (peek() == '<' && peek(1) == '<')) {
        const Mark save = mark();
        std::string s; s += advance(); s += advance();
        std::string inner;
        // a MULTIBYTE inner counts (`>>÷>>`, `>><<`), so the byte-wise scan may
        // run past 4 ASCII chars — cap on codepoints, not bytes
        int innerCps = 0;
        while (!eof() && peek() != '>' && peek() != '<' && !ascii::isspace((unsigned char)peek()) && innerCps < 4) {
            unsigned char c0 = (unsigned char)peek();
            int len = c0 < 0x80 ? 1 : (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xE ? 3 : 4;
            for (int k = 0; k < len && !eof(); k++) inner += advance();
            innerCps++;
        }
        // (an inner `×` `÷` … stays as written, as in the guillemet form)
        // fat-arrow inner: the inner scan cannot cross '>', so a lone `=` followed
        // by `>` and then a closing marker spells `=>` — `<<=>>>` and `>>=><<`
        if (inner == "=" && peek() == '>' &&
            ((peek(1) == '>' && peek(2) == '>') || (peek(1) == '<' && peek(2) == '<'))) {
            s += "=>"; advance(); s += advance(); s += advance();
            return make(Tok::Op, s);
        }
        // An inner beginning with `.` is a hyper method call (`@a>>.foo>>.bar`),
        // not a binary metaop — leave it for parsePostfix (else `>>.Str>>` would be
        // read as one infix token and the method chain would break). A `:` inner
        // is a colonpair WORD in a `<<:def>>` qww list, never an operator.
        // …and an inner beginning `[` followed by an INDEX is a hyper SUBSCRIPT
        // (`@a>>[0]>>.Str`), not the bracketed citation of an operator
        // (`>>[+]<<`): reading it as one made `>>[0]>>` a binary metaop whose
        // operator was `0`.
        bool hyperIndex = inner.size() > 1 && inner[0] == '[' &&
                          (ascii::isdigit((unsigned char)inner[1]) || inner[1] == '$' ||
                           inner[1] == '@' || inner[1] == '*' || inner[1] == '^' ||
                           inner[1] == '-');
        if (!inner.empty() && inner[0] != '.' && inner[0] != ':' && !hyperIndex &&
            ((peek() == '>' && peek(1) == '>') || (peek() == '<' && peek(1) == '<'))) {
            s += inner; s += advance(); s += advance();
            return make(Tok::Op, s);
        }
        rewind(save); // not a hyper-binary; fall through to normal operator lexing
    }
    // `^…` / `^…^` — the Unicode ellipsis carrying a LEADING exclusion marker.
    // The ASCII spellings are in the table below; the `…` forms have to be
    // matched here because the table is byte-literal and the caret comes first.
    if (peek() == '^' && (unsigned char)peek(1) == 0xE2 &&
        (unsigned char)peek(2) == 0x80 && (unsigned char)peek(3) == 0xA6) {
        advance(); advance(); advance(); advance();
        std::string e = "^...";
        if (peek() == '^') { advance(); e += '^'; }
        return make(Tok::Op, e);
    }
    // a spelling this file DECLARED (`sub infix:<%%%>`) wins over the table,
    // longest first — otherwise the table's `%%` would take a bite out of it
    // (…unless a LONGER built-in one is spelled here: `..` declared, `..^` written)
    if (!userOps_.empty()) {
        size_t builtinLen = (size_t)-1;   // measured once a declared spelling matches
        for (const std::string& uo : userOps_)
            if (src_.compare(pos_, uo.size(), uo) == 0 && !userOpIsAssignPrefix(uo)) {
                if (builtinLen == (size_t)-1) builtinLen = builtinOpLenHere();
                if (builtinLen > uo.size()) continue;
                for (size_t k = 0; k < uo.size(); k++) advance();
                return make(Tok::Op, uo);
            }
    }
    // `+<` / `~<` shifts: only when `<` clearly isn't opening a word list
    // (`+<a b>` stays prefix-plus on a QwList). Shift uses follow with space,
    // a digit, `$`, `(` or `=` (compound assign).
    if ((peek() == '+' || peek() == '~') && peek(1) == '<') {
        // Shift vs word list (one-pass-parsing/less-than.t): `+< foo bar >` and
        // `+<3 4>` are prefix-on-word-list; a shift's amount starts with a digit,
        // `$`, `(`, `-` or `*` (WhateverCode: `1 +< * - 1`) after optional spaces —
        // `$n +< 3`, `+< ($x-1)`, `+<= 2`.
        int k = 2;
        while (peek(k) == ' ' || peek(k) == '\t') k++;
        char cN = peek(k);
        // An infix needs a LEFT OPERAND: once a term precedes, `+<` can only be the
        // shift, whatever follows it — `1 +< "2"` and `True +< False` used to lex as
        // `+` then a word list and swallow the rest of the line. In TERM position
        // the old follow-set still decides, which is what keeps `+< foo bar >` and
        // `+<3 4>` prefix-plus-wordlist (one-pass-parsing/less-than.t).
        // A spaced LETTER amount (`x +< n` — Digest::MD5 shifts by a sigilless
        // param) is also a shift, PROVIDED no `>` closes a word list before the
        // expression must end — `+< foo bar >` keeps its `>` on the line and
        // stays a word list. (`(x +< n) > 2` writes the comparison outside the
        // parens exactly because of this ambiguity.)
        auto qwCloseAhead = [&]() {
            for (int j = k; ; j++) {
                char c = peek(j);
                if (c == '>') return true;
                if (c == '\0' || c == '\n' || c == ';' || c == ')' || c == '}') return false;
            }
        };
        bool shifty = termBefore
                    || (k > 2 && (ascii::isdigit((unsigned char)cN) || cN == '$' || cN == '(' || cN == '-' || cN == '*'
                                  || ((ascii::isalpha((unsigned char)cN) || cN == '_') && !qwCloseAhead())))
                    || peek(2) == '='; // compound `+<=` is always a shift
        if (shifty) {
            std::string op; op += advance(); op += advance(); // + <
            if (peek() == '=' && peek(1) != '=') { advance(); op += "="; }
            return make(Tok::Op, op);
        }
    }
    // `~&foo` in TERM position is the prefix `~` applied to the `&foo` code
    // object (`~&infix:<+>`), not the stringwise-AND infix — that needs a left
    // operand. Same for `+&` / `?&`. Emit only the prefix and let the `&` be
    // lexed as a code sigil on the next pass.
    // …and the name may carry a TWIGIL: `?&!callback` is the boolean prefix on a
    // private attribute, `&.foo` on a public one, `&*bar` on a dynamic. Only a
    // bare letter counted here, so `?&!callback` — how Terminal::Table asks
    // whether it was given a callback — still lexed as the infix `?&` and died
    // as an operator with nothing on its left.
    if (!termBefore && (peek() == '~' || peek() == '+' || peek() == '?') &&
        peek(1) == '&' && (ascii::isalpha((unsigned char)peek(2)) || peek(2) == '_' ||
                           peek(2) == '!' || peek(2) == '.' || peek(2) == '*' ||
                           unicodeLetterAt(2))) {   // `?&е`, a name in any script
        std::string pfx(1, advance());
        return make(Tok::Op, pfx);
    }
    // try longest first (skip the textual placeholder)
    for (const auto& e : lexOpIndex().byFirst[(unsigned char)peek()]) {
        const char* op = e.op;
        size_t n = 0;
        while (op[n] && pos_ + n < src_.size() && src_[pos_ + n] == op[n]) n++;
        if (!op[n]) {
            std::string s(op, n);
            // Inside a bare `< … >` word list an operator must never swallow the
            // CLOSING angle: `<AAAAAA=>` is the one word "AAAAAA=", not a fat arrow
            // that eats the `>` and leaves the list unterminated (Base64's list of
            // invalid encodings). Cut the operator before the '>' and let
            // readAngleWords glue the pieces into words.
            if (angleWords_ > 0) {
                size_t gt = s.find('>', 1);
                if (gt != std::string::npos) s = s.substr(0, gt);
            }
            // …and tight after a term, `<->` is no pointy block: `%h<->` is
            // the key "-", a word list opened by the `<` alone
            if (s == "<->" && termBefore && pos_ > 0 && src_[pos_ - 1] != ' ' && src_[pos_ - 1] != '\t' &&
                src_[pos_ - 1] != '\n')
                s = "<";
            for (size_t k = 0; k < s.size(); k++) advance();
            if (s == "=>") return make(Tok::FatArrow, s);
            // bitwise/shift compound assigns: +|= +&= +^= ?^= +<= +>= …
            static const std::set<std::string> bitwiseOps = {
                "+&", "+|", "+^", "~&", "~|", "~^", "?&", "?|", "?^", "+<", "+>", "~<", "~>"};
            if (bitwiseOps.count(s) && peek() == '=' && peek(1) != '=') { advance(); s += "="; }
            return make(Tok::Op, s);
        }
    }
    // `^ff` / `^fff` (and their `^`-suffixed forms): the leading caret is part of
    // the flip-flop, not a prefix `^` on its left operand. Only in INFIX position —
    // in term position `^ff` really is `^` applied to a variable named ff.
    if (peek() == '^' && termBefore) {
        int k = 1;
        while (peek(k) == ' ' || peek(k) == '\t') k++;
        for (const char* w : {"fff", "ff"}) {
            size_t wl = std::strlen(w);
            bool hit = true;
            for (size_t j = 0; j < wl; j++) if (peek(k + (int)j) != w[j]) { hit = false; break; }
            if (!hit) continue;
            char after = peek(k + (int)wl);
            if (ascii::isalnum((unsigned char)after) || after == '_' || after == '-') continue; // ffoo
            advance();                                   // the leading ^
            while (peek() == ' ' || peek() == '\t') advance();
            std::string nm; for (size_t j = 0; j < wl; j++) nm += advance();
            if (peek() == '^') nm += advance();          // ^ff^
            return make(Tok::Ident, "^" + nm);
        }
    }
    // `$j &= 2` / `|=` / `^=` — the junction constructors' assignment metaop,
    // in INFIX position only (a term-position `&` is a sigil)
    if (termBefore && (peek() == '&' || peek() == '|' || peek() == '^') && peek(1) == '=' &&
        peek(2) != '=' && peek(2) != '>') {
        char j = advance(); advance();
        return make(Tok::Op, std::string(1, j) + "=");
    }
    char c = advance();
    return make(Tok::Op, std::string(1, c));
}

// Is a `<` here a bare word-list opener?  Only where NO term precedes it — a
// comparison needs a left operand, so directly after `(`/`[`/`,`/`;`/`=>`/most
// operators/list-keywords a `<` can only open `< a b >`.  Mirrors regexContext.
// Is the token before a `+<` / `~<` unambiguously a TERM? Then the operator can
// only be the infix shift, whatever follows it.
//
// Deliberately narrower than angleTermContext's inverse: a bare identifier is NOT
// enough, because a listop looks exactly like one — `is-deeply ~<2>, '2'` is a
// prefix `~` on a word list, and treating `~<` there as a shift swallowed the rest
// of S02-literals/allomorphic.t. Only literals, variables, closers and the handful
// of identifiers that can never be a listop count.
static bool prevIsClearTerm(const std::vector<Token>& out) {
    if (out.empty()) return false;
    const Token& pv = out.back();
    switch (pv.kind) {
        case Tok::IntLit: case Tok::NumLit: case Tok::StrLit: case Tok::StrInterp:
        case Tok::VersionLit: case Tok::QwList: case Tok::Var:
        case Tok::RegexLit: case Tok::SubstLit:
        case Tok::RParen: case Tok::RBracket: case Tok::RBrace:
            return true;
        case Tok::Ident: {
            // A method NAME closes a term — `$l.chars ^fff^ …` is the flip-flop,
            // never a listop `chars` taking `^fff^ …` as its argument.
            if (out.size() >= 2) {
                const Token& pp = out[out.size() - 2];
                static const std::set<std::string> methodCall = {".", ".^", ".?", ".=", ".&"};
                if (pp.kind == Tok::Op && methodCall.count(pp.text)) return true;
            }
            static const std::set<std::string> terms = {"True", "False", "Nil", "Inf", "NaN"};
            return terms.count(pv.text) > 0;
        }
        default: return false;
    }
}

// A `%` or `&` in front of a name is a sigil where a term may start, and the
// operator where one has just ended: `4%π`, `$a%y`, `True&True`, `f() &g`
// (issue #410). Asked of a name alone: `5%3` never looks like a variable.
// Where it could be either, the sigil stands: a listop's first argument
// (`say %h`, `f &g`), and a parameter or a declared variable behind its type
// (`Str() %h`, `Array[Int] %h`, `my Bool %seen`).
bool Lexer::infixAfterTerm(const std::vector<Token>& out, bool spaced) {
    if (out.empty()) return false;
    size_t e = out.size() - 1;
    const auto op = [&](size_t i, const char* s) { return out[i].kind == Tok::Op && out[i].text == s; };
    const auto tight = [&](size_t i) { return i > 0 && !out[i].spaceBefore; };
    // `$b++%y`: the postfix, or one this file declares, belongs to the term before it
    while (e > 0 && tight(e) && out[e].kind == Tok::Op && (op(e, "++") || op(e, "--") || postfixRun(out[e].text))) e--;
    const Token& pv = out[e];
    // a type in front of what it types, spaced off from it: `Int()`, `Array[Int]`, `Array[Int]()`
    const auto typed = [&] {
        if (!spaced) return false;
        int depth = 0;
        for (size_t i = e + 1; i-- > 0; ) {
            if (out[i].kind == Tok::RParen || out[i].kind == Tok::RBracket) depth++;
            else if ((out[i].kind == Tok::LParen || out[i].kind == Tok::LBracket) && --depth == 0) {
                if (!tight(i)) return false;
                if (out[i - 1].kind == Tok::RBracket) continue;
                return out[i - 1].kind == Tok::Ident && !out[i - 1].text.empty() &&
                       ascii::isupper((unsigned char)out[i - 1].text[0]);
            }
        }
        return false;
    };
    // A constant or a sigilless name of this file. isTermName alone also knows
    // types (`my point %h`) and what only follows a `\` or a `|` (`|keys %h`,
    // `\my %h`), or stands in a word list (`<my constant if else>`); a declaration
    // goes on with something else than a term.
    const auto declaredTerm = [&](const std::string& n) {
        refreshTermNames(out);
        if (!isTermName(n)) return false;
        for (size_t i = out.size() - 1; i-- > 1; ) {
            if (out[i].kind != Tok::Ident || out[i].text != n) continue;
            if (!op(i - 1, "\\") && !(out[i - 1].kind == Tok::Ident && out[i - 1].text == "constant")) continue;
            const Token& nx = out[i + 1];
            if (nx.kind == Tok::Comma || nx.kind == Tok::RParen || nx.kind == Tok::LBrace || nx.kind == Tok::Semicolon ||
                nx.kind == Tok::RBracket || (nx.kind == Tok::Ident && (nx.text == "where" || nx.text == "is")) ||
                (nx.kind == Tok::Op && (nx.text == "=" || nx.text == ":=" || nx.text == "::=" || nx.text == "-->" || nx.text == "?")))
                return true;
        }
        return false;
    };
    switch (pv.kind) {
        case Tok::IntLit: case Tok::NumLit: case Tok::StrLit: case Tok::StrInterp:
        case Tok::QwList: case Tok::Var: case Tok::RegexLit:
            return true;
        case Tok::RParen: return !typed();
        case Tok::RBracket: {
            if (typed()) return false;
            // `[+] %h`, `[max] %h`, `[[&f]] %h`: a reduction, which takes a term;
            // a subscript and an array hold something else than an operator
            int depth = 0;
            bool oper = true, any = false;
            for (size_t i = e + 1; i-- > 0; ) {
                if (out[i].kind == Tok::RBracket) { depth++; continue; }
                if (out[i].kind == Tok::LBracket) {
                    if (--depth > 0) continue;
                    const bool subscript = tight(i) && prevIsClearTerm(std::vector<Token>(out.begin() + (i > 8 ? i - 8 : 0), out.begin() + i));
                    return subscript || !oper || !any;
                }
                any = true;
                if (out[i].kind == Tok::Var ? out[i].text != "%" && out[i].text != "&" && !(depth > 1 && out[i].text[0] == '&')
                    : out[i].kind == Tok::Ident ? declaredTerm(out[i].text)
                    : out[i].kind != Tok::Op && out[i].kind != Tok::Comma) oper = false;
            }
            return true;
        }
        case Tok::RBrace: {   // (a block's ends a statement, a subscript's a term)
            if (!spaced) return true;
            int depth = 0;
            for (size_t i = e + 1; i-- > 0; ) {
                if (out[i].kind == Tok::RBrace) depth++;
                else if (out[i].kind == Tok::LBrace && --depth == 0)
                    return tight(i) && (out[i - 1].kind == Tok::Var || out[i - 1].kind == Tok::RBracket || out[i - 1].kind == Tok::RBrace);
            }
            return false;
        }
        case Tok::Op: {
            if (pv.text == "\xE2\x88\x9E" || angleKeyToken(out, e)) return true;   // ∞, `%h<<k>>`
            // the closer of a word list or a subscript: `<7>`, `%h<a>`, `%h<<a>>`, `%h«a»`
            const char* open = pv.text == ">" ? "<" : pv.text == ">>" ? "<<" : pv.text == "\xC2\xBB" ? "\xC2\xAB" : nullptr;
            if (open && tight(e))
                for (size_t i = e; i-- > 0; ) {
                    if (op(i, open)) return true;
                    if (out[i].kind != Tok::Ident && out[i].kind != Tok::IntLit && out[i].kind != Tok::NumLit) return false;
                }
            // the `*` of `.map(*%e)`, an argument (in a signature `*%e` is a slurpy)
            if (pv.text != "*" || e == 0) return false;
            size_t i = e - 1;
            if (out[i].kind == Tok::Comma)
                for (int depth = 0; i > 0; i--) {
                    if (op(i, "->") || op(i, "<->")) return false;   // `.map(-> $a, *%o { })`
                    if (out[i].kind == Tok::RParen) depth++;
                    else if (out[i].kind == Tok::LParen && --depth < 0) break;
                }
            return out[i].kind == Tok::LParen && tight(i) && i >= 2 && out[i - 1].kind == Tok::Ident && op(i - 2, ".");
        }
        case Tok::Ident: {
            if (pv.text.empty()) return false;
            if (e >= 1 && out[e - 1].kind == Tok::Op && !pv.spaceBefore) {
                const bool priv = out[e - 1].text == "!";
                if (!priv && methodDot.count(out[e - 1].text)) return true;   // a method's name
                if (priv && e >= 2 && tight(e - 1) &&
                    (out[e - 2].kind == Tok::Var || (out[e - 2].kind == Tok::Ident && out[e - 2].text == "self")))
                    return true;                                  // `self!priv`
            }
            const bool declared = e >= 1 && out[e - 1].kind == Tok::Ident &&
                (out[e - 1].text == "my" || out[e - 1].text == "our" || out[e - 1].text == "has" || out[e - 1].text == "state");
            if (termWords.count(pv.text) || pv.text == "i" || pv.text == "\xF0\x9D\x91\x92") return !(declared && spaced);   // 𝑒
            if (!(spaced && (declared || ascii::isupper((unsigned char)pv.text[0]))) && declaredTerm(pv.text)) return true;
            if (kTermAfterIdent.count(pv.text) || declarator.count(pv.text) || isWordInfixName(pv.text) ||
                infixWordsInSrc_.count(pv.text) || pv.text == "o" || pv.text == "ff" || pv.text == "fff" ||
                pv.text == "do" || pv.text == "try" || pv.text == "return-rw" || pv.text == "take-rw") return false;
            return !spaced;   // `f%g`: no argument list without a space
        }
        default: return false;
    }
}

static bool angleTermContext(const std::vector<Token>& out) {
    if (out.empty()) return true;
    const Token& pv = out.back();
    switch (pv.kind) {
        case Tok::LParen: case Tok::LBracket: case Tok::LBrace:
        case Tok::Comma: case Tok::Semicolon: case Tok::FatArrow:
            return true;
        case Tok::Op:
            // `!` in prefix position is the negation of a word list: `!<a b>`
            // (what came before it decides, by these same rules; the function
            // reads two tokens back at most)
            // (tight on a name it is no prefix: `2 R!< 3` is the reversed !<)
            if (pv.text == "!") {
                const size_t n = out.size() - 1;
                if (n > 0 && !pv.spaceBefore && out[n - 1].kind == Tok::Ident) return false;
                std::vector<Token> pre(out.begin() + (n > 2 ? n - 2 : 0), out.begin() + n);
                return angleTermContext(pre);
            }
            // after an infix a term follows; postfix ops/closers mean a term
            // ended, and `!` composes a negated comparison (`3 !< 3`)
            return pv.text != "++" && pv.text != "--" && pv.text != "!" &&
                   pv.text != ">" && pv.text != "<" && pv.text != ">>" && pv.text != "<<" &&
                   pv.text != ">=" && pv.text != "<=" && pv.text != "*" &&
                   pv.text != "\xE2\x88\x9E" && // ∞ is a TERM lexed as an Op: `∞ < 5` compares
                   pv.text != "\xC2\xAB" && pv.text != "\xC2\xBB";
        case Tok::Ident: {
            // A METHOD is not a listop: `(1, 2).all < 5` compares the junction,
            // where the bare `all <a b>` takes a word list. The name after a
            // method-call dot is the method whatever it is spelled, so a `<`
            // after it is an infix — otherwise `.all <` and `.any <` swallowed
            // the rest of the line as words and the parse died on the next
            // quote (Crypt::Random's range checks read exactly this way).
            if (out.size() >= 2) {
                const Token& pp = out[out.size() - 2];
                if (pp.kind == Tok::Op && methodDot.count(pp.text) && !pv.spaceBefore) return false;
            }
            if (kTermAfterIdent.count(pv.text) > 0) return true;
            // `:name<#>` — a colonpair's angle VALUE: the key is an identifier
            // glued to a `:`, and what follows is a word list, never a
            // comparison. Without this the `#` inside started a comment that
            // ran to the end of the line and took the closing `>` with it
            // (PDF::Grammar's `ast => :name<#>`).
            if (!pv.spaceBefore && out.size() >= 2) {
                const Token& pp = out[out.size() - 2];
                if (pp.kind == Tok::Op && pp.text == ":") return true;
            }
            // `use lib <./t/Utils>` / `use Foo <import args>`: after the module name
            // of a use/no/need, a `<…>` is a word list — never a comparison. Without
            // this the content is lexed as code, and `/t/` in a path becomes a
            // REGEX literal, so the path silently loses its slashes.
            if (out.size() >= 2) {
                const Token& pp = out[out.size() - 2];
                if (pp.kind == Tok::Ident &&
                    (pp.text == "use" || pp.text == "no" || pp.text == "need")) return true;
            }
            return false;
        }
        case Tok::IntLit:
            // radix colonpair `:16<2_F_A_C_E_D>` / `:2<1.1*10**10>`: the angle
            // content is digits-as-words, not code. The radix is glued to its
            // `:` — a spaced one is a colon call's first argument, so
            // `.grep: 60 < * < 70` compares (it read `< * <` as a word list).
            return !pv.spaceBefore && out.size() >= 2 && out[out.size() - 2].kind == Tok::Op &&
                   out[out.size() - 2].text == ":";
        default: return false;
    }
}

void Lexer::tokenizeImpl(std::vector<Token>& out) {
    for (;;) {
        // fill pending heredoc bodies once we reach the end of the current line
        if (!pendingHeredocs_.empty() && peek() == '\n') processHeredocs(out);
        size_t before = pos_;
        skipWhitespaceAndComments();
        // …and again once trailing spaces and any comment after the marker have
        // been skipped: the skipper stops on that newline rather than consuming
        // it (see there), so this is where `q:to/A/;  # note` lands.
        if (!pendingHeredocs_.empty() && peek() == '\n') { processHeredocs(out); continue; }
        // an unspace isn't whitespace: `"xxxxxx"\.chars` keeps `.chars` tight-postfix
        bool spaced = (pos_ > before && pos_ != unspaceEnd_) || before == 0;
        if (eof()) break;
        const size_t tokStart = pos_;
        char c = peek();
        Token t;
        // SLANG-PLAN §B: where no bareword starts, a slang literal may — `0rXIV`,
        // `₈123`, `2023-01-13`, 👍, λ. Barewords are tried further down, after
        // the quote forms, so `q{…}` stays a quote.
        if (slangArmed() && trySlangLiteral(out, spaced)) continue;
        // ⚛ (U+269B), the atomic-op marker — REAL operators now. The lexer used
        // to drop it ("under the GIL, atomic ops are plain ops"), which compiled
        // $x⚛++ to a plain, racy ++ in parallel mode — the stress suite measured
        // 12,540 of 20,000 increments surviving. It now reaches the parser as
        // ⚛++ / ⚛-- / ⚛= / prefix ⚛, which lower to the atomic-* calls.
        if (angleWords_ == 0 && (unsigned char)c == 0xE2 &&
            (unsigned char)peek(1) == 0x9A && (unsigned char)peek(2) == 0x9B) {
            int ln = line_;
            advance(); advance(); advance();
            std::string op = "\xE2\x9A\x9B";
            if (peek() == '+' && peek(1) == '+') { advance(); advance(); op += "++"; }
            else if (peek() == '-' && peek(1) == '-') { advance(); advance(); op += "--"; }
            else if (peek() == '=' && peek(1) != '=') { advance(); op += "="; }
            else if (peek() == '+' && peek(1) == '=') { advance(); advance(); op += "+="; }
            else if (peek() == '-' && peek(1) == '=') { advance(); advance(); op += "-="; }
            // `⚛−=`, with U+2212 MINUS SIGN, is the same operator as `⚛-=`
            else if ((unsigned char)peek() == 0xE2 && (unsigned char)peek(1) == 0x88 && (unsigned char)peek(2) == 0x92 &&
                     peek(3) == '=') { for (int k = 0; k < 4; k++) advance(); op += "-="; }
            // `$x ⚛== 1` is no comparison and no write (rakudo#6873, where it writes 1)
            else if (peek() == '=' && peek(1) == '=')
                throw ParseError("There is no ⚛== operator; to compare an atomic read, write ⚛$x == 1", ln);
            t.kind = Tok::Op; t.text = op; t.line = ln; t.spaceBefore = spaced;
            out.push_back(t);
            continue;
        }
        // inside a bare `< … >` word list the content is words: no quotes, no
        // regexes, no q-forms — those characters glue into words as-is
        const bool inAngle = angleWords_ > 0;
        if (!inAngle && tryUserOpToken(out, spaced)) continue;
        // …and a BACKSLASH escapes the next character there: `\<` and `\>` are the
        // literal angles (they must not open or close the list) and `\\` is one
        // backslash; anything else keeps both characters, as Rakudo does. Without
        // this, `< \< >` counted an extra nesting level and ran off the file.
        if (inAngle && c == '\\') {
            advance();
            std::string w;
            // …but whitespace is not escaped: it still separates the words, so
            // `<$\ $|>` is `$\` and `$|`
            char nx = eof() ? '\0' : peek();
            if (nx == ' ' || nx == '\t' || nx == '\n' || nx == '\r') {
                Token wt = make(Tok::Ident, "\\");
                wt.spaceBefore = spaced;
                out.push_back(wt);
                continue;
            }
            char e = eof() ? '\0' : advance();
            if (e == '<' || e == '>' || e == '\\') w += e;
            else { w += '\\'; if (e) w += e; }
            Token wt = make(Tok::Ident, w);
            wt.spaceBefore = spaced;
            out.push_back(wt);
            continue;
        }
        // corner-bracket literal quote ｢...｣ (U+FF62 .. U+FF63)
        if (!inAngle && (unsigned char)c == 0xEF && (unsigned char)peek(1) == 0xBD && (unsigned char)peek(2) == 0xA2) {
            const int startLine = line_;
            advance(); advance(); advance(); // ｢
            std::string raw;
            // the pair NESTS, like every bracketing quote: `｢a ｢\x｣ b｣` is one
            int depth = 0;
            for (;;) {
                if (eof()) break;
                bool op = (unsigned char)peek() == 0xEF && (unsigned char)peek(1) == 0xBD && (unsigned char)peek(2) == 0xA2;
                bool cl = (unsigned char)peek() == 0xEF && (unsigned char)peek(1) == 0xBD && (unsigned char)peek(2) == 0xA3;
                if (cl && depth == 0) break;
                if (op) depth++;
                else if (cl) depth--;
                raw += advance();
            }
            if (eof()) runawayTerm("\xEF\xBD\xA3", "\xEF\xBD\xA2", startLine);
            advance(); advance(); advance(); // ｣
            Token ct = make(Tok::StrLit, raw);
            ct.text2 = "Q";   // as Q[…]: a `\qq[…]` in it is text
            ct.spaceBefore = spaced;
            out.push_back(ct);
            continue;
        }
        // CJK bracket raw quotes: 「…」 (U+300C/D) and 『…』 (U+300E/F) — all share
        // the E3 80 prefix with close = open+1; they NEST (Rakudo bracket quotes)
        if (!inAngle && (unsigned char)c == 0xE3 && (unsigned char)peek(1) == 0x80 &&
            ((unsigned char)peek(2) == 0x8C || (unsigned char)peek(2) == 0x8E)) {
            unsigned char ob = (unsigned char)peek(2), cb = ob + 1;
            const int startLine = line_;
            advance(); advance(); advance(); // opener
            std::string raw;
            int cjkd = 1;
            while (!eof()) {
                if ((unsigned char)peek() == 0xE3 && (unsigned char)peek(1) == 0x80) {
                    unsigned char b2 = (unsigned char)peek(2);
                    if (b2 == ob) cjkd++;
                    else if (b2 == cb) { if (--cjkd == 0) break; }
                }
                raw += advance();
            }
            if (eof())
                runawayTerm(std::string("\xE3\x80") + (char)cb, std::string("\xE3\x80") + (char)ob, startLine);
            advance(); advance(); advance(); // closer
            Token ct = make(Tok::StrLit, raw);
            ct.spaceBefore = spaced;
            out.push_back(ct);
            continue;
        }
        // Unicode string quotes: ‘…’ (U+2018/2019, literal) and “…” (U+201C/201D, interpolating)
        if (!inAngle && (unsigned char)c == 0xE2 && (unsigned char)peek(1) == 0x80 &&
            ((unsigned char)peek(2) == 0x98 || (unsigned char)peek(2) == 0x9C ||
             (unsigned char)peek(2) == 0x9E || (unsigned char)peek(2) == 0x9A ||
             (unsigned char)peek(2) == 0x9D || (unsigned char)peek(2) == 0x99)) {
            unsigned char openB = (unsigned char)peek(2);
            bool interp = openB == 0x9C || openB == 0x9E || openB == 0x9D; // double-quote family interpolates
            unsigned char closeB = (openB == 0x98 || openB == 0x9A || openB == 0x99) ? 0x99 : 0x9D;
            unsigned char closeB2 = (openB == 0x9E || openB == 0x9D) ? 0x9C  // low-9/Swedish double also close with open-curly
                                  : (openB == 0x9A || openB == 0x99) ? 0x98 : 0; // low-9/Swedish single likewise
            const int startLine = line_;
            advance(); advance(); advance();
            std::string raw; int depth = 1;
            bool closed = false;
            while (!eof()) {
                if ((unsigned char)peek() == 0xE2 && (unsigned char)peek(1) == 0x80) {
                    unsigned char b2 = (unsigned char)peek(2);
                    if (b2 == closeB || (closeB2 && b2 == closeB2)) {
                        if (--depth == 0) { advance(); advance(); advance(); closed = true; break; }
                    }
                    // a nested opener: ‘ “ and the low ‚ „ (`‚a ‚b’ c’` is one string)
                    else if (b2 == openB && (openB == 0x98 || openB == 0x9C || openB == 0x9A || openB == 0x9E)) depth++;
                    raw += advance(); raw += advance(); raw += advance(); continue;
                }
                raw += advance();
            }
            if (!closed)
                runawayTerm(std::string("\xE2\x80") + (char)closeB, std::string("\xE2\x80") + (char)openB, startLine);
            Token qt = make(interp ? Tok::StrInterp : Tok::StrLit, raw);
            qt.spaceBefore = spaced;
            out.push_back(qt);
            continue;
        }
        // Unicode superscript power: a run of ⁰¹²³⁴… after a term means ** N
        // (…but never inside a `< … >` word list, where every word is a word:
        // `<⁰ ¹ ² ³>` is four strings, not `⁰ ** 123`.)
        if (!inAngle && !out.empty() && (unsigned char)c >= 0x80) {
            // …and the METHOD spelling of the same postfix, `2.²` / `$x.²`: the
            // dot goes, and the term before it is the base
            // …and with no term before the dot, `.³`, the topic is the base
            if (!spaced && out.back().kind == Tok::Op && out.back().text == "." &&
                superscriptChar(codepointHere())) {
                Tok bk = out.size() >= 2 ? out[out.size() - 2].kind : Tok::Semicolon;
                // (a SPACED dot is a topic call however the word before it
                // reads: `say .²` squares $_)
                if (!out.back().spaceBefore &&
                    (bk == Tok::IntLit || bk == Tok::NumLit || bk == Tok::Var || bk == Tok::RParen ||
                     bk == Tok::RBracket || bk == Tok::Ident || bk == Tok::StrLit || bk == Tok::StrInterp)) {
                    out.pop_back();
                    // `2².³` is (2²)³: the method form applies to the power
                    // already written, where a bare `**` would associate right
                    const size_t z = out.size();
                    if (z >= 3 && out[z - 2].kind == Tok::Op && out[z - 2].text == "**" &&
                        (out[z - 3].kind == Tok::IntLit || out[z - 3].kind == Tok::NumLit ||
                         out[z - 3].kind == Tok::Var)) {
                        Token lp = make(Tok::LParen, "("); lp.spaceBefore = out[z - 3].spaceBefore;
                        out[z - 3].spaceBefore = false;
                        out.insert(out.end() - 3, lp);
                        Token rp = make(Tok::RParen, ")"); rp.spaceBefore = false; out.push_back(rp);
                    }
                }
                else {
                    const bool sb = out.back().spaceBefore;
                    out.back() = make(Tok::Var, "$_"); out.back().spaceBefore = sb;
                }
            }
            Tok lk = out.back().kind;
            // an angle SUBSCRIPT written against its variable — `%h<a>²` lexes as
            // `%h` `<` `a` `>` — is a term too, its base starting at the variable
            size_t angleBase = std::string::npos;
            if (!spaced && lk == Tok::Op && out.back().text == ">" && !out.back().spaceBefore) {
                for (size_t j = out.size() - 1; j > 0; j--) {
                    const Token& t = out[j - 1];
                    if (t.kind == Tok::Op && t.text == "<") {
                        if (!t.spaceBefore && j >= 2 && out[j - 2].kind == Tok::Var) angleBase = j - 2;
                        // …and a word LIST standing on its own (`<a b>²` is 2²)
                        else if (t.spaceBefore || j == 1 ||
                                 (out[j - 2].kind == Tok::Op && out[j - 2].text != ">") ||
                                 out[j - 2].kind == Tok::LParen)
                            angleBase = j - 1;
                        break;
                    }
                    if (t.spaceBefore && t.kind != Tok::Ident) break;   // words only, spaced or not
                    if (t.kind != Tok::Ident && t.kind != Tok::IntLit) break;
                }
            }
            bool afterTerm = lk == Tok::IntLit || lk == Tok::NumLit || lk == Tok::Var ||
                             lk == Tok::RParen || lk == Tok::RBracket || lk == Tok::Ident ||
                             angleBase != std::string::npos ||
                             (lk == Tok::Op && (out.back().text == "*" || // Whatever-curry `*²`
                                                out.back().text == "\xE2\x88\x9E" || // `∞²` — ∞ is a term
                                                out.back().text == ">>" || out.back().text == "\xC2\xBB")); // hyper `»²`
            std::string digits;
            // (a superscript AFTER WHITESPACE is no postfix — Raku has none
            // that may be spaced off — so it starts a numeral term instead:
            // `say ²¹²` is 4096, not `say ** 212`)
            if (afterTerm && !spaced && tryReadSuperscript(digits)) {
                // `*²(4)` is a CALL of the curried power — the superscript binds
                // tighter than the postfix parens, so the base and its power are
                // wrapped as one term when a `(` follows. Emitted flat, the parens
                // attached to the exponent: `* ** 2(4)` invoked the Int 2
                // (S32-num/power.t's `*⁰(0)`). A parenthesised base (`(-1)¹²³`)
                // is already a term of its own and is left as it is.
                bool call = peek() == '(' && lk != Tok::RParen && lk != Tok::RBracket;
                // …and so does a POSTFIX after it — a `!` or a method call:
                // `3²!` is (3²)!, `4².sqrt` is (4²).sqrt (a single-token base
                // only; the flat form put the postfix on the exponent)
                if (!call && (lk == Tok::IntLit || lk == Tok::NumLit || lk == Tok::Var) &&
                    !(out.size() >= 2 && out[out.size() - 2].kind == Tok::Op && out[out.size() - 2].text == ".") &&
                    ((peek() == '!' && peek(1) != '=' && peek(1) != '~') ||
                     (peek() == '.' && (isIdentStart(peek(1)) || peek(1) == '^'))))
                    call = true;
                // …and a SUBSCRIPTED base (`@a[0]²!`, `f(2)².sqrt`): wrap from the
                // term the brackets belong to, walking back over each balanced
                // group and the name in front of it
                size_t multiStart = std::string::npos;
                if (!call && (lk == Tok::RBracket || lk == Tok::RParen) &&
                    ((peek() == '!' && peek(1) != '=' && peek(1) != '~') ||
                     (peek() == '.' && (isIdentStart(peek(1)) || peek(1) == '^')))) {
                    size_t i = out.size();
                    bool ok = false;
                    while (i > 0) {
                        const Tok k = out[i - 1].kind;
                        if (k != Tok::RBracket && k != Tok::RParen) break;
                        int depth = 0; size_t j = i;
                        while (j > 0) {
                            const Tok t = out[j - 1].kind;
                            if (t == Tok::RBracket || t == Tok::RParen) depth++;
                            else if (t == Tok::LBracket || t == Tok::LParen) { if (--depth == 0) break; }
                            j--;
                        }
                        if (j == 0) { ok = false; break; }
                        i = j - 1;                       // at the opener
                        ok = true;
                        // the name the group subscripts or calls, written against it
                        if (i > 0 && !out[i].spaceBefore &&
                            (out[i - 1].kind == Tok::Var || out[i - 1].kind == Tok::Ident)) { i--; break; }
                    }
                    if (ok && i < out.size()) multiStart = i;
                }
                // …and an ANGLE subscript (`%h<a>²!`), from its variable
                if (!call && multiStart == std::string::npos && angleBase != std::string::npos &&
                    ((peek() == '!' && peek(1) != '=' && peek(1) != '~') ||
                     (peek() == '.' && (isIdentStart(peek(1)) || peek(1) == '^'))))
                    multiStart = angleBase;
                if (multiStart != std::string::npos) {
                    Token lp = make(Tok::LParen, "("); lp.spaceBefore = out[multiStart].spaceBefore;
                    out[multiStart].spaceBefore = false;
                    out.insert(out.begin() + (long)multiStart, lp);
                    call = true;
                }
                else if (call) { Token lp = make(Tok::LParen, "("); lp.spaceBefore = out.back().spaceBefore; out.back().spaceBefore = false; out.insert(out.end() - 1, lp); }
                Token op = make(Tok::Op, "**"); op.spaceBefore = false; out.push_back(op);
                Token num = make(Tok::IntLit, digits); num.ival = std::strtoll(digits.c_str(), nullptr, 10);
                out.push_back(num);
                if (call) { Token rp = make(Tok::RParen, ")"); rp.spaceBefore = false; out.push_back(rp); }
                continue;
            }
        }
        if (isIdentStart(c) && tryRuleDecl(out, spaced)) continue;
        // leading-dot fraction `.5` / `.5i` — a method name can never start with a digit,
        // so `.<digit>` is always a fractional number (e.g. `say .5`, `$x + .5i`).
        if (c == '.' && ascii::isdigit((unsigned char)peek(1))) {
            t = lexNumber(); t.spaceBefore = spaced; out.push_back(t); continue;
        }
        // A Unicode digit/numeral is NOT a number when it directly follows a bare
        // sigil (`$১০kinds`): that is an invalid numeric-start identifier and must
        // stay a parse error, not lex as `$` + 10.
        bool afterBareSigil = !spaced && !out.empty() && out.back().kind == Tok::Var &&
                              out.back().text.size() == 1 && strchr("$@%&", out.back().text[0]);
        long long nvN, nvD;
        // …and in a DECLARATION Raku names the two ways that goes wrong, rather
        // than leaving them as a generic "Confused": a numeral first character
        // is X::Syntax::Variable::Numeric ("Cannot declare a numeric variable"),
        // a leading COMBINING MARK is a malformed declarator. (Outside a
        // declaration both stay Confused, which is what Rakudo says there too.)
        if (afterBareSigil && (unsigned char)c >= 0x80 && out.size() >= 2) {
            const Token& decl = out[out.size() - 2];
            bool declaring = decl.kind == Tok::Ident &&
                             (decl.text == "my" || decl.text == "our" || decl.text == "has" ||
                              decl.text == "state" || decl.text == "anon");
            if (declaring) {
                char32_t cp = codepointHere();
                long long dN, dD;
                if (ndDigitValue(cp) >= 0 || unicodeNumeralValue(cp, dN, dD))
                    throw ParseError("Cannot declare a numeric variable", line_,
                                     "X::Syntax::Variable::Numeric", {{"what", "variable"}});
                if (uniGeneralCategory(cp)[0] == 'M')
                    throw ParseError("Malformed " + decl.text, line_,
                                     "X::Syntax::Malformed", {{"what", decl.text}});
            }
        }
        // Unicode ellipsis … (U+2026) is an alias for the sequence/yada operator `...`
        // (checked before the Unicode-letter dispatch, which would otherwise eat it).
        // …but not inside a `< … >` word list, where it is the character
        // (String::Utils' suite spells its shortened strings `<f…z fo…az>`
        // and asks their `.chars`; the alias made them three dots longer)
        if (!inAngle &&
            (unsigned char)c == 0xE2 && (unsigned char)peek(1) == 0x80 && (unsigned char)peek(2) == 0xA6) {
            advance(); advance(); advance();
            // …and it carries the exclusion markers exactly as `...` does:
            // `5^…0` is `5^...0`. A trailing `^` had been left for the term
            // scanner, which read `1…^3` as `1 ... ^3` — a range endpoint.
            std::string ell = "...";
            if (peek() == '^') { advance(); ell += '^'; }
            t = make(Tok::Op, ell);
        // Unicode operator spellings that are exactly an ASCII operator. Table
        // driven because there are a dozen of them and each hand-written byte
        // comparison below is four lines. The negated set relations map onto the
        // `!(op)` forms, which the generic negation handler already understands.
        // ∅ (U+2205) is a TERM — the empty Set — not an operator: `$bag ~~ ∅`
        // asks whether it is empty. Lexed as an identifier so the parser reads it
        // in term position like `pi`.
        } else if (inAngle && (unsigned char)c >= 0x80) {
            // Inside a word list a non-ASCII char is WORD material. Without
            // this the Unicode operator aliases below rewrote <÷ × −> into
            // / * - — the GUI::Wings calculator's op buttons carried ASCII
            // titles and matched none of their `when '÷'` arms. Collect the
            // word the same way the angle digit-run branch does, plus any
            // further multibyte runs.
            std::string w;
            while (!eof()) {
                unsigned char b = (unsigned char)peek();
                if (b >= 0x80) { for (int k = utf8Len(b); k > 0 && !eof(); k--) w += advance(); continue; }
                if (ascii::isalnum(b) || b == '_' || b == '.') w += advance();
                else break;
            }
            t = make(Tok::Ident, w);
        } else if ((unsigned char)c == 0xE2 && (unsigned char)peek(1) == 0x88 &&
                   (unsigned char)peek(2) == 0x85) {
            advance(); advance(); advance();
            t = make(Tok::Ident, "\xE2\x88\x85");
        } else if ((unsigned char)c >= 0x80 && uniOpAlias(codepointHere())) {
            const char* ascii = uniOpAlias(codepointHere());
            for (int k = utf8Len((unsigned char)c); k > 0; k--) advance();
            t = make(Tok::Op, ascii);
        // Unicode operator aliases → ASCII: ≤ ≥ ≠ (U+2264/5/0) and × ÷ (U+00D7/F7).
        } else if ((unsigned char)c == 0xE2 && (unsigned char)peek(1) == 0x89 &&
                   ((unsigned char)peek(2) == 0xA4 || (unsigned char)peek(2) == 0xA5 || (unsigned char)peek(2) == 0xA0)) {
            unsigned char b = (unsigned char)peek(2); advance(); advance(); advance();
            t = make(Tok::Op, b == 0xA4 ? "<=" : b == 0xA5 ? ">=" : "!=");
        } else if ((unsigned char)c == 0xC3 && ((unsigned char)peek(1) == 0x97 || (unsigned char)peek(1) == 0xB7)) {
            bool mul = (unsigned char)peek(1) == 0x97; advance(); advance();
            std::string op = mul ? "*" : "/";
            if (peek() == '=' && peek(1) != '=') { advance(); op += "="; } // ×= ÷= compound assign
            t = make(Tok::Op, op);
        } else if ((unsigned char)c == 0xE2 && (unsigned char)peek(1) == 0x88 &&
                   (unsigned char)peek(2) == 0x92) {
            // − (U+2212 minus sign) → -
            advance(); advance(); advance();
            std::string op = "-";
            if (peek() == '=' && peek(1) != '=') { advance(); op += "="; } // −= compound assign
            t = make(Tok::Op, op);
        } else if (!inAngle && !spaced && ascii::isdigit((unsigned char)c) && !out.empty() &&
                   out.back().kind == Tok::Op && out.back().text == ":" && [&] {
                       size_t k = 1;
                       while (ascii::isdigit((unsigned char)peek(k))) k++;
                       return isIdentStart(peek(k)) || unicodeLetterAt(k);
                   }()) {
            // `:0dimension` — a pair's `:` then digits then a name is the
            // name => the digits. The value is `\d+` and nothing more: no radix
            // prefix, no `_` separator, no exponent. Rakudo reads `:0xab` as
            // xab => 0, `:0e5` as e5 => 0 and `:1_000th` as _000th => 1, and
            // Math::NIntegrate passes `:0dimension` to a constructor, which the
            // `0d` decimal prefix had turned into a malformed radix number.
            std::string digits;
            while (ascii::isdigit((unsigned char)peek())) digits += advance();
            t = make(Tok::IntLit, digits);
            t.ival = std::strtoll(digits.c_str(), nullptr, 10);
        } else if (inAngle && ascii::isdigit((unsigned char)c)) {
            // inside `< … >` a digit-run is a WORD (`4_2`, `2_a`, `0o777`) — the
            // numeric/underscore validation of real literals must not fire; the
            // parser decides allomorph-ness from the final word text
            std::string w;
            while (!eof() && (ascii::isalnum((unsigned char)peek()) || peek() == '_' || peek() == '.'))
                w += advance();
            t = make(Tok::Ident, w);
        } else if (ascii::isdigit((unsigned char)c) ||
            (!afterBareSigil && (unsigned char)c >= 0x80 &&
             (ndDigitValue(codepointHere()) >= 0 || unicodeNumeralValue(codepointHere(), nvN, nvD)))) {
            t = lexNumber(); // ASCII digit, Unicode-Nd digit, or an Nl/No numeral
            // A COMBINING MARK tight against the digits makes a synthetic
            // numeral — `7̈` is one grapheme and not a number. Raku names it two
            // ways: inside a colon pair (`:7̈a`) it is a malformed radix number,
            // and anywhere else the grapheme itself is "not a valid number".
            if (!eof() && (unsigned char)peek() >= 0x80 &&
                uniGeneralCategory(codepointHere())[0] == 'M') {
                bool colonPair = !out.empty() && out.back().kind == Tok::Op &&
                                 out.back().text == ":" && !t.spaceBefore;
                if (colonPair)
                    throw ParseError("Malformed radix number", line_,
                                     "X::Syntax::Malformed", {{"what", "radix number"}});
                std::string mark; for (int k = utf8Len((unsigned char)peek()); k > 0; k--) mark += advance();
                throw ParseError("'" + t.text + mark + "' is not a valid number", line_,
                                 "X::Comp::AdHoc", {});
            }
        } else if (c == '\'' && !inAngle) {
            // `sub foo'($x)` — an apostrophe glued to a routine's NAME that does
            // not continue it (a letter must follow) leaves the declaration with
            // no signature or block: Rakudo reports the block missing
            if (!spaced && out.size() >= 2 && out.back().kind == Tok::Ident &&
                out[out.size() - 2].kind == Tok::Ident &&
                (out[out.size() - 2].text == "sub" || out[out.size() - 2].text == "method") &&
                !(pos_ + 1 < src_.size() && isIdentStart(src_[pos_ + 1])))
                throw ParseError("Missing block", line_, "X::Syntax::Missing", {{"what", "block"}});
            t = lexQuoted('\'');
        } else if (c == '"' && !inAngle && pos_ >= dquoteCloserAt_ && !out.empty() &&
                   (out.back().kind == Tok::IntLit || out.back().kind == Tok::NumLit ||
                    out.back().kind == Tok::StrLit || out.back().kind == Tok::StrInterp ||
                    out.back().kind == Tok::Var || out.back().kind == Tok::RParen ||
                    out.back().kind == Tok::RBracket)) {
            t = make(Tok::Op, "\"");
            advance();
        } else if (c == '"' && !inAngle) {
            t = lexQuoted('"');
        } else if (!userSigilOps_.empty() && userSigilOps_.find(c) != std::string::npos && !inAngle &&
                   // (not after `]`/`)`: `[+] @x` is a reduction over a variable)
                   ((!out.empty() && (out.back().kind == Tok::IntLit || out.back().kind == Tok::NumLit ||
                                      out.back().kind == Tok::StrLit || out.back().kind == Tok::StrInterp ||
                                      out.back().kind == Tok::Var)) ||
                    pos_ + 1 >= src_.size() || ascii::isspace((unsigned char)src_[pos_ + 1]))) {
            // a declared operator spelled with a sigil: after a term, or with
            // nothing a name could start with after it
            t = make(Tok::Op, std::string(1, c));
            advance();
        } else if (c == '$' || c == '@' || c == '%' || c == '&' || isIdentStart(c) || unicodeLetterHere()) {
            // '%' and '&' could be operators; treat as var only if followed by name/twigil
            if (c == '%' && !inAngle && (peek(1) == '-' || peek(1) == '+') && p5AssignAhead(2))
                throw ParseError("Unsupported use of %" + std::string(1, peek(1)) +
                                 " variable; in Raku please use the named captures directly",
                                 line_, "X::Syntax::Perl5Var", {});
            // A bare `%` in TERM position, with nothing but space after it, is the
            // anonymous empty Hash (`% .classify-list: …`) rather than modulo.
            // …and it need not be followed by a SPACE. In term position there is
            // no left operand, so a `%` there cannot be modulo whatever comes
            // next: `(% = %h)` parsed but `(%=%h)` did not, and neither did
            // `(%){$k}` or `my $h = %;`. Anything that cannot continue a
            // variable name ends the bare `%` term. (`7%3` is unaffected — after
            // a term we are in operator position and never reach this.)
            bool anonHash = c == '%' && !inAngle && regexContext(out) &&
                            (peek(1) == ' ' || peek(1) == '\t' || peek(1) == '=' ||
                             peek(1) == ')' || peek(1) == ';' || peek(1) == ',' ||
                             peek(1) == '}' || peek(1) == ']' || peek(1) == '\n' ||
                             peek(1) == '\0');
            // …except `[%]`, which is the MODULO reduction — the one place where a
            // `%` between a bracket pair is an operator and not the anonymous Hash.
            // (`[%] 13, 7, 4` read as a one-element array literal, so the numbers
            // became a statement of their own.)
            if (anonHash && peek(1) == ']' && !out.empty() && out.back().kind == Tok::LBracket)
                anonHash = false;
            // …nor is the `%` of the negation metaop `!%`, which is TIGHT against
            // its `!`. (Rakudo rejects `9 !% 0` by name — "multiplicative
            // operators are not iffy enough" — and cannot say that about a term.)
            if (anonHash && !spaced && !out.empty() &&
                out.back().kind == Tok::Op && out.back().text == "!")
                anonHash = false;
            // …a NON-ASCII letter starts a name just as much as an ASCII one:
            // `my &δy` lexed `&` as the operator, so the declaration became an
            // assignment to nothing ("Target is not assignable"). `$δ`, `@δs`
            // and `sub δf` were always fine — only the sigils that double as
            // operators reached this ASCII-only test.
            // `%%h` in TERM position is the hash CONTEXTUALIZER on `%h`, the same
            // reading `$$x` and `@@a` already get — those sigils never double as
            // an operator, so only `%` reached the table and lexed as divisibility.
            // (`$n %% 3` is operator position and never gets here.) PDF::Class's
            // roman numerals are read out with `%%Roman-Numerals{$r0}`, which
            // answered the empty string.
            bool hashContext = c == '%' && !inAngle && regexContext(out) && peek(1) == '%' &&
                               (isIdentStart(peek(2)) || unicodeLetterAt(2));
            // `%<foe>` in TERM position is the named capture `%($/<foe>)`, the
            // reading `$<foe>` and `@<foe>` already get. In OPERATOR position
            // the same spelling is modulo by an allomorph — Rakudo makes
            // `7 %<3>` a 1 — so the term test has to gate it.
            bool capHash = c == '%' && !inAngle && regexContext(out) && peek(1) == '<' &&
                           (isIdentStart(peek(2)) || unicodeLetterAt(2));
            if (!anonHash && !hashContext && !capHash && (c == '%' || c == '&') &&
                !inAngle && infixAfterTerm(out, spaced)) {
                t = lexOperator(true);
            } else if (!anonHash && !hashContext && !capHash && (c == '%' || c == '&') &&
                !(isIdentStart(peek(1)) || unicodeLetterAt(1) || peek(1) == '*' || peek(1) == '.' ||
                  peek(1) == '!' ||
                  // `%^a` is a placeholder hash; `1%^^1` is modulo then `^^`
                  (peek(1) == '^' && peek(2) != '^') ||
                  (peek(1) == ':' && peek(2) == ':') || // symbolic deref `%::($n)` / `&::($n)`
                  // `%:f` / `&:f` — the `:` twigil, a NAMED placeholder parameter,
                  // which names a variable just as `?`/`=`/`~` do
                  ((peek(1) == '?' || peek(1) == '=' || peek(1) == '~' || peek(1) == ':') &&
                   isIdentStart(peek(2))))) {
                t = lexOperator(prevIsClearTerm(out));
            } else if (isIdentStart(c) && !inAngle &&
                       !quoteBlockedHere(out, spaced, [&] {   // (a bracket tight after the word: `|qw[…]`)
                           size_t q = pos_;
                           while (q < src_.size() && ascii::isalpha((unsigned char)src_[q])) q++;
                           return q < src_.size() && (src_[q] == '[' || src_[q] == '<' || src_.compare(q, 2, "\xC2\xAB") == 0);
                       }()) &&
                       !declaredInfixWordAfterTerm(out) &&
                       (refreshTermNames(out), tryQuoteForm(t))) {
                // t set by tryQuoteForm
            } else {
                // …and a slang may claim the bareword: 三千 is a number under Slang::Kazu,
                // `pass?` an identifier under Slang::Piersing, λ a `sub` under Slang::Mosdef
                if (slangArmed() && c != '$' && c != '@' && c != '%' && c != '&' && trySlangWord(out, spaced)) continue;
                t = lexIdentOrVar();
            }
        // `(cont)`/`(elem)`/`(|)`… are INFIX set operators. Glued to a NAME, `(…)`
        // is an argument list instead: `.^isa(cont)` passes a sigilless `\cont`,
        // and lexing that as set-containment broke the whole file (AttrX::Mooish).
        // The exception is a metaop letter — `Z(|)`, `X(&)`, `R(-)` are written
        // tight — so a preceding bare Z/X/R still opens an operator.
        // …and after a routine declarator (`sub (|) {…}`, `sub f (|)`) the paren
        // opens a SIGNATURE whose one parameter is an anonymous capture
        } else if (c == '(' && (spaced || setOpFollows(out)) && !afterRoutineDeclarator(out) &&
                   trySetOp(t)) {
            // `!(elem)` — the negation metaop written tight on a parenthesized
            // set operator is ONE negated infix (the `(!elem)` spelling the
            // parser reads), not prefix-not on a term. Template6 writes
            // `* !(elem) $raw-words`.
            if (!spaced && !out.empty() && out.back().kind == Tok::Op && out.back().text == "!" &&
                (t.text == "(elem)" || t.text == "(cont)")) {   // others: the parser's `!` on any comparison
                t.text = "(!" + t.text.substr(1);
                t.spaceBefore = out.back().spaceBefore;
                out.pop_back();
            }
        }
        else if (c == '(') { advance(); t = make(Tok::LParen, "("); }
        else if (c == ')') { advance(); t = make(Tok::RParen, ")"); }
        else if (c == '{') { advance(); t = make(Tok::LBrace, "{"); }
        else if (c == '}') { advance(); t = make(Tok::RBrace, "}"); }
        else if (c == '[') { advance(); t = make(Tok::LBracket, "["); }
        else if (c == ']') { advance(); t = make(Tok::RBracket, "]"); }
        else if (c == ';') { advance(); t = make(Tok::Semicolon, ";"); }
        // `,=` is the assignment metaoperator over `infix:<,>`: `%h ,= 5 => 4`
        // is `%h = %h, 5 => 4`. It has to be ONE token — a `,` followed by an
        // `=` can be nothing else (Rakudo refuses the spaced `, =` outright:
        // "Preceding context expects a term, but found infix ="), and lexing
        // the two apart made `%h ,= …` a trailing-comma list assignment that
        // silently REPLACED the hash. Issue #85. `,==` and `,=>` are left to
        // split, so neither is swallowed by the two-character match.
        else if (c == ',' && peek(1) == '=' && peek(2) != '=' && peek(2) != '>') {
            advance(); advance(); t = make(Tok::Op, ",=");
        }
        else if (c == ',') { advance(); t = make(Tok::Comma, ","); }
        else if (c == '/' && !inAngle && guilleWords_ == 0 && peek(1) != '/' && peek(1) != '=' && regexContext(out) &&
                 pos_ < slashPrefixAt_ && // a `sub prefix:</>` above this point owns the slash
                 // `[/]` (and `[\/]`) is the division reduce metaop, not a regex
                 !(peek(1) == ']' && !out.empty() &&
                   (out.back().kind == Tok::LBracket ||
                    (out.back().kind == Tok::Op && out.back().text == "\\")))) {
            const int startLine = line_;
            advance(); // opening /
            std::string raw;
            char quote = 0;       // '...' / "..." protect an inner /
            int angle = 0, brack = 0; // <...> assertions/classes and [...] groups protect an inner /
            int brace = 0;            // {...} embedded code protects an inner / (e.g. `{ take $/.Str }`)
            int capture = 0;          // open `<(` match-capture markers
            bool inClass = false;     // inside `<[…]>`, EVERY bracket is a member
            while (!eof()) {
                char ch = peek();
                if (ch == '\\') { raw += advance(); if (!eof()) raw += advance(); continue; }
                if (quote) {
                    // `{ … }` in a "…" atom is code, whose strings may hold a `"`
                    if (quote == '"' && ch == '{') { raw += advance(); copyCodeBlock(raw); continue; }
                    if (ch == quote) quote = 0;
                    raw += advance(); continue;
                }
                if (brace > 0 && skipCodeCharClass(raw)) continue;
                // A CHARACTER CLASS holds characters, not structure: `<`, `>`, `{`,
                // `}` and `[` inside one are members and must not move any counter.
                // Pod::To::HTML writes `/<[ & < > " ' {   ]>/` — the lone `<` left
                // the angle depth stuck open and the lone `{` opened a code block
                // that never closed, so the closing `/` stayed shielded and the
                // scan ate 300 lines. Only `]` ends the class.
                if (inClass) {
                    if (ch == ']') {
                        inClass = false; brack--;
                        // …and the class's `<` closes at its `>` (or goes on with a
                        // `+`/`-` member or a comment): anything else is an unclosed
                        // `<-[W]*`, which the regex check refuses in Rakudo's words,
                        // not a `<` that hid the closing `/` to the end of the file (#254)
                        size_t k = 1;
                        while (peek(k) == ' ' || peek(k) == '\t' || peek(k) == '\n' || peek(k) == '\r') k++;
                        const char nx = peek(k);
                        if (angle > 0 && nx != '>' && nx != '+' && nx != '-' && nx != '#') angle--;
                    }
                    raw += advance();
                    continue;
                }
                // '...'/"..." protect an inner '/'. Inside a CHARACTER CLASS they are
                // literal characters instead — but a character class is `<[…]>`, so it
                // is angle AND bracket depth together. Testing bracket depth alone also
                // disabled quoting inside a plain `[ … ]` GROUP, where `'<'` is a quoted
                // literal: the `<` then bumped the angle counter, the closing `/` was
                // never found, and the whole statement failed to parse. (URI strips
                // wrapping brackets with `/^ \s* ['<' | '"'] /`.)
                //
                // A class is `inClass` now, handled above, so being inside `<…>` and
                // `[…]` at once no longer means a class: `<!before ['#']>` is a group
                // in an assertion, and treating its quote as a member let the `#`
                // start a comment that ate the closing `/`.
                if ((ch == '\'' || ch == '"') &&
                    !(ch == '\'' && (rxNameApostrophe(raw, peek(1)) ||
                                     (brace > 0 && codeNameApostrophe(raw, peek(1))))))
                    { quote = ch; raw += advance(); continue; }
                if ((unsigned char)ch >= 0x80 && skipUniQuote(raw)) continue;
                if (ch == '{') { brace++; raw += advance(); continue; }
                if (ch == '}' && brace > 0) { brace--; raw += advance(); continue; }
                if (brace > 0) { raw += advance(); continue; } // code block: consume raw
                // `@( … )` / `$( … )` interpolate CODE, and a `/` in it (`@( rx/\d+/ )`)
                // is that code's, not the closing delimiter: take the parens whole
                if ((ch == '@' || ch == '$') && peek(1) == '(') {
                    raw += advance(); raw += advance();
                    int depth = 1;
                    while (!eof() && depth > 0) {
                        char cc = peek();
                        if (cc == '(') depth++;
                        else if (cc == ')') depth--;
                        raw += advance();
                    }
                    continue;
                }
                // a `#` comment runs to the end of the line — a `/` inside it is
                // commentary, not the closing delimiter
                if (ch == '#') { skipRegexComment(raw); continue; }
                // `<(` and `)>` are the match-capture markers, not balanced <…> groups.
                // `)>` only closes a marker that actually opened: in `<at(0)>` the
                // `)>` is an argument list ending inside an assertion, and eating it
                // left the `<` unbalanced so the closing `/` was never found.
                if (ch == '<' && peek(1) == '(') { capture++; raw += advance(); raw += advance(); continue; }
                if (ch == ')' && peek(1) == '>' && capture > 0) { capture--; raw += advance(); raw += advance(); continue; }
                // `<<` / `>>` are word-boundary assertions, not angle groups — but
                // only at depth 0: in `<!after <[cd]>>` the two `>` close nested angles
                if (angle == 0 && ((ch == '<' && peek(1) == '<') || (ch == '>' && peek(1) == '>')))
                    { raw += advance(); raw += advance(); continue; }
                if (ch == '<') angle++;
                else if (ch == '>' && angle > 0) angle--;
                // Inside a CHARACTER CLASS a `[` is a literal member, not a nested
                // group — `<-[^$\\.*+?()[\]{}|]>` (ECMA262Regex's
                // pattern-character) left the class permanently open, so the scan
                // ran past the closing `/` and swallowed the rest of the file.
                // That is why its error surfaced 400 lines later at the last `}`.
                // A class opens `<[`, `<-[`, `<+[` (or `+[`/`-[` in a set
                // expression) and does not nest.
                else if (ch == '[') {
                    brack++;
                    // `<[`, `<-[`, `<+[` (and `+[`/`-[` in a set expression) open a
                    // CLASS; a bare `[` opens a group, which does nest.
                    if (rxClassOpener(raw)) inClass = true;
                }
                else if (ch == ']' && brack > 0) brack--;
                else if (ch == '/' && angle == 0 && brack == 0) break;
                raw += advance();
            }
            if (eof()) { // Rakudo reports a regex it cannot end as a GROUP of errors
                const std::string msg = "Couldn't find terminator / (corresponding / was at line " +
                                        std::to_string(startLine) + ")";
                ParseError e(msg, line_, "X::Comp::Group",
                             {{"panic", "X::Comp::AdHoc"}, {"panic-msg", "Unable to parse regex; couldn't find final '/'"}});
                e.atEof = true;
                throw e;
            }
            advance(); // closing /
            rejectP5RegexMods();
            t = make(Tok::RegexLit, raw);
        }
        else {
            t = lexOperator(prevIsClearTerm(out));
        }
        // bare `< … >` word-list tracking: enter in term context (never for the
        // `[<]` reduce metaop), nest on inner `<`, leave on a `>`-leading op;
        // a stray unclosed `<` must not poison the rest of the file, so any
        // brace or `;` bails out (word lists never span statements or blocks)
        if (t.kind == Tok::Op && !t.text.empty()) {
            if (angleWords_ == 0) {
                // tight `<>` in term position is the Perl 5 null-filehandle read —
                // but after a postfix dot it is the zen slice `$x.<>`, which is a
                // SUBSCRIPT, not a term, and the only reason a dot puts us in term
                // context at all is that `%h.<key>` is one too.
                if (t.text == "<" && peek() == '>' && angleTermContext(out) &&
                    !(!out.empty() && out.back().kind == Tok::Op &&
                      (out.back().text == "." || out.back().text == "?.")))
                {
                    // `sub infix:<> () {}` — an operator with no name at all
                    auto isCat = [](const std::string& w) {
                        return w == "infix" || w == "prefix" || w == "postfix" || w == "circumfix" ||
                               w == "postcircumfix" || w == "term" || w == "infix:" || w == "prefix:" ||
                               w == "postfix:" || w == "circumfix:" || w == "postcircumfix:" || w == "term:";
                    };
                    size_t n = out.size();
                    bool nullOp = (n >= 1 && out[n - 1].kind == Tok::Ident && isCat(out[n - 1].text)) ||
                                  (n >= 2 && out[n - 1].kind == Tok::Op && out[n - 1].text == ":" &&
                                   out[n - 2].kind == Tok::Ident && isCat(out[n - 2].text));
                    size_t ls = src_.rfind('\n', pos_ ? pos_ - 1 : 0);
                    ls = ls == std::string::npos ? 0 : ls + 1;
                    size_t le = src_.find('\n', pos_);
                    std::string pre = src_.substr(ls, pos_ + 1 - ls);
                    std::string post = pos_ + 1 < src_.size()
                        ? src_.substr(pos_ + 1, (le == std::string::npos ? src_.size() : le) - pos_ - 1) : std::string();
                    // `:name<>` — a colonpair whose value is the empty list: legal,
                    // but worth a worry (unless a lexical `no worries` is in force)
                    if (!nullOp && n >= 2 && out[n - 1].kind == Tok::Ident && !out[n - 1].spaceBefore &&
                        out[n - 2].kind == Tok::Op && out[n - 2].text == ":") {
                        bool quiet = false;
                        int depth = 0;
                        for (size_t k = n; k-- > 0 && !quiet; ) {
                            const Token& b = out[k];
                            if (b.kind == Tok::RBrace) depth++;
                            else if (b.kind == Tok::LBrace) { if (depth > 0) depth--; }
                            else if (depth == 0 && b.kind == Tok::Ident && b.text == "worries" &&
                                     k > 0 && out[k - 1].kind == Tok::Ident && out[k - 1].text == "no")
                                quiet = true;
                        }
                        if (!quiet) {
                            const std::string& key = out[n - 1].text;
                            std::cerr << "Potential difficulties:\n    Pair with <> really means an empty list, "
                                         "not null string; use :" << key << "('') to represent the null string,\n"
                                         "      or :" << key << "() to represent the empty list more accurately\n"
                                         "    at line " << line_ << "\n";
                        }
                        out.push_back(make(Tok::LParen, "("));
                        advance();              // the `>` (the `<` is already consumed)
                        t = make(Tok::RParen, ")");
                        out.push_back(t);
                        continue;
                    }
                    if (nullOp)
                        throw ParseError("Null operator is not allowed", line_, "X::Comp::Group",
                                         {{"panic", "X::Syntax::Extension::Null"},
                                          {"panic-msg", "Null operator is not allowed"},
                                          {"panic-pre", pre}, {"panic-post", post},
                                          {"worry", "Pair with <> really means an empty list, not null string; use "
                                                    ":('') to represent the null string,\n  or :() to represent the "
                                                    "empty list more accurately"}});
                    throw ParseError("Unsupported use of <>; in Raku please use "
                                     "lines() to read input, ('') for a null "
                                     "string or () for an empty list",
                                     line_, "X::Obsolete", {{"old", "<>"}});
                }
                // `:foo <3` — a SPACED `<` after a colonpair key is the infix
                // comparison (Rakudo: `(:foo) < 3`); only a glued one is its value
                bool spacedAfterPairKey = spaced && out.size() >= 2 && out.back().kind == Tok::Ident &&
                    !out.back().spaceBefore && out[out.size() - 2].kind == Tok::Op &&
                    out[out.size() - 2].text == ":" && !kTermAfterIdent.count(out.back().text);
                if (t.text == "<" && peek() != ']' && !spacedAfterPairKey &&
                    (angleTermContext(out) ||
                     // `self<key>` — a postcircumfix on the term `self`, never a
                     // comparison (Intl::LanguageTag's `method x (--> Type) { self<ms> }`)
                     // (`spaced` is the flag: t.spaceBefore is only stamped once
                     // the token is finished, further down)
                     (!spaced && !out.empty() && out.back().kind == Tok::Ident &&
                      out.back().text == "self") ||
                     // …and a subscript TIGHT on a variable is a word list too:
                     // `%exts<#csv>` (App::Rak's extension table) is the one key
                     // "#csv". Lexed as code, the `#` opened a comment that ran to
                     // the end of the line and took the closing `>` with it.
                     // `$between < 31` (a space) stays the comparison it is.
                     (!spaced && !out.empty() && out.back().kind == Tok::Var)))
                    { angleWords_++; angleLine_ = t.line; }
            } else {
                // inside a list: an exact `<` nests; a token LEADING with `>`
                // (`>`, `>=`, `>>`) or END-glued to one with no `<` inside
                // (`+>` from `infix:<+>`) closes. Mixed tokens (`<=>`, the
                // normalized hyper `<<+<<`) are content — neutral.
                if (t.text == "<") angleWords_++;
                else if (angleWords_ == 1 && !spaced && t.kind == Tok::Op &&
                         t.text.size() > 1 && src_[tokStart] == '>' &&
                         pos_ == tokStart + t.text.size()) {
                    // the OUTERMOST closer glued to the operator after it:
                    // `%h<a>==0` lexed `>=` + `=`, and no later split could put
                    // `==` back together (nor `===`, `=~=`, `=:=`, `==>`, `=>`).
                    // Emit the `>` alone and lex the rest afresh, after a term.
                    t.text = ">";
                    col_ -= (int)(pos_ - tokStart - 1);
                    pos_ = tokStart + 1;
                    angleWords_--;
                }
                else if (t.text[0] == '>' ||
                         (t.text.back() == '>' && t.text.find('<') == std::string::npos))
                    angleWords_--;
            }
        }
        // `<< … >>` and `« … »` in TERM position are word lists as well (the
        // interpolating kind; in operator position they are hyper operators).
        // Their words reach the parser as tokens like a `< … >` list's, and a
        // `/` among them is a word character: `<</foo /bar/baz>>` is two paths.
        // Read as code, `foo /bar/` was a listop and a regex argument, and the
        // list came back ("/foo", "barbaz") — Docker::File's VOLUME test.
        // (Glued to an operator before it, `-« @a` is a prefix HYPER; and a `;`
        // ends the statement, whatever was misread.)
        if (t.kind == Tok::Op && angleWords_ == 0) {
            if (guilleWords_ == 0 && (t.text == "<<" || t.text == "\xC2\xAB") && angleTermContext(out) &&
                !(spaced == false && !out.empty() && out.back().kind == Tok::Op))
                guilleClose_ = t.text == "<<" ? ">>" : "\xC2\xBB", guilleWords_ = 1;
            else if (guilleWords_ > 0 &&
                     // the closer, whole or ending a word's operator (`-c->>`
                     // lexed `->` and `>`, so its first `>` came glued to the arrow)
                     (t.text == guilleClose_ ||
                      (t.text.size() > guilleClose_.size() &&
                       t.text.compare(t.text.size() - guilleClose_.size(), guilleClose_.size(), guilleClose_) == 0) ||
                      (guilleClose_ == ">>" && t.text == ">" && !spaced && !out.empty() &&
                       out.back().kind == Tok::Op && !out.back().text.empty() && out.back().text.back() == '>')))
                guilleWords_ = 0;
        }
        else if (t.kind == Tok::Semicolon) guilleWords_ = 0;
        // (braces used to bail out of word mode here, as a net for a stray `<`.
        //  They are ordinary word characters — `< { } >` is two words — and the
        //  net is no longer needed: an unclosed `<` reports its own runaway at
        //  EOF, which is a better diagnostic than silently resuming.)
        // An operator spelled in Unicode arrives as its ASCII twin (`−` is `-`,
        // `×` is `*`, `≤` is `<=`, `…` is `...`). Keep the spelling it had: when
        // the parser later reads these tokens back as the WORDS of a `<…>` list
        // it could not know was one — `c <a−b>`, a listop and its argument, where
        // `<` might have been less-than — the words must be what was written.
        if (t.kind == Tok::Op && pos_ > tokStart && t.text2.empty()) {
            bool wide = false;
            for (size_t k = tokStart; k < pos_ && !wide; k++) wide = (unsigned char)src_[k] >= 0x80;
            if (wide) t.text2 = src_.substr(tokStart, pos_ - tokStart);
        }
        t.spaceBefore = spaced;
        // The meta-operator S (sequential) changes nothing in a one-threaded
        // run, and R twice turns back: `[S+]`, `3 RS- 1` and `RR-` are `+`,
        // `R-` and `-`. Only for a name of meta letters glued to an operator,
        // where an operator goes: spaced off on both sides after a term
        // (`3 RS- 1`), or alone inside `[ ]` / `[\ ]`, a reduction (`[S+]`).
        // A name S before anything else is the name: `S.^mro`, `<S>`, `S=>1`.
        auto metaLettersAsOp = [&]() {
            if (t.kind != Tok::Ident || t.text.size() > 4 || pos_ >= src_.size() || out.empty() ||
                angleWords_ != 0 || guilleWords_ != 0 ||
                t.text.find_first_not_of("RSXZ") != std::string::npos ||
                (t.text.find('S') == std::string::npos && t.text.find("RR") == std::string::npos) ||
                src_.compare(pos_, 2, "??") == 0)   // (`S??` stays, for the error to name)
                return false;
            size_t k = pos_;
            while (k < src_.size() && std::strchr("+-*/~%<>=!?^&|", src_[k]) && src_[k]) k++;
            if (k == pos_) return false;
            const size_t at = pos_ - t.text.size();
            const bool reduce = out.back().kind == Tok::LBracket ||
                (out.back().text == "\\" && out.size() > 1 && out[out.size() - 2].kind == Tok::LBracket);
            if (reduce) return k < src_.size() && src_[k] == ']';
            auto blank = [&](size_t i) { return i < src_.size() && (src_[i] == ' ' || src_[i] == '\t' || src_[i] == '\n'); };
            return at > 0 && blank(at - 1) && blank(k) && !regexContext(out);
        };
        if (metaLettersAsOp()) {
            std::string m;
            for (char ch : t.text) if (ch != 'S') m += ch;
            for (size_t k; (k = m.find("RR")) != std::string::npos;) m.erase(k, 2);
            if (m.empty()) continue;
            t.text = m;
        }
        out.push_back(std::move(t)); // t is dead after this (heredoc bookkeeping reads `out`)
        if (heredocPending_) { // a q:to/MARKER/ was just lexed
            pendingHeredocs_.emplace_back(heredocMarker_, out.size() - 1, heredocInterp_);
            pendingHeredocEsc_.push_back(heredocEscapes_);
            pendingHeredocFeats_.push_back(heredocFeats_);
            heredocMarker_.clear();
            heredocPending_ = false;
        }
    }
    // A bare `< … >` word list still open at end of input never got its `>`.
    // (A `;` is a legal WORD inside the list, so only end of file — or a brace,
    // handled above — can settle it.)
    if (angleWords_ > 0) runawayQuote("quote words", "'>'", angleLine_);
    // a heredoc opened on the last line (no newline after its marker line)
    // never got a body: say so instead of answering the empty string
    if (!pendingHeredocs_.empty()) {
        auto& [hm, hi, hx] = pendingHeredocs_.front();
        (void)hi; (void)hx;
        throw ParseError("Ending delimiter " + hm + " not found for heredoc", line_, true);
    }
    // conflict markers: one is the error; more are sorrows, the last the panic
    if (!vcsConflicts_.empty()) {
        const std::string m = "Found a version control conflict marker";
        if (vcsConflicts_.size() == 1)
            throw ParseError(m, vcsConflicts_[0], "X::Comp::AdHoc", {{"payload", m}});
        std::string all;
        for (size_t k = 0; k < vcsConflicts_.size(); k++) all += (k ? "\n" : "") + m;
        throw ParseError(all, vcsConflicts_.back(), "X::Comp::Group",
                         {{"sorrow", "X::Comp::AdHoc"}, {"sorrow-msg", m},
                          {"sorrow-line", std::to_string(vcsConflicts_[0])},
                          {"panic", "X::Comp::AdHoc"}, {"panic-msg", m},
                          {"panic-line", std::to_string(vcsConflicts_.back())}});
    }
    out.push_back(make(Tok::End, ""));
}

// ---- tolerant lexing (SLANG-PLAN §A) ---------------------------------------
// The whole unit is lexed before the parser starts, so a construct only a slang
// can read — `₃₆123` under Slang::NumberBase, 十二 under Slang::Kazu — used to
// end the lex, and with it the parse, before the `use` that would have armed
// the seam was ever reached. With tolerant_ set the lex stops at the construct
// instead and ends the stream with an End token that carries the error: the
// parser reaches the `use`, re-lexes the rest through the slang, and the error
// is never reported. A unit with no slang reports it from Parser::error,
// exactly as before. The errors are kept whole (type and attributes included),
// indexed from the token.
namespace {
thread_local std::vector<ParseError> g_storedLexErrors;
}

ParseError Lexer::storedLexError(size_t idx) {
    if (idx < g_storedLexErrors.size()) return g_storedLexErrors[idx];
    return ParseError("lexer error", 0);
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> out;
    // a token per 7.2 bytes of source over 700 test files and installed
    // modules, 3.7 in the densest; growing from empty moved every token about
    // twice, 12% of `-c` on a large program
    out.reserve(src_.size() / 4 + 16);
    // The unit's own `sub q` / `sub tr` / `sub s` beat the quote forms of those
    // names. One pass over the source, and only when the source mentions `sub`
    // at all; a name the Parser learns from an imported module is added by it.
    // (…and a role/class/grammar of such a name: `my role Q[&f]`)
    if (src_.find("sub") != std::string::npos || src_.find("role") != std::string::npos ||
        src_.find("class") != std::string::npos || src_.find("grammar") != std::string::npos)
        scanQuoteWordSubs(src_, notQuoteWords_);
    if (!tolerant_) { tokenizeImpl(out); aliasTypeNames(out); return out; }
    try { tokenizeImpl(out); }
    catch (ParseError& e) {
        g_storedLexErrors.push_back(e);
        Token end = make(Tok::End, "");
        end.line = e.line;
        end.flag = true;
        end.ival = (long long)(g_storedLexErrors.size() - 1);
        out.push_back(end);
    }
    aliasTypeNames(out);
    return out;
}

// NativeCall's `OpaquePointer` is another name for `Pointer` (in Rakudo the
// one is a constant bound to the other: `OpaquePointer === Pointer`), and the
// names a type is compared by downstream are spellings — so it is spelled
// `Pointer` from here on. Not after `.` or `!`, where it would name a method,
// nor after `method` / `sub` / … declaring a routine of that name.
// Compress::Zlib's `sub inflateBack(z_stream, Callable, OpaquePointer, …)`
// died "Invalid typename" whenever it was compiled from source.
void Lexer::aliasTypeNames(std::vector<Token>& out) {
    if (src_.find("OpaquePointer") == std::string::npos) return;
    for (size_t i = 0; i < out.size(); i++) {
        Token& t = out[i];
        if (t.kind != Tok::Ident || t.text != "OpaquePointer") continue;
        if (i > 0 && out[i - 1].kind == Tok::Op && !out[i - 1].text.empty() &&
            (out[i - 1].text[0] == '.' || out[i - 1].text == "!")) continue;
        // …nor where a routine of that name is declared
        if (i > 0 && out[i - 1].kind == Tok::Ident) {
            const std::string& d = out[i - 1].text;
            if (d == "method" || d == "submethod" || d == "sub" || d == "token" || d == "rule" || d == "regex")
                continue;
        }
        t.text = "Pointer";
    }
}

void Lexer::processHeredocs(std::vector<Token>& out) {
    advance(); // consume the newline ending the marker line
    // an interpolating heredoc whose marker line then closes blocks it was
    // opened inside: its body belongs that many scopes out
    for (auto& [marker, idx, interp] : pendingHeredocs_) {
        if (!interp || idx >= out.size()) continue;
        int depth = 0, minDepth = 0;
        for (size_t k = idx + 1; k < out.size(); k++) {
            if (out[k].kind == Tok::LBrace) depth++;
            else if (out[k].kind == Tok::RBrace) { depth--; if (depth < minDepth) minDepth = depth; }
        }
        out[idx].outerScopes = -minDepth;
    }
    for (auto& [marker, idx, interp] : pendingHeredocs_) {
        std::vector<std::string> lines;
        std::string closeIndent;
        bool found = false;
        while (!eof()) {
            std::string line;
            while (!eof() && peek() != '\n') line += advance();
            if (!eof()) advance(); // newline
            // A CRLF source leaves the terminator line ending in '\r'; strip it
            // for the marker comparison (and off the body line below), or
            // `TEXT\r` never equals `TEXT` and the heredoc "runs away" to EOF
            // (Text::Markdown ships its tests with CRLF line endings).
            if (!line.empty() && line.back() == '\r') line.pop_back();
            // trimmed comparison to the marker
            size_t a = line.find_first_not_of(" \t");
            std::string trimmed = (a == std::string::npos) ? "" : line.substr(a);
            size_t b = trimmed.find_last_not_of(" \t");
            if (b != std::string::npos) trimmed = trimmed.substr(0, b + 1);
            if (trimmed == marker) { closeIndent = (a == std::string::npos) ? "" : line.substr(0, a); found = true; break; }
            lines.push_back(line);
        }
        if (!found) // runaway heredoc: the terminator never appears before EOF
            // atEof: the body simply hasn't been typed yet, so the REPL keeps
            // prompting instead of erroring on a half-entered heredoc.
            throw ParseError("Ending delimiter " + marker + " not found for heredoc", line_, true);
        // dedent by the closing marker's indentation
        std::string body;
        // Indentation is measured in COLUMNS, a tab reaching the next multiple
        // of $?TABSTOP (8): a marker under two tabs dedents `        \tline`
        // and `\t        line` alike, and a tab straddling the cut leaves the
        // columns past it as spaces. (Only reached when a tab is involved —
        // a spaces-only mismatch keeps the line as it was.)
        auto tabCols = [](const std::string& ws) {
            int c = 0;
            for (char ch : ws) c = ch == '\t' ? (c / 8 + 1) * 8 : c + 1;
            return c;
        };
        const int wantCols = tabCols(closeIndent);
        for (size_t i = 0; i < lines.size(); i++) {
            std::string ln = lines[i];
            if (!closeIndent.empty() && ln.compare(0, closeIndent.size(), closeIndent) == 0)
                ln = ln.substr(closeIndent.size());
            else if (!closeIndent.empty()) {
                size_t k = 0;
                while (k < ln.size() && (ln[k] == ' ' || ln[k] == '\t')) k++;
                if (closeIndent.find('\t') != std::string::npos || ln.substr(0, k).find('\t') != std::string::npos) {
                    int c = 0; size_t j = 0;
                    std::string lead;
                    while (j < k && c < wantCols) {
                        int nc = ln[j] == '\t' ? (c / 8 + 1) * 8 : c + 1;
                        if (nc > wantCols) { lead = std::string(nc - wantCols, ' '); j++; break; }
                        c = nc; j++;
                    }
                    ln = lead + ln.substr(j);
                }
            }
            body += ln;
            body += "\n";
        }
        out[idx].text = body;
        out[idx].heredoc = true;
    }
    // `q:to/…/` unescapes `\\` to one backslash. That is the whole set: a
    // heredoc has no quote DELIMITER to escape, so Rakudo leaves `\'` alone here
    // even though `q'…'` would take it. (`Q:to` unescapes nothing; `qq:to`
    // interpolates and the parser handles it.)
    for (size_t k = 0; k < pendingHeredocs_.size() && k < pendingHeredocEsc_.size(); k++) {
        if (!pendingHeredocEsc_[k]) continue;
        size_t idx3 = std::get<1>(pendingHeredocs_[k]);
        const std::string& in = out[idx3].text;
        std::string esc;
        esc.reserve(in.size());
        for (size_t i = 0; i < in.size(); i++) {
            if (in[i] == '\\' && i + 1 < in.size() && in[i + 1] == '\\') { esc += in[++i]; continue; }
            esc += in[i];
        }
        out[idx3].text = esc;
    }
    pendingHeredocEsc_.clear();
    for (size_t k = 0; k < pendingHeredocs_.size() && k < pendingHeredocFeats_.size(); k++) {
        if (pendingHeredocFeats_[k].empty()) continue;
        size_t idx2 = std::get<1>(pendingHeredocs_[k]);
        out[idx2].text = "\x02" + pendingHeredocFeats_[k] + "\x02" + out[idx2].text;
    }
    pendingHeredocFeats_.clear();
    pendingHeredocs_.clear();
}

// ---- SLANG-PLAN §B: the seams ---------------------------------------------
// A `use Slang::X` armed these (Parser::activateSlang re-lexes the unit with
// slang_ set). At a token start the slang's own token is RUN at pos_, and the
// longer of it and the built-in token wins — Rakudo's longest-token rule, a tie
// going to the slang as the more-derived declaration. What replaces the span
// is what the slang's action made, deparsed: `0rXIV` becomes `14`,
// `2023-01-13` becomes `"2023-01-13".Date`. Nothing about roman numerals or
// dates is known here; the slang defines both the syntax and the value.

bool Lexer::slangTry(std::vector<Token>& out, bool spaced, const char* which, size_t builtinEnd) {
    size_t end = 0;
    std::string repl;
    try {
        if (!slang_->tryMatch(which, src_, pos_, end, repl)) return false;
    } catch (ParseError& e) {
        if (e.line == 0) throw ParseError(e.what(), line_); // the slang's own code died mid-match: say where
        throw;
    }
    const std::string w = which;
    // An `identifier` that merely ties the built-in bareword would re-emit the
    // same text and skip the built-in path's own post-processing; only a longer
    // one (`pass?`, `x₁`) is the slang's to claim.
    if (end <= pos_ || end < builtinEnd || (w == "identifier" && end == builtinEnd)) return false;
    if (w == "number" || w == "value") slangEmitSource(out, spaced, end, repl);
    else if (w == "identifier" || w == "routine-declarator") slangEmitToken(out, spaced, end, Tok::Ident, repl, false);
    else if (w == "sigilless-variable") slangEmitToken(out, spaced, end, Tok::Ident, repl, /*flag=*/true);
    else if (w == "pointy-block-starter")
        slangEmitToken(out, spaced, end, Tok::Op, (repl == "<->" || repl == "\xE2\x86\x94") ? "<->" : "->", false);
    else return false;
    return true;
}

bool Lexer::trySlangLiteral(std::vector<Token>& out, bool spaced) {
    const SlangSeams& s = *slang_;
    const unsigned char uc = (unsigned char)peek();
    long long nvN, nvD;
    const bool digit = ascii::isdigit(uc);
    // What the built-in lexer would do here decides which seams apply. A CJK
    // numeral (十, Slang::Kazu) is a LETTER that carries a numeric value, and the
    // built-in lexer sends it down the number path — so must this.
    const bool numeral = !digit && uc >= 0x80 &&
        (ndDigitValue(codepointHere()) >= 0 || unicodeNumeralValue(codepointHere(), nvN, nvD));
    if (!digit && !numeral && (isIdentStart((char)uc) || unicodeLetterHere())) return false; // a bareword: trySlangWord, after the quote forms
    const bool other = uc >= 0x80 && !numeral;   // a codepoint the built-in lexer has no token for (👍, →)
    if (!(digit || numeral || other)) return false;
    const size_t builtin = (digit || numeral) ? slangNumberExtent() : 0;
    if (s.number && slangTry(out, spaced, "number", builtin)) return true;
    if (s.value && slangTry(out, spaced, "value", builtin)) return true;
    if (other && s.sigilless && slangTry(out, spaced, "sigilless-variable", 0)) return true;
    if (other && s.pointy && slangTry(out, spaced, "pointy-block-starter", 0)) return true;
    return false;
}

bool Lexer::trySlangWord(std::vector<Token>& out, bool spaced) {
    const SlangSeams& s = *slang_;
    if (!(s.number || s.value || s.identifier || s.pointy || s.declarator || s.sigilless)) return false;
    const size_t builtin = slangIdentExtent();
    if (s.number && slangTry(out, spaced, "number", builtin)) return true;               // 三千 (Slang::Kazu), FF₁₆
    if (s.value && slangTry(out, spaced, "value", builtin)) return true;
    // Slang::Emoji's 👍: the built-in lexer reads some symbol codepoints as an
    // identifier start. When Unicode says the first codepoint is no letter, the
    // slang's sigilless-variable claims it — flagged, so the parser reads a TERM
    // (never a call, never auto-quoted before `=>`). A real identifier (Slang::
    // Nogil's `my a`) is not flagged: `a => 1` still auto-quotes, as in Rakudo.
    if (s.sigilless && (unsigned char)peek() >= 0x80 && uniGeneralCategory(codepointHere())[0] != 'L' &&
        slangTry(out, spaced, "sigilless-variable", builtin)) return true;
    if (s.pointy && slangTry(out, spaced, "pointy-block-starter", builtin)) return true;  // λ (Slang::Lambda)
    if (s.declarator && slangTry(out, spaced, "routine-declarator", builtin)) return true; // lambda, def (Slang::Mosdef)
    if (s.identifier && slangTry(out, spaced, "identifier", builtin)) return true;        // pass?, foo₄
    return false;
}

void Lexer::slangExtendVarName(std::string& name, size_t nameStart) {
    size_t end = 0;
    std::string repl;
    try {
        if (!slang_->tryMatch("identifier", src_, nameStart, end, repl)) return;
    } catch (ParseError& e) {
        if (e.line == 0) throw ParseError(e.what(), line_);
        throw;
    }
    if (end <= pos_) return;   // no longer than what the built-in read
    const size_t prefix = name.size() - (pos_ - nameStart);   // the sigil, and a twigil
    name = name.substr(0, prefix) + src_.substr(nameStart, end - nameStart);
    while (pos_ < end) advance();
}

size_t Lexer::slangIdentExtent() {
    const size_t sp = pos_;
    const int sl = line_, sc = col_;
    if (unicodeLetterHere()) { for (int n = utf8Len((unsigned char)peek()); n > 0 && !eof(); n--) advance(); }
    else if (isIdentStart(peek())) advance();
    else return 0;
    std::string scratch;
    consumeIdentChars(scratch);
    while (rakuIdentJoins(peek(), peek(1))) { advance(); consumeIdentChars(scratch); }
    while (peek() == ':' && peek(1) == ':' && (isIdentStart(peek(2)) || unicodeLetterAt(2))) {
        advance(); advance(); consumeIdentChars(scratch);
    }
    const size_t end = pos_;
    pos_ = sp; line_ = sl; col_ = sc;
    return end;
}

size_t Lexer::slangNumberExtent() {
    const size_t sp = pos_;
    const int sl = line_, sc = col_;
    size_t end = 0;
    probing_ = true;
    try { lexNumber(); end = pos_; } catch (ParseError&) { end = 0; }
    probing_ = false;
    pos_ = sp; line_ = sl; col_ = sc;
    return end;
}

void Lexer::slangEmitSource(std::vector<Token>& out, bool spaced, size_t end, const std::string& repl) {
    const int ln = line_, cl = col_;
    Lexer sub(repl);
    std::vector<Token> ts = sub.tokenize();
    while (pos_ < end) advance();
    bool first = true;
    for (Token& t : ts) {
        if (t.kind == Tok::End) break;
        t.line = ln; t.col = cl; t.off = pos_;   // every replacement token ends where the span does
        if (first) { t.spaceBefore = spaced; first = false; }
        out.push_back(t);
    }
}

void Lexer::slangEmitToken(std::vector<Token>& out, bool spaced, size_t end, Tok kind,
                           const std::string& text, bool flag) {
    const int ln = line_, cl = col_;
    while (pos_ < end) advance();
    Token t = make(kind, text);
    t.line = ln; t.col = cl;
    t.spaceBefore = spaced;
    t.flag = flag;
    out.push_back(t);
}

// Whether `t`, a part of the word-list Complex `word`, reads as val() reads it
// (`im`: 0 the real part, 1 the imaginary one, 2 an imaginary one alone).
// strtod takes any `inf` or `nan`; a part without a digit is a number only as
// Inf or NaN, an imaginary one only before `\i`, and an imaginary NaN only
// alone: `<0+NaNi>`, `<1+NaN\i>` and `<inf+1i>` are words, as in Rakudo.
bool complexWordPart(const std::string& t, int im, const std::string& word) {
    if (t.find_first_of("0123456789") != std::string::npos) return true;
    const bool backslashI = word.size() > 2 && word.compare(word.size() - 2, 2, "\\i") == 0;
    if (t == "NaN") return im == 0 || (im == 2 && backslashI);
    return (t == "Inf" || t == "+Inf" || t == "-Inf") && (im == 0 || backslashI);
}

} // namespace rakupp
