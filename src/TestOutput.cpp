// TestOutput.cpp — where Test's own lines go
//
// One of the parts InterpreterParts.h lists; what they share is declared there.
#include "InterpreterParts.h"
#include <sstream>

namespace rakupp {
// Test writes to the process's `$*OUT` and `$*ERR` as they stand at its first
// line, and stays with them: a module that points `$*OUT` elsewhere before the
// plan takes the TAP along, one that does so after it does not, and a `my $*OUT`
// is never asked. Until somebody assigns one (InterpreterCore.cpp's lvalue puts
// it in the global scope) that is standard output or standard error itself.
namespace {
class HandleBuf : public std::stringbuf {
public:
    HandleBuf(Interpreter& i, Value h) : I_(i), h_(std::move(h)) {}
    int held = 0;   // emitTest's lock is taken: written once it is released
    void write() {
        std::string s = str();
        if (s.empty()) return;
        str(std::string());
        ValueList a{Value::str(s)};
        try { I_.methodCall(h_, "print", a); }
        catch (RakuError&) {}   // (a handle closed before the last line)
    }
protected:
    int sync() override { if (!held) write(); return 0; }
private:
    Interpreter& I_;
    Value h_;
};
struct TestSink {
    std::unique_ptr<HandleBuf> buf;
    std::unique_ptr<std::ostream> os;
};
}
struct Interpreter::TestSinks { TestSink out, err; };

void Interpreter::openTestSinks() {
    auto s = std::make_shared<TestSinks>();
    auto open = [&](const char* name, TestSink& t) {
        const Value* h = global_ ? global_->find(name) : nullptr;
        if (!h || (h->t == VT::Hash && h->hashKind == "FileHandle" && h->hash() && h->hash()->count("std") &&
                   (*h->hash())["std"].toStr() == (name[2] == 'O' ? "out" : "err"))) return;
        t.buf = std::make_unique<HandleBuf>(*this, *h);
        t.os = std::make_unique<std::ostream>(t.buf.get());
        t.os->setf(std::ios::unitbuf);   // a line is written when it is made
    };
    open("$*OUT", s->out);
    open("$*ERR", s->err);
    testSinks_ = std::move(s);
}
std::ostream& Interpreter::testOut() {
    if (!testSinks_) openTestSinks();
    return testSinks_->out.os ? *testSinks_->out.os : std::cout;
}
std::ostream& Interpreter::testErr() {
    if (!testSinks_) openTestSinks();
    return testSinks_->err.os ? *testSinks_->err.os : std::cerr;
}
// Holds what is written until it goes: a handle's `print` runs user code, which
// may not be called under the lock emitTest takes.
Interpreter::TestHold::TestHold(Interpreter& i) : I(i) {
    if (!I.testSinks_) I.openTestSinks();
    for (auto* b : {I.testSinks_->out.buf.get(), I.testSinks_->err.buf.get()}) if (b) b->held++;
}
Interpreter::TestHold::~TestHold() {
    for (auto* b : {I.testSinks_->out.buf.get(), I.testSinks_->err.buf.get()}) if (b && --b->held == 0) b->write();
}
} // namespace rakupp
