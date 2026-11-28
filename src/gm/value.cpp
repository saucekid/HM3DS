#include "gm/value.h"

#include <cmath>
#include <cstdio>

namespace gm {

static const std::string kEmpty;
static constexpr double kEps = 1e-5;  // GM 1.4 default math epsilon

Value::Value(const char* s) : r_(0.0), t_(Str) { p_ = new StrRep{1, s}; }
Value::Value(const std::string& s) : r_(0.0), t_(Str) { p_ = new StrRep{1, s}; }

void Value::retainSlow() const {
    if (t_ == Str) ++static_cast<StrRep*>(p_)->refs;
    else if (t_ == Arr) ++static_cast<ArrRep*>(p_)->refs;
}

void Value::releaseSlow() {
    if (t_ == Str) {
        auto* s = static_cast<StrRep*>(p_);
        if (--s->refs == 0) delete s;
    } else if (t_ == Arr) {
        auto* a = static_cast<ArrRep*>(p_);
        if (--a->refs == 0) delete a;
    }
    p_ = nullptr;
    t_ = Real;
}

int Value::inum() const { return (int)std::lround(num()); }

const std::string& Value::str() const { return t_ == Str ? static_cast<StrRep*>(p_)->s : kEmpty; }

std::string Value::toString() const {
    if (t_ == Str) return str();
    if (t_ == Arr) return "<array>";
    if (t_ == Undef) return "undefined";
    // GM 1.4 string(): integers without decimals, otherwise 2 decimals with trailing zeros trimmed.
    double r = r_;
    if (std::fabs(r - std::round(r)) < 1e-9 && std::fabs(r) < 1e15) {
        char b[32];
        snprintf(b, sizeof b, "%lld", (long long)std::llround(r));
        return b;
    }
    char b[48];
    snprintf(b, sizeof b, "%.2f", r);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

ArrRep* Value::arrMut() {
    if (t_ != Arr) {
        release();
        p_ = new ArrRep();
        t_ = Arr;
        return static_cast<ArrRep*>(p_);
    }
    auto* a = static_cast<ArrRep*>(p_);
    if (a->refs > 1) {  // copy on write
        auto* c = new ArrRep();
        c->rows = a->rows;
        --a->refs;
        p_ = c;
        return c;
    }
    return a;
}


static inline long long ival(const Value& v) { return (long long)std::llround(v.num()); }

Value addSlow(const Value& a, const Value& b) {
    if (a.isStr() || b.isStr()) {
        if (a.isStr() && b.isStr()) return Value(a.str() + b.str());
        return a.isStr() ? a : b;  // GM 1.4 errors on mixed types; keep the string side
    }
    return Value(a.num() + b.num());
}
Value div(const Value& a, const Value& b) {
    double d = b.num();
    return Value(d == 0.0 ? 0.0 : a.num() / d);  // GM raises an error; the port stays alive
}
Value idiv(const Value& a, const Value& b) {
    long long d = ival(b);
    return Value(d == 0 ? 0.0 : (double)(ival(a) / d));
}
Value mod(const Value& a, const Value& b) {
    double d = b.num();
    return Value(d == 0.0 ? 0.0 : std::fmod(a.num(), d));
}
Value neg(const Value& a) { return Value(-a.num()); }
Value pos(const Value& a) { return a; }
Value lnot(const Value& a) { return Value(truthy(a) ? 0.0 : 1.0); }
Value bnot(const Value& a) { return Value((double)~ival(a)); }
Value band(const Value& a, const Value& b) { return Value((double)(ival(a) & ival(b))); }
Value bor(const Value& a, const Value& b) { return Value((double)(ival(a) | ival(b))); }
Value bxor(const Value& a, const Value& b) { return Value((double)(ival(a) ^ ival(b))); }
Value shl(const Value& a, const Value& b) { return Value((double)(ival(a) << (ival(b) & 63))); }
Value shr(const Value& a, const Value& b) { return Value((double)(ival(a) >> (ival(b) & 63))); }
Value lxor(const Value& a, const Value& b) { return Value(truthy(a) != truthy(b) ? 1.0 : 0.0); }

bool equalsSlow(const Value& a, const Value& b) {
    if (a.isStr() || b.isStr()) return a.isStr() && b.isStr() && a.str() == b.str();
    return std::fabs(a.num() - b.num()) < kEps;
}
int cmpSlow(const Value& a, const Value& b) {
    if (a.isStr() && b.isStr()) return a.str().compare(b.str());
    double d = a.num() - b.num();
    return std::fabs(d) < kEps ? 0 : (d < 0 ? -1 : 1);
}

// 1D access a[i] is a[0, i]; 2D access a[i, j] is row i, column j.
// The transpiler passes Value::undef() as j for 1D access.
static void arrIndex(const Value& i, const Value& j, int& ri, int& ci) {
    if (j.type() == Value::Undef) { ri = 0; ci = i.inum(); }
    else { ri = i.inum(); ci = j.inum(); }
}

Value aget(const Value& a, const Value& i, const Value& j) {
    ArrRep* r = a.arr();
    if (!r) return Value();
    int ri, ci;
    arrIndex(i, j, ri, ci);
    if (ri < 0 || ri >= (int)r->rows.size()) return Value();
    const auto& row = r->rows[ri];
    if (ci < 0 || ci >= (int)row.size()) return Value();
    return row[ci];
}

void aset(Value& a, const Value& i, const Value& j, const Value& v) {
    int ri, ci;
    arrIndex(i, j, ri, ci);
    if (ri < 0 || ci < 0) return;
    ArrRep* r = a.arrMut();
    if ((int)r->rows.size() <= ri) r->rows.resize(ri + 1);
    auto& row = r->rows[ri];
    if ((int)row.size() <= ci) row.resize(ci + 1);
    row[ci] = v;
}

long repeat_count(const Value& v) { return std::max(0L, (long)std::lround(v.num())); }

} // namespace gm
