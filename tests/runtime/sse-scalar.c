/* sse-scalar.c: a scalar SSE operation keeps the upper part of its first operand.
 *
 * On ARM a scalar operation clears it, so a translator inserts the result into the old register, unless it knows that
 * the upper part is zero anyway. This test runs each operation on every pair of a set of special values (signed zeros,
 * denormals, infinities, NaNs with payloads) with the first operand coming from
 *   - a load of the whole register, with a pattern in the upper part, which has to survive,
 *   - MOVSS, MOVSD or XORPS, which leave zeros there,
 *   - a copy, an AND, an OR or XOR with a constant that changes the upper part,
 *   - different branches that meet, and a loop that puts a pattern there in its second round,
 *   - a call that changes the register.
 * The low part must not depend on the way, and the upper part must be exactly what x86 leaves. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef struct { uint64_t q[2]; } v128 __attribute__((aligned(16)));
static const uint32_t F[] = { 0, 0x80000000, 1, 0x80000001, 0x007fffff, 0x807fffff, 0x00800000, 0x3f800000, 0xbf800000, 0x40490fdb, 0x7f7fffff, 0x7f800000,
    0xff800000, 0x7fc00000, 0xffc00000, 0x7fc12345, 0xffc54321, 0x7f812345, 0xff854321, 0x4b7fffff, 0x33800000, 0xc2f6e979, 0x5f000000 };
static const uint64_t D[] = { 0, 1ull << 63, 1, (1ull << 63) | 1, 0x000fffffffffffffull, 0x0010000000000000ull, 0x3ff0000000000000ull, 0xbff0000000000000ull,
    0x400921fb54442d18ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull,
    0x7ff8000012345678ull, 0xfff8000087654321ull, 0x7ff0000012345678ull, 0xfff0000087654321ull, 0x380fffffe0000000ull, 0x47efffffe0000000ull, 0xc1d0000000200000ull };
static const v128 signs = {{ 0x8000000080000000ull, 0x8000000080000000ull }}, ones = {{ ~0ull, ~0ull }}, low32 = {{ 0xffffffffull, 0 }}, low64 = {{ ~0ull, 0 }};
static const v128 pattern = {{ 0x1122334455667788ull, 0x99aabbccddeeff00ull }};
static int failures; static uint64_t sum = 1469598103934665603ull;
static void add(uint64_t v) { sum ^= v; sum *= 1099511628211ull; }
static void bad(const char *op, const char *way, v128 a, v128 b, v128 got, v128 want)
{
    if (++failures <= 20) printf("%s %s: %016llx op %016llx gives %016llx:%016llx, not %016llx:%016llx\n", op, way, (unsigned long long)a.q[0],
        (unsigned long long)b.q[0], (unsigned long long)got.q[1], (unsigned long long)got.q[0], (unsigned long long)want.q[1], (unsigned long long)want.q[0]);
}
__asm__(".text\n.p2align 4\ndirty_xmm0: shufps $0x44, %xmm0, %xmm0\n ret\nclean_xmm0: movaps low32(%rip), %xmm3\n andps %xmm3, %xmm0\n ret\n");
/* One operation. INS is for example "addss", MOV the load that clears the upper part, KEEP the size of the scalar. SRC2 is the size of the second operand.
 * b is read from memory in some ways and from a register in others. */
#define OP(name, INS, MOV, MOV2, MASK, HALF, KEEP) static void name(v128 a, v128 b) { \
    v128 r, w, k = { { KEEP == 4 ? (a.q[0] & 0xffffffffull) | (pattern.q[0] & ~0xffffffffull) : a.q[0], pattern.q[1] } }; \
    const uint64_t m = KEEP == 4 ? 0xffffffffull : ~0ull; \
    /* the whole register: the insert */ \
    __asm__ volatile("movups %2, %%xmm1\n movups %1, %%xmm0\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(k), "m"(b) : "xmm0", "xmm1"); \
    w.q[0] = (k.q[0] & ~m) | (r.q[0] & m); w.q[1] = k.q[1]; if (memcmp(&r, &w, 16)) bad(INS, "whole", k, b, r, w); \
    add(r.q[0]); const uint64_t low = r.q[0] & m; w.q[0] = low; w.q[1] = 0; \
    __asm__ volatile("movups %2, %%xmm1\n " MOV " %1, %%xmm0\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(a), "m"(b) : "xmm0", "xmm1"); \
    if (memcmp(&r, &w, 16)) bad(INS, "load", a, b, r, w); \
    __asm__ volatile(MOV " %1, %%xmm0\n " INS " %2, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(a), "m"(b) : "xmm0"); \
    if (memcmp(&r, &w, 16)) bad(INS, "load, memory", a, b, r, w); \
    __asm__ volatile(MOV " %1, %%xmm2\n movups %2, %%xmm1\n movaps %%xmm2, %%xmm0\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(a), "m"(b) : "xmm0", "xmm1", "xmm2"); \
    if (memcmp(&r, &w, 16)) bad(INS, "copy", a, b, r, w); \
    __asm__ volatile("movups %1, %%xmm0\n andps %3, %%xmm0\n movups %2, %%xmm1\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(k), "m"(b), "m"(MASK) : "xmm0", "xmm1"); \
    if (memcmp(&r, &w, 16)) bad(INS, "and", a, b, r, w); \
    /* twice the sign of all four parts: the upper part is not zero in between */ \
    { v128 n, x; __asm__ volatile(MOV " %1, %%xmm0\n xorps %3, %%xmm0\n movups %2, %%xmm1\n movaps %%xmm0, %%xmm2\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0\n movups %%xmm2, %4" : "=m"(r) : "m"(a), "m"(b), "m"(signs), "m"(n) : "xmm0", "xmm1", "xmm2", "memory"); \
      __asm__ volatile("movups %2, %%xmm1\n movups %1, %%xmm0\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" : "=m"(x) : "m"(n), "m"(b) : "xmm0", "xmm1"); \
      if (memcmp(&r, &x, 16) || r.q[1] != signs.q[1]) bad(INS, "xor", n, b, r, x); } \
    { v128 x = { { (a.q[0] & m) | (pattern.q[0] & ~m), pattern.q[1] } }; __asm__ volatile(MOV " %1, %%xmm0\n movups %3, %%xmm3\n orps %%xmm3, %%xmm0\n movups %2, %%xmm1\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" \
        : "=m"(r) : "m"(a), "m"(b), "m"(x) : "xmm0", "xmm1", "xmm3"); w.q[0] = (x.q[0] & ~m) | low; w.q[1] = x.q[1]; if (memcmp(&r, &w, 16)) bad(INS, "or", a, b, r, w); w.q[0] = low; w.q[1] = 0; } \
    /* the same operand twice, and the destination as the second operand of the next one */ \
    { v128 x; __asm__ volatile("movups %1, %%xmm0\n " INS " %%xmm0, %%xmm0\n movups %%xmm0, %0" : "=m"(x) : "m"(k) : "xmm0"); \
      __asm__ volatile(MOV " %1, %%xmm0\n " INS " %%xmm0, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(a) : "xmm0"); x.q[0] &= m; x.q[1] = 0; if (memcmp(&r, &x, 16)) bad(INS, "itself", a, a, r, x); } \
    /* two ways that meet, one with zeros and one with a pattern */ \
    for (int way = 0; way < 2; way++) { __asm__ volatile("movups %2, %%xmm1\n test %3, %3\n jne 1f\n " MOV " %1, %%xmm0\n jmp 2f\n1: movups %4, %%xmm0\n2: " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" \
        : "=m"(r) : "m"(a), "m"(b), "r"(way), "m"(k) : "xmm0", "xmm1", "cc"); v128 x = w; if (way) { x.q[0] = (k.q[0] & ~m) | low; x.q[1] = k.q[1]; } if (memcmp(&r, &x, 16)) bad(INS, way ? "meet, whole" : "meet, load", a, b, r, x); } \
    /* a loop: zeros in the first round, a copy of the low half above in the later ones */ \
    { v128 o[3], x, y; __asm__ volatile("movups %2, %%xmm1\n " MOV " %1, %%xmm0\n xor %%eax, %%eax\n1: " INS " %%xmm1, %%xmm0\n movups %%xmm0, (%3,%%rax)\n shufps $0x44, %%xmm0, %%xmm0\n add $16, %%rax\n cmp $48, %%rax\n jne 1b" \
        : "=m"(o) : "m"(a), "m"(b), "r"(o) : "xmm0", "xmm1", "rax", "cc", "memory"); if (memcmp(&o[0], &w, 16)) bad(INS, "loop, first", a, b, o[0], w); \
      for (int i = 1; i < 3; i++) { x.q[0] = x.q[1] = o[i - 1].q[0]; __asm__ volatile("movups %2, %%xmm1\n movups %1, %%xmm0\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" : "=m"(y) : "m"(x), "m"(b) : "xmm0", "xmm1"); \
        if (memcmp(&o[i], &y, 16) || o[i].q[1] != x.q[1]) bad(INS, "loop, later", x, b, o[i], y); } } \
    /* a loop that never puts anything there */ \
    { v128 x, y = w; __asm__ volatile("movups %2, %%xmm1\n " MOV " %1, %%xmm0\n mov $3, %%eax\n1: " INS " %%xmm1, %%xmm0\n dec %%eax\n jne 1b\n movups %%xmm0, %0" : "=m"(x) : "m"(a), "m"(b) : "xmm0", "xmm1", "rax", "cc"); \
      for (int i = 0; i < 2; i++) { y.q[1] = ~0ull; __asm__ volatile("movups %2, %%xmm1\n movups %1, %%xmm0\n " INS " %%xmm1, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(y), "m"(b) : "xmm0", "xmm1"); y = r; } \
      y.q[0] &= m; y.q[1] = 0; if (memcmp(&x, &y, 16)) bad(INS, "loop, zeros", a, b, x, y); } \
    /* a function that puts something there */ \
    { v128 x, y; __asm__ volatile("lea -256(%%rsp), %%rsp\n " MOV " %1, %%xmm0\n call dirty_xmm0\n movups %2, %%xmm1\n movaps %%xmm0, %%xmm2\n " INS " %%xmm1, %%xmm0\n lea 256(%%rsp), %%rsp\n movups %%xmm0, %0\n movups %%xmm2, %3" \
        : "=m"(x) : "m"(a), "m"(b), "m"(y) : "xmm0", "xmm1", "xmm2", "cc", "memory"); w.q[0] = low | (y.q[0] & ~m); w.q[1] = y.q[1]; if (memcmp(&x, &w, 16)) bad(INS, "call", y, b, x, w); } }
#define SS(n, i) OP(n, i, "movss", "movss", low32, 0, 4)
#define SD(n, i) OP(n, i, "movsd", "movsd", low64, 0, 8)
SS(addss, "addss") SS(subss, "subss") SS(mulss, "mulss") SS(divss, "divss") SS(minss, "minss") SS(maxss, "maxss") SS(sqrtss, "sqrtss") SS(rcpss, "rcpss") SS(rsqrtss, "rsqrtss")
SS(cmpss, "cmpltss") SS(cmpneq, "cmpneqss") SS(cmpunord, "cmpunordss") SS(roundss, "roundss $1,") SS(cvtsd2ss, "cvtsd2ss") SD(cvtss2sd, "cvtss2sd")
SD(addsd, "addsd") SD(subsd, "subsd") SD(mulsd, "mulsd") SD(divsd, "divsd") SD(minsd, "minsd") SD(maxsd, "maxsd") SD(sqrtsd, "sqrtsd") SD(cmpsd, "cmplesd") SD(roundsd, "roundsd $2,")
/* the integer conversions take their source from a general register */
static void convert(int64_t i)
{
    v128 r, s; const v128 p = pattern;
#define CVT(ins, reg, m) \
    __asm__ volatile("movups %1, %%xmm0\n " ins " %" reg "2, %%xmm0\n movups %%xmm0, %0" : "=m"(r) : "m"(p), "r"(i) : "xmm0"); \
    __asm__ volatile("xorps %%xmm0, %%xmm0\n " ins " %" reg "1, %%xmm0\n movups %%xmm0, %0" : "=m"(s) : "r"(i) : "xmm0"); add(r.q[0]); \
    if (r.q[1] != p.q[1] || (r.q[0] & ~(m)) != (p.q[0] & ~(m)) || s.q[1] || s.q[0] != (r.q[0] & (m))) { v128 a = { { i, 0 } }; bad(ins, "convert", a, a, r, s); }
    CVT("cvtsi2ssl", "k", 0xffffffffull) CVT("cvtsi2ssq", "", 0xffffffffull) CVT("cvtsi2sdl", "k", ~0ull) CVT("cvtsi2sdq", "", ~0ull)
}
int main(void)
{
    static void (*const fs[])(v128, v128) = { addss, subss, mulss, divss, minss, maxss, sqrtss, rcpss, rsqrtss, cmpss, cmpneq, cmpunord, roundss };
    static void (*const fd[])(v128, v128) = { addsd, subsd, mulsd, divsd, minsd, maxsd, sqrtsd, cmpsd, roundsd };
    enum { NF = sizeof F / sizeof *F, ND = sizeof D / sizeof *D }; int n = 0;
    for (unsigned mx = 0; mx < 4; mx++) { /* default, flush to zero, denormals are zero, both */
        unsigned csr = 0x1f80 | (mx & 1 ? 0x8000 : 0) | (mx & 2 ? 0x40 : 0); __asm__ volatile("ldmxcsr %0" : : "m"(csr));
        for (int i = 0; i < NF; i++) for (int j = 0; j < NF; j++) { v128 a = { { F[i], 0 } }, b = { { F[j] | (uint64_t)F[(i + j) % NF] << 32, ~0ull } }; for (unsigned k = 0; k < sizeof fs / sizeof *fs; k++, n++) fs[k](a, b); }
        for (int i = 0; i < ND; i++) for (int j = 0; j < ND; j++) { v128 a = { { D[i], 0 } }, b = { { D[j], ~0ull } }; for (unsigned k = 0; k < sizeof fd / sizeof *fd; k++, n++) fd[k](a, b); }
        for (int i = 0; i < NF; i++) for (int j = 0; j < ND; j++, n++) { v128 a = { { F[i], 0 } }, b = { { D[j], ~0ull } }; cvtsd2ss(a, b); v128 c = { { D[j], 0 } }, d = { { F[i], ~0ull } }; cvtss2sd(c, d); }
        for (int i = 0; i < 64; i++, n++) { convert(1ll << i); convert(-(1ll << i)); convert((1ll << i) - 1); }
    }
    unsigned csr = 0x1f80; __asm__ volatile("ldmxcsr %0" : : "m"(csr));
    printf("%s: scalar SSE, %d combinations, %d failures, results %016llx\n", failures ? "FAIL" : "PASS", n, failures, (unsigned long long)sum); return failures != 0;
}
