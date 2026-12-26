// The parser's side of PACKAGE SYMBOLS: `Foo::<$x>` with an adverb or a
// slice, `Foo::<$x>:exists`, the tags of an `is export(:a :b)` trait, and what
// a module's text declares for the file that uses it. Split out of Parser.cpp, whose size it was; it
// rides the same `parse` archive (CMakeLists.txt).
#include "AsciiCtype.h"
#include "Parser.h"
#include "Lexer.h"
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

size_t readOpName(const std::string& src, size_t open, std::string& name);   // OperatorNames.cpp
bool isWordInfixName(std::string_view n);

// `Foo::<$x>:exists` / `:!exists` asks the package's table for `qual`, not the
// autovivifying read (O31: the adverb went to the enclosing call). Null: none.
ExprPtr Parser::pkgExistsAdverb(const std::string& qual) {
    const bool neg = isOp(":") && !cur().spaceBefore && peek().kind == Tok::Op && peek().text == "!" &&
                     peek(2).kind == Tok::Ident && peek(2).text == "exists";
    if (!(isOp(":") && !cur().spaceBefore && (neg || (peek().kind == Tok::Ident && peek().text == "exists"))))
        return nullptr;
    advance(); if (neg) advance(); advance();   // ':' '!' exists
    auto c = std::make_unique<Call>();
    c->name = "__sym-exists";
    c->args.push_back(std::make_unique<StrLit>(qual));
    c->args.push_back(std::make_unique<IntLit>(0));
    c->args.push_back(std::make_unique<StrLit>("PKG"));
    if (!neg) return c;
    auto no = std::make_unique<Unary>();
    no->op = "!";
    no->operand = std::move(c);
    return no;
}

// `Foo::<…>` as a SLICE, or with any adverb but `:exists` (`Foo::<$x>:p`,
// `:kv`, `:delete`): a subscript of the package's Stash, as `Foo::{…}` is,
// for the postfix that follows to put its adverb on. As one slot the `:p`
// was a Pair of its own after it (#202). Null: neither.
ExprPtr Parser::pkgStashSubscript(const std::string& pkg, const std::vector<std::string>& words) {
    const bool adverb = isOp(":") && !cur().spaceBefore &&
        ((peek().kind == Tok::Ident && peek().text != "exists") ||
         (peek().kind == Tok::Op && peek().text == "!" && peek(2).kind == Tok::Ident && peek(2).text != "exists"));
    if (words.size() < 2 && !adverb) return nullptr;
    auto who = std::make_unique<MethodCall>();
    who->inv = std::make_unique<NameTerm>(pkg);
    who->method = "WHO";
    auto ix = std::make_unique<Index>();
    ix->base = std::move(who);
    ix->isHash = true;
    ix->angleKey = true;
    if (words.size() == 1) ix->index = std::make_unique<StrLit>(words[0]);
    else {
        auto al = std::make_unique<ArrayLit>();
        for (auto& w : words) al->items.push_back(std::make_unique<StrLit>(w));
        ix->index = std::move(al);
    }
    return ix;
}

// `is export(:a, :b)` — the tags, read from the `(` through its `)`. A value
// on a tag (`:a<x>`) is skipped; the tag is its name. No `(`: no tags, which
// means DEFAULT.
std::vector<std::string> Parser::readExportTags() {
    std::vector<std::string> tags;
    if (!isKind(Tok::LParen) || cur().spaceBefore) return tags;
    int d = 0;
    do {
        if (isKind(Tok::LParen)) d++;
        else if (isKind(Tok::RParen)) d--;
        else if (d == 1 && isOp(":") && peek().kind == Tok::Ident) {
            advance();
            tags.push_back(advance().text);
            continue;
        }
        advance();
    } while (d > 0 && !isKind(Tok::End));
    return tags;
}
void Parser::takeExportTrait(VarExpr* ve) {
    if (lastIsExport_) { ve->dm().declExport = true; ve->dm().exportTags = std::move(lastExportTags_); }
    lastIsExport_ = false;
    lastExportTags_.clear();
}

// `::?CLASS` / `::?ROLE` at cur() as a TYPE (`my ::?CLASS:U $c`, `has
// ::?CLASS $.x`, `returns ::?CLASS`, `subset S of ::?ROLE:D`): consumed, and
// `out` is the innermost role for ROLE, the innermost type for CLASS, or
// `none` outside every type. False, with nothing consumed, when it is not here.
bool Parser::enclosingTypeHere(std::string& out, const char* none) {
    if (!(isOp("::") && peek().kind == Tok::Op && peek().text == "?" && peek(2).kind == Tok::Ident)) return false;
    advance(); advance();                                   // :: ?
    const bool role = advance().text == "ROLE";             // CLASS / ROLE
    out = role && !enclosingRoleName().empty() ? enclosingRoleName()
        : typeStack_.empty() ? std::string(none) : typeStack_.back();
    return true;
}

// `CALLERS::('$_')`, `M::('$q')`: a package name, then a parenthesized name
// to look up in it, at run time — `::("M::" ~ EXPR)`, which it called a sub
// `M::` (rakudo#2639). CALLER and CALLERS take the `<…>` forms' node, so a
// pseudo-package's head is resolved as `CALLERS::<$_>` resolves it.
ExprPtr Parser::parsePkgNameLookup() {
    const std::string pk = advance().text;   // NAME::
    advance();                               // (
    ExprPtr name = parseExpression();
    expectKind(Tok::RParen, "expected ')' after ::(");
    auto sr = std::make_unique<SymbolicRef>();
    if (pk == "CALLER::" || pk == "CALLERS::") {
        sr->pkg = pk.substr(0, pk.size() - 2);
        sr->nameExpr = std::move(name);
        return sr;
    }
    auto cat = std::make_unique<Binary>();
    cat->op = "~";
    cat->lhs = std::make_unique<StrLit>(pk);
    cat->rhs = std::move(name);
    sr->nameExpr = std::move(cat);
    return sr;
}

// `FIRST($_ * 10)`, `ENTER(1)`, `eager(1..3)`: a phaser's or a statement
// prefix's name with a TIGHT paren is a CALL, as in Rakudo, of a routine
// nothing declares (cur() is the name) — the setting has no `&eager` or `&try`.
// It ran the phaser or the prefix over the parenthesized expression (#304).
void Parser::refusePhaserCall(const std::string& name) {
    static const std::set<std::string> kPhasers = {"INIT", "BEGIN", "CHECK", "ENTER", "FIRST", "END", "LEAVE",
        "NEXT", "LAST", "KEEP", "UNDO", "PRE", "POST", "CATCH", "CONTROL", "QUIT", "CLOSE",
        "eager", "lazy", "hyper", "race", "sink", "quietly", "once", "do", "try", "gather", "start",
        "react", "supply"};
    if (!kPhasers.count(name) || peek().kind != Tok::LParen || peek().spaceBefore || kwCallHere(name) ||
        declaredSubNames_.count(name) || importsModules_) return;
    throw ParseError("Undeclared routine:\n    " + name + " used at line " + std::to_string(cur().line), cur().line,
                     "X::Undeclared::Symbols", {});
}

// `method z { $^a }` — a method with no signature of its own may not take
// placeholders, as in Rakudo (rakudo#2320); a block inside it (`{ $^a }`) has
// its own. Tokens from the body's `{` (bodyAt) to here.
void Parser::refuseMethodPlaceholders(size_t bodyAt, const std::string& name) {
    int depth = 0;
    for (size_t k = bodyAt; k < pos_ && k < toks_.size(); k++) {
        const Token& t = toks_[k];
        if (t.kind == Tok::LBrace) depth++;
        else if (t.kind == Tok::RBrace) depth--;
        else if (depth == 1 && t.kind == Tok::Var && t.text.size() > 2 && t.text[1] == '^' &&
                 (ascii::isalpha((unsigned char)t.text[2]) || t.text[2] == '_'))
            throw ParseError("Placeholder variables (eg. " + t.text + ") cannot be used in a method.\n"
                             "Please specify an explicit signature, like method " + name + " (" + t.text.substr(0, 1) +
                             t.text.substr(2) + ") { ... }", t.line, "X::AdHoc", {});
    }
}

// `use v6…`: the revisions and modifiers Rakudo 2026.09 has a compiler for.
// 6.c and 6.d stand alone (6.d may still say PREVIEW), and 6.e is a preview,
// so it needs `.PREVIEW` (or `.*`): a bare `use v6.e` is X::Language::ModRequired
// (rakudo#2783), where it was taken as 6.e. Any other revision, modifier or
// language is X::Language::Unsupported. `version` is spelled as written, `v6.e`.
void checkLangVersion(const std::string& version, int line) {
    auto unsupported = [&] {
        throw ParseError("No compiler available for Raku " + version, line, "X::Language::Unsupported",
                         {{"version", version}});
    };
    size_t i = 1;   // past the `v`
    while (i < version.size() && ascii::isdigit((unsigned char)version[i])) i++;
    if (version.substr(1, i - 1) != "6") unsupported();
    if (i < version.size() && version[i] == '.') i++;
    if (i >= version.size() || version[i] == '*') return;   // `v6`, `v6.*`
    const char rev = version[i++];
    std::vector<std::string> mods;
    while (i < version.size()) {
        if (version[i] == '.') { i++; continue; }
        size_t j = version.find('.', i);
        mods.push_back(version.substr(i, j == std::string::npos ? std::string::npos : j - i));
        i = j == std::string::npos ? version.size() : j;
    }
    if (rev != 'c' && rev != 'd' && rev != 'e') unsupported();
    if (mods.size() > 1 || (mods.size() == 1 && mods[0] != "*" && !(mods[0] == "PREVIEW" && rev != 'c'))) unsupported();
    if (rev == 'e' && mods.empty())
        throw ParseError("Raku " + version + " requires PREVIEW modifier", line, "X::Language::ModRequired",
                         {{"version", version}, {"modifier", "PREVIEW"}});
}

// What a module's text declares that a file using it must know while it is
// parsed: the answer to every question that is about the text alone. What an
// importing file makes of it (its operator table, what it has noted already,
// whether it must be lexed again) is takeModule's, and is worked out per file.
std::shared_ptr<const ModuleScan> Parser::readModuleText(const std::string& src) {
    auto m = std::make_shared<ModuleScan>();
    // A module that declares `sub div` / `sub min` exports a name this file will
    // otherwise read as the OPERATOR at term position, and `div "txt"` then binds
    // to nothing. The name has to be known while this file is parsed, the same
    // reason the operators just below are read off the source; a declaration is
    // `sub NAME` with NAME word-infix-shaped, optionally behind multi/proto/only.
    Lexer::scanDeclaredSubNames(src, [&](const std::string& n, size_t at, size_t) {
        if (isWordInfixName(n)) m->wordInfixSubs.push_back(n);
        // `Foo { … }` (#198) — a `sub`, not the `class Generic` the scan reports too
        if (!n.empty() && ascii::isupper((unsigned char)n[0]) && src.compare(at, 3, "sub") == 0) m->capSubs.push_back(n);
        if (src.compare(at, 3, "sub") == 0) m->subs.push_back(n);
        // …and that class, role or grammar is a TYPE here, by its whole name:
        // `for Cro::Iri -> $p { … }` read Cro::Iri as a routine claiming the block
        if (src.compare(at, 3, "sub") != 0) {
            size_t b = at, e;
            while (b < src.size() && !ascii::isspace((unsigned char)src[b])) b++;
            while (b < src.size() && ascii::isspace((unsigned char)src[b])) b++;
            for (e = b + n.size(); src.compare(e, 2, "::") == 0 && e + 2 < src.size() && ascii::isalpha((unsigned char)src[e + 2]); )
                for (e += 2; e < src.size() && (ascii::isalnum((unsigned char)src[e]) || src[e] == '_' || src[e] == '-'); e++) {}
            m->types.push_back(src.substr(b, e - b));
        }
    });
    Lexer::scanQuoteWordSubNames(src, m->quoteWords);
    for (size_t pos = 0; pos < src.size(); ) {
        size_t eol = src.find('\n', pos);
        std::string line = src.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = eol == std::string::npos ? src.size() : eol + 1;
        size_t i = line.find_first_not_of(" \t");
        if (i == std::string::npos || line.compare(i, 4, "use ") != 0) continue;
        i += 4;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
        size_t b = i;
        while (i < line.size() && (ascii::isalnum((unsigned char)line[i]) || line[i] == '_' || line[i] == '-' ||
                                   (line[i] == ':' && i + 1 < line.size() && line[i + 1] == ':')))
            i += line[i] == ':' ? 2 : 1;
        std::string mod = line.substr(b, i - b);
        if (mod.empty() || !ascii::isalpha((unsigned char)mod[0])) continue;
        if (mod == "lib" || mod == "strict" || mod == "v6" || mod == "nqp" || mod == "js" || mod == "JS" || mod == "Test") continue;
        m->uses.push_back(mod);
    }
    const std::vector<bool> code = Lexer::codeBytes(src);   // (not `constant X` in pod or a string)
    // `sub term:<name>` is harvested the same way the operators are: a term is
    // syntax, so the file that `use`s the module has to know the name while it
    // is still being PARSED. Lingua::EN::Numbers queries its flag with the term
    // `no-commas?`, which without this read as the sub `no-commas` and then a
    // stray `?` ("Confused"). Only the name is needed — the term is a 0-ary sub
    // by the time it is called.
    {
        const std::string needle = "term:";
        for (size_t pos = src.find(needle); pos != std::string::npos;
             pos = src.find(needle, pos + 1)) {
            size_t b = pos;
            while (b > 0 && ascii::isspace((unsigned char)src[b - 1])) b--;
            if (b > 0 && src[b - 1] == '&') { b--; while (b > 0 && ascii::isspace((unsigned char)src[b - 1])) b--; }
            size_t e = b;
            while (b > 0 && (ascii::isalnum((unsigned char)src[b - 1]) || src[b - 1] == '_')) b--;
            const std::string kw = src.substr(b, e - b);
            if (kw != "sub" && kw != "multi" && kw != "proto" && kw != "only" &&
                kw != "my" && kw != "our") continue;
            std::string name;
            if (!code[pos] || readOpName(src, pos + needle.size(), name) == std::string::npos) continue;
            if (!name.empty() && name.find(' ') == std::string::npos) m->terms.push_back(name);
        }
    }
    for (const char* cat : {"infix", "prefix", "postfix", "circumfix", "postcircumfix"}) {
        std::string needle = std::string(cat) + ":";
        for (size_t pos = src.find(needle); pos != std::string::npos;
             pos = src.find(needle, pos + 1)) {
            if (!code[pos]) continue;
            size_t b = pos;
            while (b > 0 && ascii::isspace((unsigned char)src[b - 1])) b--;
            // `my &infix:<加> = sub ($a, $b) {…}` — the operator declared by
            // ASSIGNMENT to a code variable rather than by `sub`. A module that
            // builds its operators inside `sub EXPORT` can spell it no other way,
            // and every one of the natural-language modules does (Chinese, French,
            // Japanese, Korean, Spanish, ClassicalChinese). Step back over the `&`
            // and take the scope keyword in place of the routine keyword; the
            // importing file then knows the operator, which is the whole job of
            // this scan.
            if (b > 0 && src[b - 1] == '&') {
                b--;
                while (b > 0 && ascii::isspace((unsigned char)src[b - 1])) b--;
            }
            bool isDecl = false;
            for (const char* kw : {"sub", "multi", "proto", "only",
                                   "my", "our", "state", "has"}) {
                size_t kl = std::strlen(kw);
                if (b >= kl && src.compare(b - kl, kl, kw) == 0 &&
                    (b == kl || !ascii::isalnum((unsigned char)src[b - kl - 1]))) { isDecl = true; break; }
            }
            if (!isDecl) continue;
            std::string name;
            size_t close = readOpName(src, pos + needle.size(), name);   // (`<+>`, `«|>»`, `<<+>>`, `['|>']`)
            if (close == std::string::npos) continue;
            if (name.empty()) continue;
            // A `sub` operator reaches the importer only when it is EXPORTED:
            // `sub infix:<notthere>` with no `is export` stays the module's own,
            // and `3 notthere 4` is then two terms in a row. (The `my &infix:<…>`
            // spelling is how `sub EXPORT` builds what it exports — kept.)
            std::string decl;   // a routine's signature and traits, up to its body
            bool multi = false;
            {
                bool routineKw = false;
                for (const char* kw : {"sub", "multi", "proto", "only"}) {
                    size_t kl = std::strlen(kw);
                    if (b >= kl && src.compare(b - kl, kl, kw) == 0 &&
                        (b == kl || !ascii::isalnum((unsigned char)src[b - kl - 1]))) {
                        size_t m = b - kl;   // `multi sub infix:<…>` is a candidate too
                        while (m > 0 && ascii::isspace((unsigned char)src[m - 1])) m--;
                        multi = !std::strcmp(kw, "multi") || (m >= 5 && src.compare(m - 5, 5, "multi") == 0);
                        routineKw = true;
                        break;
                    }
                }
                if (routineKw) {
                    size_t bodyAt = src.find('{', close);
                    size_t stop = bodyAt == std::string::npos ? std::min(src.size(), close + 400)
                                                              : std::min(bodyAt, close + 400);
                    decl = src.substr(close, stop - close);
                    if (decl.find("is export") == std::string::npos) continue;
                }
            }
            m->ops.push_back({cat, name, decl, multi});
        }
    }
    // …and one that `sub EXPORT` hands out under a quoted name:
    // `Map.new('&term:<today>' => &today, '&infix:<plus>' => …)`
    for (const char* cat : {"term", "infix", "prefix", "postfix", "circumfix", "postcircumfix"}) {
        if (src.find("EXPORT") == std::string::npos) break;
        const std::string needle = std::string("&") + cat + ":";
        for (size_t pos = src.find(needle); pos != std::string::npos; pos = src.find(needle, pos + 1)) {
            if (code[pos] || !pos || (src[pos - 1] != '\'' && src[pos - 1] != '"')) continue;
            std::string name;
            const size_t close = readOpName(src, pos + needle.size(), name);
            if (close == std::string::npos || name.empty() || src.find(src[pos - 1], close) > close + 2) continue;   // (`>'`, `>>'`, `»'`)
            if (needle != "&term:") m->ops.push_back({cat, name, "", false});
            else if (name.find(' ') == std::string::npos) m->terms.push_back(name);
        }
    }
    // A SIGILLESS `constant` the module exports is a TERM here, not a listop:
    // `SPACE ~ $word` is a concatenation, and without this it parsed as a call to
    // `SPACE` taking `~ $word` — "Undefined routine 'SPACE'" the moment the
    // importer ran (Text::Utils imports SPACE/EMPTY from Text::Utils::Vars).
    for (size_t pos = src.find("constant"); pos != std::string::npos;
         pos = src.find("constant", pos + 8)) {
        if (!code[pos]) continue;
        if (pos && (ascii::isalnum((unsigned char)src[pos - 1]) || src[pos - 1] == '-' ||
                    src[pos - 1] == '_')) continue;                       // part of a longer word
        size_t i = pos + 8;
        if (i >= src.size() || !ascii::isspace((unsigned char)src[i])) continue;
        // (whitespace, a line's end and a comment may stand anywhere in between)
        auto blank = [&] { while (i < src.size() && (!code[i] || ascii::isspace((unsigned char)src[i]))) i++; };
        blank();
        if (i >= src.size() || !(ascii::isalpha((unsigned char)src[i]) || src[i] == '_')) continue;
        size_t b = i;
        while (i < src.size() && (ascii::isalnum((unsigned char)src[i]) || src[i] == '_' ||
                                  (src[i] == '-' && i + 1 < src.size() &&
                                   ascii::isalpha((unsigned char)src[i + 1])))) i++;
        std::string name = src.substr(b, i - b);
        // Between the name and the `=` only traits may appear, on any line —
        // anything else means we misread the declaration, so leave it alone.
        blank();
        while (src.compare(i, 2, "is") == 0 && i + 2 < src.size() && ascii::isspace((unsigned char)src[i + 2])) {
            i += 2; blank();
            while (i < src.size() && (ascii::isalnum((unsigned char)src[i]) || src[i] == '_' || src[i] == '-')) i++;
            if (i < src.size() && src[i] == '(')   // `is export(:all)`
                for (int nest = 0; i < src.size(); i++) {
                    if (src[i] == '(') nest++;
                    else if (src[i] == ')' && --nest == 0) { i++; break; }
                }
            blank();
        }
        if (src.compare(i, 1, "=") != 0 && src.compare(i, 2, ":=") != 0 && src.compare(i, 2, ".=") != 0) continue;
        m->sigilless.push_back(name);
    }
    // Is what stands at `at` a statement of the file, with no package around it?
    auto inNoPackage = [&](size_t at) {
        size_t b = at;
        while (b > 0 && (!code[b - 1] || ascii::isspace((unsigned char)src[b - 1]))) b--;
        if (b > 0 && src[b - 1] != ';' && src[b - 1] != '}' && src.compare(b >= 3 ? b - 3 : 0, 3, "our") != 0) return false;   // (`my enum`)
        int nest = 0;
        for (size_t i = 0; i < b; i++) {
            if (!code[i]) continue;
            if (src[i] == '{') nest++;
            else if (src[i] == '}') nest--;
            else if (!nest && src.compare(i, 5, "unit ") == 0 && (!i || !ascii::isalnum((unsigned char)src[i - 1]))) return false;
        }
        return !nest;
    };
    // …and so is a member of an ENUM it exports (#297): `use Chess; for a1, e1 { … }`
    // read `e1 { … }` as a call gobbling the block. The declaration is parsed on
    // its own, so a computed value list is evaluated as it is in the module.
    // One in no package needs no `is export`: it is GLOBAL's, and so are its members.
    for (size_t pos = src.find("enum"); pos != std::string::npos; pos = src.find("enum", pos + 4)) {
        if (!code[pos] || pos + 4 >= src.size() || !ascii::isspace((unsigned char)src[pos + 4])) continue;
        if (pos && (ascii::isalnum((unsigned char)src[pos - 1]) || src[pos - 1] == '-' || src[pos - 1] == '_')) continue;
        size_t e = pos;
        for (int nest = 0; e < src.size(); e++) {   // to the `;` that ends it
            if (!code[e]) continue;
            const char c = src[e];
            if (c == '(' || c == '[' || c == '{') nest++;
            else if (c == ')' || c == ']' || c == '}') { if (!nest) break; nest--; }
            else if (c == ';' && !nest) break;
        }
        const std::string decl = src.substr(pos, e - pos) + ";";
        if (decl.find("is export") == std::string::npos && !inNoPackage(pos)) continue;
        try {
            Lexer lx(decl);
            Parser one(lx.tokenize());
            one.src_ = &decl;
            one.parseProgram();
            m->sigilless.insert(m->sigilless.end(), one.sigilless_.begin(), one.sigilless_.end());
            m->declTypes.insert(m->declTypes.end(), one.declTypeNames_.begin(), one.declTypeNames_.end());
        } catch (...) {}
    }
    // Does it hand on names it imported? By `sub EXPORT` or `package EXPORT`
    // (as code, not in pod), or by exporting a code variable (`our &tr is export
    // = &Other::tr`). Where a stash is read, what it holds is not in the text.
    auto wordAt = [&](size_t at, size_t len) {
        auto part = [](unsigned char c) { return ascii::isalnum(c) || c == '_'; };
        return (!at || !part(src[at - 1])) && (at + len >= src.size() || !part(src[at + len]));
    };
    bool exports = false;
    for (size_t pos = src.find("EXPORT"); pos != std::string::npos && !exports; pos = src.find("EXPORT", pos + 6))
        exports = code[pos] && wordAt(pos, 6);
    for (size_t pos = src.find('&'); pos != std::string::npos && !exports; pos = src.find('&', pos + 1)) {
        size_t i = pos + 1;
        while (i < src.size() && (ascii::isalnum((unsigned char)src[i]) || src[i] == '_' || src[i] == '-')) i++;
        exports = code[pos] && i > pos + 1 && src.compare(i, 10, " is export") == 0;
    }
    if (exports || src.find("re-export") != std::string::npos) {
        m->handsOn = ModuleScan::HandsOn::Named;
        for (const char* stash : {"EXPORT::", "UNIT::", "MY::", "LEXICAL::", "OUTER::", "CALLER", "::(", ".WHO", "re-export"})
            if (src.find(stash) != std::string::npos) m->handsOn = ModuleScan::HandsOn::All;
        if (m->handsOn == ModuleScan::HandsOn::Named) m->text = src;
    }
    return m;
}

} // namespace rakupp
