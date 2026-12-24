/* returns.c: calls that return, calls that don't, and suspending a thread among them.
 *
 * A translator keeps a stack of its own with the places calls return to. A return whose address matches the top of
 * it goes there directly. Programs also return elsewhere: they change the return address, drop frames, use RET as a
 * jump or jump to the instruction behind a call. And a thread that runs only through returns, or through jumps to
 * such a place, still has to stop when another thread suspends it, with registers that make sense.
 * Prints "PASS" and the number of suspends. A watchdog ends the program after 60 seconds without an answer. */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
static volatile LONG64 count; static volatile LONG stop;
extern uint64_t odd_returns(uint64_t); extern void loop_jump(void), loop_ret(void), loop_call(void), loop_deep(void), loops_end(void);
__asm__(".text\n.p2align 4\n"
 /* rax: a sum over ways to return; rcx: rounds */
 "odd_returns: push %rbx\n xor %eax, %eax\n1:\n"
 " call 2f\n add $1, %rax\n jmp 3f\n2: ret\n3:\n"                                      /* the usual way */
 " call 4f\n add $1000000, %rax\n4: pop %rdx\n lea 3b(%rip), %rbx\n add $10, %rax\n"     /* call to get the address, no return */
 " lea 5f(%rip), %rdx\n push %rdx\n ret\n add $1000000, %rax\n5: add $100, %rax\n"       /* return as a jump */
 " call 6f\n add $1000000, %rax\n nop\n jmp 7f\n6: lea 7f(%rip), %rdx\n mov %rdx, (%rsp)\n ret\n7: add $1000, %rax\n" /* another return address */
 " call 8f\n jmp 10f\n8: call 9f\n add $1000000, %rax\n9: add $8, %rsp\n ret\n10: add $10000, %rax\n"  /* a frame dropped */
 " call 11f\n jmp 12f\n11: sub $16, %rsp\n add $16, %rsp\n mov (%rsp), %rdx\n add $8, %rsp\n jmp *%rdx\n12: add $100000, %rax\n" /* a jump instead of a return */
 " dec %rcx\n jne 1b\n pop %rbx\n ret\n"
 ".p2align 4\nleaf: ret\n"
 /* after the first call only a jump to the place behind it */
 ".p2align 4\nloop_jump: sub $40, %rsp\n call leaf\n1: incq count(%rip)\n cmpl $0, stop(%rip)\n jne 2f\n lea 1b(%rip), %rax\n jmp *%rax\n2: add $40, %rsp\n ret\n"
 /* the same with a return that nothing called for */
 ".p2align 4\nloop_ret: sub $40, %rsp\n call leaf\n1: incq count(%rip)\n cmpl $0, stop(%rip)\n jne 2f\n lea 1b(%rip), %rax\n push %rax\n ret\n2: add $40, %rsp\n ret\n"
 /* calls and returns without a loop branch of its own: each round calls through a register */
 ".p2align 4\nloop_call: sub $40, %rsp\n lea leaf(%rip), %r8\n1: call *%r8\n incq count(%rip)\n call leaf\n cmpl $0, stop(%rip)\n je 1b\n add $40, %rsp\n ret\n"
 /* a long way down and a long way up again: up there are returns only */
 ".p2align 4\nloop_deep: sub $40, %rsp\n1: mov $3000, %ecx\n call down\n incq count(%rip)\n cmpl $0, stop(%rip)\n je 1b\n add $40, %rsp\n ret\n"
 "down: dec %ecx\n je 1f\n call down\n inc %r9\n1: ret\n"
 "loops_end: ret\n");
static DWORD WINAPI run(void *fn) { ((void (*)(void))fn)(); return 0; }
static volatile LONG alive; static DWORD WINAPI watchdog(void *unused) { for (;;) { LONG seen = alive; Sleep(60000); if (seen == alive) { printf("FAIL: no answer for 60 seconds\n"); fflush(stdout); TerminateProcess(GetCurrentProcess(), 3); } } }
static uint64_t depth(unsigned n, volatile uint64_t *p) { volatile uint64_t here = n; if (!n) return *p - 1; /* the caller's n is 1 */ uint64_t r = depth(n - 1, &here) + 1; return r + (here - n); }
int main(void)
{
    static const struct { const char *name; void (*fn)(void); } loops[] = { { "jump behind a call", loop_jump }, { "return as a jump", loop_ret }, { "calls", loop_call }, { "deep returns", loop_deep } };
    int failures = 0, suspends = 0; CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
    for (int i = 0; i < 3; i++) { uint64_t r = odd_returns(100000), want = 100000ull * 111111; if (r != want) { failures++; printf("odd returns: %llu, not %llu\n", (unsigned long long)r, (unsigned long long)want); } alive++; }
    { volatile uint64_t zero = 0; for (int i = 0; i < 20; i++) if (depth(8000, &zero) != 8000) { failures++; printf("deep recursion\n"); } alive++; }
    for (int l = 0; l < 4; l++) {
        stop = 0; count = 0; HANDLE t = CreateThread(NULL, 0, run, loops[l].fn, 0, NULL); while (count < 1000) Sleep(0);
        for (int i = 0; i < 300; i++) {
            CONTEXT c = { .ContextFlags = CONTEXT_FULL }; if (SuspendThread(t) == (DWORD)-1 || !GetThreadContext(t, &c)) { failures++; printf("%s: suspend %lu\n", loops[l].name, GetLastError()); break; }
            const LONG64 a = count; if (c.Rip < (DWORD64)odd_returns || c.Rip > (DWORD64)loops_end) { failures++; if (failures < 20) printf("%s: rip %llx outside of %p to %p\n", loops[l].name, c.Rip, odd_returns, loops_end); }
            if (i % 50 == 0) { Sleep(2); if (count != a) { failures++; printf("%s: runs while suspended\n", loops[l].name); } }
            ResumeThread(t); suspends++; alive++; if (i % 10 == 0) { LONG64 b = count; for (int w = 0; w < 2000 && count == b; w++) Sleep(1); if (count == b) { failures++; printf("%s: does not go on\n", loops[l].name); break; } }
        }
        stop = 1; if (WaitForSingleObject(t, 20000)) { failures++; printf("%s: does not end\n", loops[l].name); } CloseHandle(t);
    }
    printf("%s: odd returns and %d suspends, %d failures\n", failures ? "FAIL" : "PASS", suspends, failures); return failures != 0;
}
