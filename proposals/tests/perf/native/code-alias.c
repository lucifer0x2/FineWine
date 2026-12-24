/* code-alias.c: two ways to change code and run it on macOS, 20,000 times each.
 *
 * Memory is never writable and executable at once. Either one mapping is switched back and forth, which is what FineWine
 * does on faults, or the same memory is mapped twice, once to write and once to run. Prints the time for each and how many
 * results were wrong. The second way needs mach_vm_remap() to be allowed for the program's signature.
 *
 * The order of the second way matters for memory that is first used later, as a code buffer is. If the first mapping is made
 * executable after the second one exists, both stay in place. If before, macOS takes the page out of one mapping each time the
 * other is used: two page faults for each change, and nothing is won.
 *
 * clang -O2 -o code-alias code-alias.c && ./code-alias */
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/resource.h>

enum { COUNT = 20000, PAGE = 16384, SIZE = 1 << 24 };
typedef int (*function)(void);

static double now(void)
{
    static mach_timebase_info_data_t base;
    if (!base.denom) mach_timebase_info(&base);
    return (double)mach_absolute_time()*base.numer/base.denom/1e3;
}

static long faults(void)
{
    struct rusage usage;
    getrusage(RUSAGE_SELF, &usage);
    return usage.ru_minflt;
}

static void write_code(uint32_t *to, int number)
{
    to[0] = 0x52800000 | (uint32_t)(number & 0xffff) << 5; /* mov w0, number */
    to[1] = 0xd65f03c0;                                    /* ret */
}

static int wrong(uint32_t *code, int number)
{
    sys_icache_invalidate(code, 8);
    return ((function)code)() != (number & 0xffff);
}

static uint32_t *memory(void) { return mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); }

/* Changes 64 bytes further each time, so that new pages are used all the time. */
static int through_alias(int executable_first)
{
    uint32_t *code = memory();
    mach_vm_address_t alias = 0;
    vm_prot_t current, most;
    kern_return_t result;
    int i, bad = 0;
    double begin;
    long before;
    if (executable_first) mprotect(code, SIZE, PROT_READ | PROT_EXEC);
    result = mach_vm_remap(mach_task_self(), &alias, SIZE, 0, VM_FLAGS_ANYWHERE, mach_task_self(), (mach_vm_address_t)code,
                           FALSE, &current, &most, VM_INHERIT_NONE);
    if (!result) result = mach_vm_protect(mach_task_self(), alias, SIZE, FALSE, VM_PROT_READ | VM_PROT_WRITE);
    if (result || mprotect(code, SIZE, PROT_READ | PROT_EXEC)) { printf("a writable alias is refused: %d\n", result); return 1; }
    begin = now();
    before = faults();
    for (i = 0; i < COUNT; ++i) { write_code((uint32_t *)alias + i * 16, i); bad += wrong(code + i * 16, i); }
    printf("written through an alias, executable %s: %.2f us each, %.2f page faults, %d wrong\n",
           executable_first ? "before it" : "after it ", (now() - begin)/COUNT, (double)(faults() - before)/COUNT, bad);
    return bad;
}

int main(void)
{
    uint32_t *code = memory();
    int i, bad = 0;
    double begin = now();
    for (i = 0; i < COUNT; ++i)
    {
        mprotect(code, PAGE, PROT_READ | PROT_WRITE);
        write_code(code, i);
        if (mprotect(code, PAGE, PROT_READ | PROT_EXEC)) { perror("mprotect"); return 1; }
        bad += wrong(code, i);
    }
    printf("switched with mprotect: %.2f us each, %d wrong\n", (now() - begin)/COUNT, bad);
    bad += through_alias(1);
    bad += through_alias(0);
    return bad != 0;
}
