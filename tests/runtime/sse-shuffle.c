/* sse-shuffle.c: SHUFPS where one register is a copy of the other.
 *
 * Compilers write a shuffle of one vector as MOVAPS b, a; SHUFPS b, a, imm. A translator may use one source for both,
 * but only while neither register has changed since the copy. Every immediate runs in every situation below and is
 * compared with what x86 does; the source must be unchanged. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef struct { uint32_t v[4]; } v128 __attribute__((aligned(16)));
/* rcx: a, b; rdx: result, the other register */
#define WAY(name, code, out, other) __asm__(".text\n.p2align 6\n" #name ":\n.set imm, 0\n.rept 256\n.p2align 6\n movups (%rcx), %xmm0\n movups 16(%rcx), %xmm2\n" code \
    "\n movups " out ", (%rdx)\n movups " other ", 16(%rdx)\n ret\n.set imm, imm + 1\n.endr\n"); extern char name[];
WAY(copy,        "movaps %xmm0, %xmm1\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(copy_back,   "movaps %xmm0, %xmm1\n shufps $imm, %xmm1, %xmm0", "%xmm0", "%xmm1")
WAY(new_source,  "movaps %xmm0, %xmm1\n movaps %xmm2, %xmm0\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(new_copy,    "movaps %xmm0, %xmm1\n movaps %xmm2, %xmm1\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(part_source, "movaps %xmm0, %xmm1\n movss %xmm2, %xmm0\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(part_copy,   "movaps %xmm0, %xmm1\n movss %xmm2, %xmm1\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(twice,       "movaps %xmm0, %xmm1\n shufps $0x1b, %xmm0, %xmm1\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(chain,       "movaps %xmm0, %xmm3\n movaps %xmm3, %xmm1\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(there_back,  "movaps %xmm0, %xmm1\n movaps %xmm1, %xmm0\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(restored,    "movaps %xmm0, %xmm1\n movaps %xmm2, %xmm0\n movups (%rcx), %xmm0\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(old_copy,    "movaps %xmm0, %xmm1\n movaps %xmm2, %xmm0\n movaps %xmm0, %xmm3\n movaps %xmm3, %xmm0\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(late_copy,   "movaps %xmm0, %xmm3\n paddd %xmm2, %xmm0\n movaps %xmm3, %xmm1\n shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(other_block, "movaps %xmm0, %xmm1\n test %rcx, %rcx\n je 1f\n movaps %xmm2, %xmm0\n1: shufps $imm, %xmm0, %xmm1", "%xmm1", "%xmm0")
WAY(loop,        "mov $2, %eax\n movaps %xmm0, %xmm1\n1: movaps %xmm1, %xmm3\n shufps $imm, %xmm0, %xmm3\n movaps %xmm2, %xmm0\n dec %eax\n jne 1b\n movaps %xmm3, %xmm1", "%xmm1", "%xmm0")
WAY(from_memory, "movaps %xmm0, %xmm1\n movups 16(%rcx), %xmm3\n shufps $imm, %xmm3, %xmm1", "%xmm1", "%xmm0")
static v128 model(v128 d, v128 s, int i) { v128 r = { { d.v[i & 3], d.v[i >> 2 & 3], s.v[i >> 4 & 3], s.v[i >> 6 & 3] } }; return r; }
int main(void)
{
    const v128 in[2] = { { { 0x3f800000, 0x7f812345, 0x80000000, 0x00000001 } }, { { 0xffc54321, 0xdeadbeef, 0x11223344, 0x55667788 } } };
    const v128 a = in[0], b = in[1], as = { { b.v[0], a.v[1], a.v[2], a.v[3] } }, rev = { { a.v[3], a.v[2], a.v[1], a.v[0] } },
        sum = { { a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], a.v[3] + b.v[3] } };
    /* first operand, second operand, what the other register holds afterwards */
    const struct { const char *name; char *code; v128 d, s, other; } ways[] = {
        { "copy", copy, a, a, a }, { "copy, other direction", copy_back, a, a, a }, { "source changed", new_source, a, b, b }, { "copy changed", new_copy, b, a, a },
        { "part of the source changed", part_source, a, as, as }, { "part of the copy changed", part_copy, as, a, a }, { "shuffled twice", twice, rev, a, a },
        { "copy of a copy", chain, a, a, a }, { "copied back", there_back, a, a, a }, { "source loaded again", restored, a, a, a }, { "copy of an older value", old_copy, a, b, b },
        { "source changed before the second copy", late_copy, a, sum, sum },
        { "source changed in another block", other_block, a, b, b }, { "source changed in a loop", loop, a, b, b }, { "second operand from memory", from_memory, a, b, a } };
    int failures = 0, n = 0;
    for (int round = 0; round < 3; round++) for (size_t w = 0; w < sizeof ways / sizeof *ways; w++) for (int i = 0; i < 256; i++, n++) {
        /* the entries have the same size within a way: 64 or 128 bytes */
        static size_t step[32]; if (!step[w]) { const unsigned char *p = (const unsigned char *)ways[w].code; size_t s = 64; while (memcmp(p + s, p, 7)) s += 64; step[w] = s; }
        v128 out[2], want = model(ways[w].d, ways[w].s, i); ((void (*)(const v128 *, v128 *))(ways[w].code + step[w] * i))(in, out);
        if (memcmp(&out[0], &want, 16) || memcmp(&out[1], &ways[w].other, 16)) if (++failures <= 20)
            printf("%s, $0x%02x: %08x %08x %08x %08x, not %08x %08x %08x %08x\n", ways[w].name, i, out[0].v[0], out[0].v[1], out[0].v[2], out[0].v[3], want.v[0], want.v[1], want.v[2], want.v[3]);
    }
    printf("%s: SHUFPS of copies, %d shuffles, %d failures\n", failures ? "FAIL" : "PASS", n, failures); return failures != 0;
}
