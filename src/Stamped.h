#pragma once
// A container that knows when it last changed. What is built from one (a
// grammar's rule table, GrammarTable.cpp) is kept with the stamp it was built
// at, and is good for as long as the stamp is the same.
//
// The stamp has to change with EVERY change, so there is no way to change one
// of these but the calls below, and no call hands out a reference or an
// iterator to write through: reading is const, and `m[k]` can only be assigned
// to. Keep it so; a writer that slips past the stamp is a stale rule.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace rakupp {

// Never the same twice in a process. Out of line (GrammarTable.cpp): a counter
// in a header could exist once per binary.
uint64_t nextStamp();

template <class C> class StampedBase {
public:
    StampedBase() = default;
    // A copy has the same content, so the same stamp. (No move: it would leave
    // an emptied container under the stamp of a full one.)
    StampedBase(const StampedBase&) = default;
    StampedBase& operator=(const StampedBase& o) { if (this != &o) { c_ = o.c_; touch(); } return *this; }
    uint64_t stamp() const { return stamp_; }   // 0: never written, so empty
    const C& get() const { return c_; }
    typename C::const_iterator begin() const { return c_.begin(); }
    typename C::const_iterator end() const { return c_.end(); }
    size_t size() const { return c_.size(); }
    bool empty() const { return c_.empty(); }
protected:
    void touch() { stamp_ = nextStamp(); }
    C c_;
private:
    uint64_t stamp_ = 0;
};

template <class V> class StampedMap : public StampedBase<std::map<std::string, V>> {
    using M = std::map<std::string, V>;
public:
    class Slot {
        StampedMap& m_; const std::string& k_;
    public:
        Slot(StampedMap& m, const std::string& k) : m_(m), k_(k) {}
        void operator=(const V& v) { m_.set(k_, v); }
    };
    Slot operator[](const std::string& k) { return Slot(*this, k); }
    void set(const std::string& k, const V& v) {
        auto it = this->c_.find(k);
        if (it == this->c_.end()) this->c_.emplace(k, v);
        else if (it->second == v) return;   // declared again as it was: no change
        else it->second = v;
        this->touch();
    }
    void erase(const std::string& k) { if (this->c_.erase(k)) this->touch(); }
    typename M::const_iterator find(const std::string& k) const { return this->c_.find(k); }
    typename M::const_iterator lower_bound(const std::string& k) const { return this->c_.lower_bound(k); }
    size_t count(const std::string& k) const { return this->c_.count(k); }
    const V& at(const std::string& k) const { return this->c_.at(k); }
    // the value, or an empty one where there is none
    const V& value(const std::string& k) const {
        static const V none{};
        auto it = this->c_.find(k);
        return it == this->c_.end() ? none : it->second;
    }
};

// a list of names: appended to, never reordered
class StampedNames : public StampedBase<std::vector<std::string>> {
public:
    void push_back(const std::string& s) { c_.push_back(s); touch(); }
};

} // namespace rakupp
