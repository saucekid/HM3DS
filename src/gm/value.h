#pragma once

// GML value: real, string or array (GameMaker Studio 1.4 semantics).
// Strings and arrays are intrusively ref-counted (game logic is single-threaded).
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace gm {

struct Inst;
class Value;
using Args = std::initializer_list<Value>;

struct StrRep {
    int refs = 1;
    std::string s;
};

struct ArrRep {
    int refs = 1;
    std::vector<std::vector<Value>> rows;  // GM 1.4 arrays are 2D
};

class Value {
public:
    enum Type : uint8_t { Real = 0, Str = 1, Arr = 2, Undef = 3 };

    Value() : r_(0.0), p_(nullptr), t_(Real) {}
    Value(double r) : r_(r), p_(nullptr), t_(Real) {}
    Value(int r) : r_(r), p_(nullptr), t_(Real) {}
    Value(bool b) : r_(b ? 1.0 : 0.0), p_(nullptr), t_(Real) {}
    Value(const char* s);
    Value(const std::string& s);
    static Value undef() { Value v; v.t_ = Undef; return v; }

    Value(const Value& o) : r_(o.r_), p_(o.p_), t_(o.t_) { retain(); }
    Value(Value&& o) noexcept : r_(o.r_), p_(o.p_), t_(o.t_) { o.p_ = nullptr; o.t_ = Real; }
    Value& operator=(const Value& o) {
        if (this != &o) { o.retainOther(); release(); r_ = o.r_; p_ = o.p_; t_ = o.t_; }
        return *this;
    }
    Value& operator=(Value&& o) noexcept {
        if (this != &o) { release(); r_ = o.r_; p_ = o.p_; t_ = o.t_; o.p_ = nullptr; o.t_ = Real; }
        return *this;
    }
    ~Value() { release(); }

    Type type() const { return t_; }
    bool isReal() const { return t_ == Real; }
    bool isStr() const { return t_ == Str; }
    bool isArr() const { return t_ == Arr; }
    double num() const { return t_ == Real ? r_ : 0.0; }   // GM: strings used as numbers read as 0
    int inum() const;                                      // rounded, like GM's index conversion
    const std::string& str() const;                        // "" if not a string
    std::string toString() const;                          // GM string() formatting
    ArrRep* arr() const { return t_ == Arr ? static_cast<ArrRep*>(p_) : nullptr; }

    // Arrays: copy-on-write so assigning arrays behaves like GM 1.4 value copies.
    ArrRep* arrMut();

private:
    void retain() const { if (t_ == Str || t_ == Arr) retainSlow(); }
    void retainOther() const { retain(); }
    void release() { if (t_ == Str || t_ == Arr) releaseSlow(); }
    void retainSlow() const;
    void releaseSlow();

    double r_;
    void* p_;
    Type t_;
};

// ---- operators (GML semantics) ----
// Real-real cases are inline (the common case in game logic); strings/arrays go out of line.
inline bool truthy(const Value& v) { return v.isReal() && v.num() > 0.5; }  // real > 0.5
Value addSlow(const Value& a, const Value& b);
inline Value add(const Value& a, const Value& b) {   // + concatenates strings
    return (a.isReal() && b.isReal()) ? Value(a.num() + b.num()) : addSlow(a, b);
}
inline Value sub(const Value& a, const Value& b) { return Value(a.num() - b.num()); }
inline Value mul(const Value& a, const Value& b) { return Value(a.num() * b.num()); }
Value div(const Value& a, const Value& b);
Value idiv(const Value& a, const Value& b);  // div
Value mod(const Value& a, const Value& b);   // mod / %
Value neg(const Value& a);
Value pos(const Value& a);
Value lnot(const Value& a);
Value bnot(const Value& a);
Value band(const Value& a, const Value& b);
Value bor(const Value& a, const Value& b);
Value bxor(const Value& a, const Value& b);
Value shl(const Value& a, const Value& b);
Value shr(const Value& a, const Value& b);
Value lxor(const Value& a, const Value& b);
bool equalsSlow(const Value& a, const Value& b);
inline bool equals(const Value& a, const Value& b) {  // reals compare with GM epsilon (1e-5)
    if (a.isReal() && b.isReal()) { double d = a.num() - b.num(); return d < 1e-5 && d > -1e-5; }
    return equalsSlow(a, b);
}
int cmpSlow(const Value& a, const Value& b);
inline int cmp(const Value& a, const Value& b) {
    if (a.isReal() && b.isReal()) {
        double d = a.num() - b.num();
        return (d < 1e-5 && d > -1e-5) ? 0 : (d < 0 ? -1 : 1);
    }
    return cmpSlow(a, b);
}
inline Value eq(const Value& a, const Value& b) { return Value(equals(a, b)); }
inline Value ne(const Value& a, const Value& b) { return Value(!equals(a, b)); }
inline Value lt(const Value& a, const Value& b) { return Value(cmp(a, b) < 0); }
inline Value le(const Value& a, const Value& b) { return Value(cmp(a, b) <= 0); }
inline Value gt(const Value& a, const Value& b) { return Value(cmp(a, b) > 0); }
inline Value ge(const Value& a, const Value& b) { return Value(cmp(a, b) >= 0); }

// ---- arrays on a Value slot ----
Value aget(const Value& a, const Value& i, const Value& j);
void aset(Value& a, const Value& i, const Value& j, const Value& v);  // j undefined -> 1D

inline Value arg(Args args, int i) { return i < (int)args.size() ? args.begin()[i] : Value(); }
long repeat_count(const Value& v);

} // namespace gm
