// Lightweight shim for IB API Decimal functions when libbid is unavailable.
// This stores IEEE-754 double bits inside the Decimal (unsigned long long)
// and implements the required extern symbols.
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstdint>
#include <cstring>

using Decimal = unsigned long long;

static inline double d_from(Decimal x) {
    union { uint64_t u; double d; } v{ x };
    return v.d;
}
static inline Decimal d_to(double d) {
    union { uint64_t u; double d; } v{ 0 };
    v.d = d;
    return v.u;
}

extern "C" Decimal __bid64_add(Decimal a, Decimal b, unsigned int /*ctx*/, unsigned int* flags) {
    if (flags) { *flags = 0; }
    return d_to(d_from(a) + d_from(b));
}
extern "C" Decimal __bid64_sub(Decimal a, Decimal b, unsigned int /*ctx*/, unsigned int* flags) {
    if (flags) { *flags = 0; }
    return d_to(d_from(a) - d_from(b));
}
extern "C" Decimal __bid64_mul(Decimal a, Decimal b, unsigned int /*ctx*/, unsigned int* flags) {
    if (flags) { *flags = 0; }
    return d_to(d_from(a) * d_from(b));
}
extern "C" Decimal __bid64_div(Decimal a, Decimal b, unsigned int /*ctx*/, unsigned int* flags) {
    if (flags) { *flags = 0; }
    double db = d_from(b);
    return d_to(d_from(a) / db);
}
extern "C" double __bid64_to_binary64(Decimal a, unsigned int /*ctx*/, unsigned int* flags) {
    if (flags) { *flags = 0; }
    return d_from(a);
}
extern "C" Decimal __binary64_to_bid64(double d, unsigned int /*ctx*/, unsigned int* flags) {
    if (flags) { *flags = 0; }
    return d_to(d);
}
extern "C" Decimal __bid64_from_string(char* s, unsigned int /*ctx*/, unsigned int* flags) {
    if (flags) { *flags = 0; }
    if (!s) { return d_to(0.0); }
    char* end = nullptr; errno = 0; double v = std::strtod(s, &end);
    (void)end; return d_to(v);
}
extern "C" void __bid64_to_string(char* buf, Decimal v, unsigned int* flags) {
    if (flags) { *flags = 0; }
    if (!buf) { return; }
    std::snprintf(buf, 64, "%.17g", d_from(v));
}
