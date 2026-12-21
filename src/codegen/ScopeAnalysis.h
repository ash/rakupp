#pragma once

#include "../Ast.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

void requireEngineOnlyRegex(const std::string& pat, const char* what,
                            std::set<std::string>* scalarReads = nullptr);
std::string codegenPlaceholderBare(const std::string& name);
void insertCodegenName(std::set<std::string>& names, const std::string& name);

// What may run while an `is rw` call holds its argument (scanRwReach). A
// compiled call copies a variable into the argument list and back out
// after, so the callee's `$x ~= …` found the string shared and copied all
// of it on every call (issue #130). Moved in instead, the variable is empty
// until the call returns — which only code that names it could notice: a
// routine or closure reaching it from outside itself, a regex interpolating
// it, a string spelling its name (`MY::<$s>`). Those names stay copied, and
// so does everything when the program can look names up (EVAL, `::(…)`) or
// holds a node this walk does not know.
// The walk resolves each use to the declaration it names, so a closure that
// captures one `$s` does not keep every other `$s` in the program copied.
class RwReachAnalysis {
public:
    struct RegexBinding {
        bool readonly = false;
        const VarExpr* cell = nullptr;
    };
    using RegexBindings = std::map<std::string, RegexBinding>;

    void scan(const std::vector<StmtPtr>& statements);
    bool movable(const VarExpr* variable) const;
    const RegexBindings* regexBindings(const RegexLit* regex) const;
    bool hasRegexCells() const { return !regexCellDecls_.empty(); }
    bool needsRegexCell(const VarExpr* declaration) const { return regexCellDecls_.count(declaration); }
    bool needsRegexCell(const std::string& name) const { return regexCellNames_.count(name); }

private:
    std::set<std::string> rwReach_;                  // by NAME: no declaration found, or spelled in a string
    std::set<const void*> rwReachDecl_;              // declarations a routine or closure reaches into
    std::map<const VarExpr*, const void*> rwUseDecl_; // each use → its declaration
    std::set<std::string> rwAmbiguous_;              // declared twice in one scope: decided by name
    std::vector<std::string> rwReachText_;   // regex and subst source: interpolated by name at run time
    std::map<const RegexLit*, std::map<std::string, RegexBinding>> regexBindings_;
    std::set<const VarExpr*> regexCellDecls_;
    std::set<std::string> regexCellNames_;
    bool rwReachUnknown_ = false;
};

using CodegenSignatureOf = std::function<const std::vector<Param>&(const SubDecl*)>;

struct ClosureCaptures {
    std::set<std::string> mutated;
    std::set<std::string> reads;
    std::set<std::string> outerWrites;
};

bool closureAssignsCaptured(const std::vector<StmtPtr>& body, std::set<std::string> locals,
                            const std::set<std::string>& topVars);
ClosureCaptures analyzeClosureCaptures(const std::vector<StmtPtr>& body,
                                       const std::set<std::string>& locals,
                                       const std::set<std::string>& topVars,
                                       const CodegenSignatureOf& signatureOf);

}  // namespace rakupp
