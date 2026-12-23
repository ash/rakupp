// The name a declaration gives an operator, read off a file's raw text. The
// lexer and the parser ask it, and so do the checks that run before a program
// does: those stay in a --slim binary, which leaves the parser's archive out,
// so this is not in that archive.
#include "AsciiCtype.h"
#include "Lexer.h"
#include <cstring>
#include <string>

namespace rakupp {

std::string constantStringFor(const std::string& src, const std::string& var) {
    const std::string kw = "constant";
    for (size_t p = src.find(kw); p != std::string::npos; p = src.find(kw, p + 1)) {
        size_t i = p + kw.size();
        while (i < src.size() && (src[i] == ' ' || src[i] == '\t')) i++;
        if (src.compare(i, var.size(), var) != 0) continue;
        i += var.size();
        if (i < src.size() && (rakuIdentCont(src[i]) || src[i] == '-')) continue; // a longer name
        while (i < src.size() && (src[i] == ' ' || src[i] == '\t')) i++;
        if (i >= src.size() || src[i] != '=') continue;
        i++;
        while (i < src.size() && (src[i] == ' ' || src[i] == '\t')) i++;
        if (i >= src.size() || (src[i] != '"' && src[i] != '\'')) continue;
        size_t close = src.find(src[i], i + 1);
        if (close == std::string::npos) continue;
        return src.substr(i + 1, close - i - 1);
    }
    return "";
}

// The name an operator declaration spells between `<` (at `open`) and its `>`,
// read as Rakudo reads it, like a `q` string: a backslash escapes the brackets
// and itself, so `infix:<(\<&)>` is `(<&)`, `infix:<\>\>>` is `>>` (an escaped
// `>` does not close it) and `postfix:<\\>` is `\`, and any other backslash
// stays (`infix:<\o/>` is `\o/`, roast's sub.t). Answers where the `>` is (npos
// with none). Parser::takeModule reads an imported module's operators with it.
size_t readOpNameInAngles(const std::string& src, size_t open, std::string& name) {
    for (size_t k = open + 1; k < src.size(); k++) {
        if (src[k] == '\\' && k + 1 < src.size() && std::strchr("<>\\", src[k + 1])) { name += src[++k]; continue; }
        if (src[k] == '>') return k;
        name += src[k];
    }
    return std::string::npos;
}

// The name a declaration gives an operator, in any of its spellings, `open`
// where the bracket stands: `infix:<+>`, `infix:«|>»`, `infix:<<+>>`,
// `infix:['|>']` and `infix:[$name]`, a constant of the file's. The spaces an
// angle form may carry (`infix:< ⊕ >`) are dropped. Answers where the name's
// closing bracket is; npos when it cannot be read off the text.
size_t readOpName(const std::string& src, size_t open, std::string& name) {
    size_t close = std::string::npos;
    if (src.compare(open, 2, "<<") == 0) {
        close = src.find(">>", open + 2);
        if (close != std::string::npos) name = src.substr(open + 2, close - open - 2);
    } else if (src.compare(open, 1, "<") == 0) {
        close = readOpNameInAngles(src, open, name);   // (`\<` is `<`)
    } else if (src.compare(open, 2, "\xC2\xAB") == 0) {
        close = src.find("\xC2\xBB", open + 2);
        if (close != std::string::npos) name = src.substr(open + 2, close - open - 2);
    } else if (src.compare(open, 1, "[") == 0) {
        close = src.find(']', open + 1);
        if (close != std::string::npos) {
            std::string in = src.substr(open + 1, close - open - 1);
            size_t a = in.find_first_not_of(" \t"), z = in.find_last_not_of(" \t");
            if (a != std::string::npos) in = in.substr(a, z - a + 1);
            if (in.size() >= 2 && (in[0] == '"' || in[0] == '\'') && in.back() == in[0]) {
                name = in.substr(1, in.size() - 2);
                if (in[0] == '"' && name.find('\\') != std::string::npos) return std::string::npos; // an escape: the parser decodes it
            }
            else if (!in.empty() && in[0] == '$')
                name = constantStringFor(src, in);
        }
    }
    if (close == std::string::npos) return close;
    size_t a = name.find_first_not_of(" \t"), z = name.find_last_not_of(" \t");
    name = a == std::string::npos ? "" : name.substr(a, z - a + 1);
    return close;
}

} // namespace rakupp
