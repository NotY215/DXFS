#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>

namespace dx {

class Big {
public:
    static constexpr uint32_t BASE = 1000000000u;
    std::vector<uint32_t> L;

    Big() = default;
    explicit Big(uint64_t v) { while (v) { L.push_back(uint32_t(v % BASE)); v /= BASE; } }

    bool isZero() const { return L.empty(); }
    void trim() { while (!L.empty() && L.back() == 0) L.pop_back(); }

    static int cmp(const Big& a, const Big& b) {
        if (a.L.size() != b.L.size()) return a.L.size() < b.L.size() ? -1 : 1;
        for (size_t i = a.L.size(); i-- > 0;)
            if (a.L[i] != b.L[i]) return a.L[i] < b.L[i] ? -1 : 1;
        return 0;
    }

    Big& add(const Big& o) {
        size_t n = (std::max)(L.size(), o.L.size());
        L.resize(n, 0);
        uint64_t carry = 0;
        for (size_t i = 0; i < n; ++i) {
            uint64_t s = carry + L[i] + (i < o.L.size() ? o.L[i] : 0u);
            L[i] = uint32_t(s % BASE);
            carry = s / BASE;
        }
        if (carry) L.push_back(uint32_t(carry));
        return *this;
    }

    Big& sub(const Big& o) {
        int64_t borrow = 0;
        for (size_t i = 0; i < L.size(); ++i) {
            int64_t s = int64_t(L[i]) - borrow - (i < o.L.size() ? int64_t(o.L[i]) : 0);
            if (s < 0) { s += BASE; borrow = 1; } else borrow = 0;
            L[i] = uint32_t(s);
        }
        trim();
        return *this;
    }

    Big& mulSmall(uint64_t m) {
        if (m == 0 || isZero()) { L.clear(); return *this; }
        uint64_t carry = 0;
        for (size_t i = 0; i < L.size(); ++i) {
            uint64_t p = uint64_t(L[i]) * m + carry;
            L[i] = uint32_t(p % BASE);
            carry = p / BASE;
        }
        while (carry) { L.push_back(uint32_t(carry % BASE)); carry /= BASE; }
        return *this;
    }

    uint32_t divSmall(uint64_t m) {
        uint64_t rem = 0;
        for (size_t i = L.size(); i-- > 0;) {
            uint64_t cur = rem * BASE + L[i];
            L[i] = uint32_t(cur / m);
            rem = cur % m;
        }
        trim();
        return uint32_t(rem);
    }

    Big& mulBig(const Big& o) {
        if (isZero() || o.isZero()) { L.clear(); return *this; }
        std::vector<uint64_t> tmp(L.size() + o.L.size() + 1, 0);
        for (size_t i = 0; i < L.size(); ++i) {
            uint64_t carry = 0;
            for (size_t j = 0; j < o.L.size(); ++j) {
                uint64_t cur = tmp[i + j] + uint64_t(L[i]) * o.L[j] + carry;
                tmp[i + j] = cur % BASE;
                carry = cur / BASE;
            }
            size_t k = i + o.L.size();
            while (carry) {
                uint64_t cur = tmp[k] + carry;
                tmp[k] = cur % BASE;
                carry = cur / BASE;
                ++k;
            }
        }
        L.resize(tmp.size());
        for (size_t i = 0; i < tmp.size(); ++i) L[i] = uint32_t(tmp[i]);
        trim();
        return *this;
    }

    // Returns the quotient; writes the remainder to `r`. Does not modify *this.
    // Knuth TAOCP Vol 2, Algorithm 4.3.1D.
    Big divmodBig(const Big& divisor, Big& r) const {
        Big q;
        r = *this;

        if (divisor.isZero()) return q;
        if (cmp(r, divisor) < 0) return q;   // q = 0, r = *this

        // Normalize so the top limb of v is >= BASE/2.
        uint64_t D = 1;
        if (divisor.L.back() < BASE / 2)
            D = BASE / (uint64_t(divisor.L.back()) + 1);

        Big vv = divisor; vv.mulSmall(D);
        Big u  = r;       u.mulSmall(D);
        u.L.push_back(0);   // guard limb

        const int n = (int)vv.L.size();
        const int m = (int)u.L.size() - n - 1;
        if (m < 0) { r = *this; return q; }

        q.L.assign((size_t)m + 1, 0);

        for (int j = m; j >= 0; --j) {
            // Estimate the next quotient digit.
            uint64_t num = uint64_t(u.L[j + n]) * BASE + u.L[j + n - 1];
            uint64_t qhat = num / vv.L[n - 1];
            uint64_t rhat = num % vv.L[n - 1];

            // Correct the estimate (at most a couple of iterations in practice).
            while (qhat >= BASE ||
                   (n >= 2 && qhat * uint64_t(vv.L[n - 2]) > BASE * rhat + u.L[j + n - 2])) {
                --qhat;
                rhat += vv.L[n - 1];
                if (rhat >= BASE) break;
            }

            // u[j .. j+n] -= qhat * vv
            int64_t borrow = 0;
            uint64_t carry = 0;
            for (int i = 0; i < n; ++i) {
                uint64_t p = qhat * uint64_t(vv.L[i]) + carry;
                carry = p / BASE;
                int64_t s = int64_t(u.L[j + i]) - int64_t(p % BASE) - borrow;
                if (s < 0) { s += BASE; borrow = 1; } else borrow = 0;
                u.L[j + i] = uint32_t(s);
            }
            int64_t s = int64_t(u.L[j + n]) - int64_t(carry) - borrow;
            if (s < 0) { s += BASE; borrow = 1; } else borrow = 0;
            u.L[j + n] = uint32_t(s);

            // If we overshot, add back one multiple of vv.
            if (borrow) {
                --qhat;
                carry = 0;
                for (int i = 0; i < n; ++i) {
                    uint64_t t = uint64_t(u.L[j + i]) + vv.L[i] + carry;
                    u.L[j + i] = uint32_t(t % BASE);
                    carry = t / BASE;
                }
                u.L[j + n] = uint32_t(u.L[j + n] + carry);
            }

            q.L[j] = uint32_t(qhat);
        }

        q.trim();

        // Denormalize the remainder.
        r.L.assign(u.L.begin(), u.L.begin() + n);
        r.trim();
        if (D != 1) r.divSmall(D);

        return q;
    }

    Big& divBig(const Big& divisor) {
        Big rem;
        *this = divmodBig(divisor, rem);
        return *this;
    }

    // Convert only the most-significant `count` decimal characters.
    // This avoids building the entire decimal string for live generator previews.
    std::string toDecimalPrefix(size_t count) const {
        if (count == 0) return {};
        if (L.empty()) return std::string(count, '0');
        std::string out = std::to_string(L.back());
        if (out.size() >= count) { out.resize(count); return out; }
        for (size_t i = L.size() - 1; i-- > 0 && out.size() < count;) {
            std::string part = std::to_string(L[i]);
            out.append(9 - part.size(), '0');
            out += part;
        }
        if (out.size() < count) out.insert(0, count - out.size(), '0');
        if (out.size() > count) out.resize(count);
        return out;
    }

    std::string toDecimal(size_t width = 0) const {
        if (L.empty()) return std::string(width, '0');
        std::string s = std::to_string(L.back());
        for (size_t i = L.size() - 1; i-- > 0;) {
            std::string part = std::to_string(L[i]);
            s += std::string(9 - part.size(), '0');
            s += part;
        }
        if (s.size() < width) s = std::string(width - s.size(), '0') + s;
        return s;
    }
};

inline Big pow10(size_t n) {
    Big r(1);
    while (n >= 9) { r.mulSmall(1000000000u); n -= 9; }
    if (n) { uint64_t m = 1; while (n--) m *= 10; r.mulSmall(m); }
    return r;
}

// ---- π / e ----
inline Big arctanInv(uint64_t x, size_t digits) {
    Big term = pow10(digits);
    term.divSmall(x);
    Big sum = term;
    const uint64_t x2 = x * x;
    uint64_t n = 1;
    while (!term.isZero()) {
        term.divSmall(x2);
        if (term.isZero()) break;
        Big t = term;
        t.divSmall(2 * n + 1);
        if (t.isZero()) break;
        if (n & 1) sum.sub(t); else sum.add(t);
        ++n;
    }
    return sum;
}
inline Big piScaled(size_t k) {
    const size_t guard = 24;
    size_t g = k + guard;
    Big a = arctanInv(5, g);   a.mulSmall(16);
    Big b = arctanInv(239, g); b.mulSmall(4);
    a.sub(b);
    for (size_t i = 0; i < guard; ++i) a.divSmall(10);
    return a;
}
inline Big eScaled(size_t k) {
    const size_t guard = 24;
    size_t g = k + guard;
    Big scale = pow10(g);
    Big sum = scale, term = scale;
    uint64_t n = 1;
    while (true) {
        term.divSmall(n);
        if (term.isZero()) break;
        sum.add(term);
        ++n;
    }
    for (size_t i = 0; i < guard; ++i) sum.divSmall(10);
    return sum;
}

// ---- integer square root ----
// floor(sqrt(n)) via Newton, using the fixed divmodBig above.
inline Big isqrt(const Big& n) {
    if (n.isZero()) return Big(0);
    if (n.L.size() == 1 && n.L[0] < 4) return Big(n.L[0] >= 1 ? 1 : 0);

    // Initial guess: 10^ceil(digits/2)
    size_t digits = (n.L.size() - 1) * 9;
    {
        uint32_t top = n.L.back();
        while (top) { ++digits; top /= 10; }
    }
    Big x = pow10((digits + 1) / 2);

    for (int iter = 0; iter < 200; ++iter) {
        Big rem;
        Big q = n.divmodBig(x, rem);
        Big xn = x;
        xn.add(q);
        xn.divSmall(2);
        if (Big::cmp(xn, x) >= 0) break;
        x = std::move(xn);
    }
    return x;
}

// sqrt(N) * 10^digits
inline Big sqrtScaled(uint64_t N, size_t digits) {
    if (digits == 0) return Big(0);
    const size_t guard = 20;
    size_t g = digits + guard;
    Big A = pow10(2 * g);
    A.mulSmall(N);
    Big r = isqrt(A);
    for (size_t i = 0; i < guard; ++i) r.divSmall(10);
    return r;
}

inline Big phiScaled(size_t digits) {
    const size_t guard = 20;
    size_t g = digits + guard;
    Big s5 = sqrtScaled(5, g);
    Big one = pow10(g);
    s5.add(one);
    s5.divSmall(2);
    for (size_t i = 0; i < guard; ++i) s5.divSmall(10);
    return s5;
}

} // namespace dx