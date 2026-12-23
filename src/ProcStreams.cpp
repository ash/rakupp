// The pipe of a Proc::Async stream while nobody reads it, and
// `$proc.stdout.native-descriptor`.
//
// A Supply asked for before the start may be tapped after it, or its
// descriptor taken and read by the program itself. So the worker that drains
// the child's pipes (spawnChildFinish) leaves such a stream where it is until
// somebody says which: a tap has the worker read it, a claimed descriptor is
// the program's, to read and to keep. Two things still make the worker read
// a stream neither of them wants yet, and what it reads is kept on the process
// for either ("held-taps", "held-taps-err"): a child about to block on a full
// pipe, and a child that is gone.
#include "BuiltinsShared.h"
#include "BuiltinsParts.h"
#include "InterpreterParts.h"
#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace rakupp {

std::string procSpawnMissing(const Value& proc);

#if !defined(_WIN32)
// what a pipe is let fill to before the worker empties it: the smallest one
// macOS makes holds 16 KB, and a child that has filled it waits
static constexpr int kPipeFull = 8192;

bool StreamHold::leaves(int which, int fd, bool childGone, bool& mine) {
    std::lock_guard<std::mutex> g(m);
    mine = true;
    if (tapped[which]) {
        // (a claim made it a blocking one, which the worker's read must not meet)
        if (claimed[which]) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        return false;
    }
    if (claimed[which]) { mine = !childGone; return true; }
    if (childGone) { fds[which] = -1; return false; }
    int waiting = 0;
    return ioctl(fd, FIONREAD, &waiting) != 0 || waiting < kPipeFull;
}
void StreamHold::closing(int which) {
    std::lock_guard<std::mutex> g(m);
    fds[which] = -1;
}
int StreamHold::claim(int which) {
    std::lock_guard<std::mutex> g(m);
    const int fd = fds[which];
    if (fd < 0) return -1;
    claimed[which] = true;
    // the program's own read waits for the child, as it would on any pipe
    if (!tapped[which]) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    return fd;
}
void StreamHold::tap(int which) {
    std::lock_guard<std::mutex> g(m);
    tapped[which] = true;
}

// A descriptor that reads `bytes` and then the end of the file
static int fdHolding(const std::string& bytes) {
    FILE* f = std::tmpfile();
    if (!f) return -1;
    if (!bytes.empty()) std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fflush(f);
    const int fd = dup(fileno(f));
    std::fclose(f);
    if (fd >= 0) { lseek(fd, 0, SEEK_SET); fcntl(fd, F_SETFD, FD_CLOEXEC); }
    return fd;
}

static std::shared_ptr<StreamHold> streamHoldOf(const Value& proc) {   // (null: no stream of it is captured)
    auto it = proc.hash()->find("stream-hold");
    return it == proc.hash()->end() ? nullptr : std::static_pointer_cast<StreamHold>(it->second.ext());
}
#endif

// A tap has joined the stream: the worker reads it from now on
void procStreamTapped(const Value& proc, int which) {
#if !defined(_WIN32)
    if (auto hold = streamHoldOf(proc)) hold->tap(which);
#else
    (void)proc; (void)which;
#endif
}

// `.native-descriptor` of a process's stream: ONE Promise a stream, Planned
// until the process starts (procDescriptorSettle).
Value Interpreter::procDescriptor(const Value& proc, bool err) {
    Value p;
    {
        ParStripe g(*this, proc.hash());
        Value& slot = (*proc.hash())[err ? "descriptor-err" : "descriptor-out"];
        if (slot.t != VT::Hash) {
            slot = Value::makeHash(); slot.hashKind = "Promise"; slot.extM() = std::make_shared<PromiseState>();
            (*slot.hash())["status"] = Value::str("Planned");
            (*slot.hash())["vowed"] = Value::boolean(true);   // not the program's to keep
        }
        p = slot;
    }
    procDescriptorSettle(proc);
    return p;
}

// Settle the descriptor promises given out, from what is known of the process:
// its pipe while there is one; what was kept of the stream once it has ended;
// X::OS when the program is not there. Call it WITHOUT the process's lock.
void Interpreter::procDescriptorSettle(const Value& proc) {
    for (int which = 0; which < 2; which++) {
        Value p, with; bool broken = false;
        {
            ParStripe g(*this, proc.hash());
            auto& h = *proc.hash();
            const std::string key = which ? "descriptor-err" : "descriptor-out";
            auto it = h.find(key);
            if (it == h.end() || h.count(key + "-settled") || !h.count("started")) continue;
            const std::string why = procSpawnMissing(proc);
            if (!why.empty()) { broken = true; with = makeTypedEx("X::OS", {{"os-error", Value::str(why)}}, why); }
            else {
#if defined(_WIN32)
                with = Value::integer(which + 1);
#else
                auto hold = streamHoldOf(proc);
                int fd = hold ? hold->claim(which) : -1;
                if (fd < 0) {
                    const std::string k = which ? "taps-err" : "taps";
                    if (!h.count("streams-ended")) continue;   // (the worker is taking the last of it)
                    auto held = h.find("held-" + k);
                    fd = fdHolding(held == h.end() ? std::string() : held->second.toStr());
                    if (held != h.end()) h.erase(held);
                }
                with = Value::integer(fd);
#endif
            }
            p = it->second;
            h[key + "-settled"] = Value::boolean(true);
        }
        settlePromise(p, broken, with);
    }
}

} // namespace rakupp
