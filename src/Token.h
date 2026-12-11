#pragma once
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace rakupp {

enum class Tok {
    End,
    // literals
    IntLit,
    NumLit,
    StrLit,        // single-quoted, no interpolation
    VersionLit,    // v1.2.3 / v6.* / v1.2+ — text holds the version WITHOUT the 'v'
    StrInterp,     // double-quoted, interpolation
    RegexLit,      // / / , m// , rx//  -> text = pattern (adverbs prepended)
    SubstLit,      // s///  -> text = pattern, text2 = replacement
    QwList,        // qw<...> / Qw<...> / qqw<...>  -> text = raw content (split on whitespace)
    // identifiers / names
    Ident,         // bareword / sub name / method name
    Var,           // sigil-prefixed variable: $x @a %h &f
    // punctuation
    LParen, RParen,
    LBrace, RBrace,
    LBracket, RBracket,
    Semicolon,
    Comma,
    FatArrow,      // =>
    // operators (text captured in `text`)
    Op,
    // keywords are returned as Ident; the parser decides
};

struct Token {
    Tok kind = Tok::End;
    std::string text;   // raw text / identifier / operator spelling
    std::string text2;  // SubstLit replacement; RegexLit adverb flags
    // for StrInterp the text holds the raw inner content (escapes unprocessed)
    long long ival = 0;
    double nval = 0;
    int line = 0;
    int col = 0;
    // Byte offset just PAST this token in THE STRING THE LEXER TOKENIZED, which
    // is not always the string its caller handed over: the constructor rewrites
    // roast's fudge directives first (`#?rakudo skip …` puts a `skip(…)` call in
    // front of the statement it guards and comments that statement out; `todo`
    // rewrites the directive line itself). That rewrite keeps one line in for
    // one line out, so `line` survives it — but it does not keep bytes, and from
    // the first directive on an offset taken here no longer indexes the caller's
    // own copy of the source. Construct the Lexer with `honourFudge` false to
    // get offsets into the source AS PASSED; that is what `--fmt` needs, and
    // without it rule R5 in Fmt.cpp silently stopped spacing commas for the rest
    // of such a file.
    //
    // Otherwise it is stamped where the token is BUILT, which is exact for all
    // but a few look-ahead call sites that construct their tokens once the
    // construct is wholly consumed — `tryRuleDecl` stamps the `regex` keyword
    // and the rule's name with the end of the body, and a couple of allomorph
    // and radix forms do the same. Measured over 60 roast files: 20 of 23,305
    // tokens whose text is literal source. Unlike `col`, which is for
    // diagnostics and runs ahead of the token it belongs to.
    size_t off = 0;
    bool spaceBefore = false; // whitespace/comment preceded this token
    bool flag = false;        // SubstLit: non-mutating S/// (returns new string, leaves $_ intact)
    // a heredoc whose marker line closes blocks after its opener: how many
    // (the body's names are declared that many scopes out — see VarExpr)
    int outerScopes = 0;
    bool heredoc = false;     // a heredoc: its body starts on the line AFTER `line`, the opener's
};

// A pass over the token stream between the Lexer and the Parser. Its one user
// is P1-L10N's localized parse (`.AST("DE")` reads GERMAN keywords), and it
// lives here rather than beside that code because this is the only place the
// shape means anything: our lexer returns every keyword as a plain `Tok::Ident`
// and lets the parser decide, which is exactly why a whole localized language
// is a rewrite of some token texts and nothing else.
using TokenXform = std::function<void(std::vector<Token>&)>;
// …and the other direction, `.DEPARSE("DE")`: the localized spelling of one
// keyword, asked as Rakudo's deparser asks its `xsyn` method — a category
// (`block`, `scope`, `core`, …) and the English word.
using DeparseXsyn = std::function<std::string(const std::string& prefix, const std::string& key)>;

// RAKUDO_POD_DECL_BLOCK_USER_FORMAT, set to a true string (anything but the
// empty one and "0", as Rakudo's own test of it goes): a LEADING declarator
// block (`#| …`, `#|( … )`) keeps the text as its author laid it out — the
// lines apart, their spacing as written — where it is otherwise folded into
// one line of single-spaced words. Read where the source is read, as Rakudo
// reads it when it compiles. A trailing block is folded either way.
inline bool declPodUserFormat() {
    const char* e = std::getenv("RAKUDO_POD_DECL_BLOCK_USER_FORMAT");
    return e && *e && !(e[0] == '0' && !e[1]);
}

} // namespace rakupp
