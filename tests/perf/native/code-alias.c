/* code-alias.c: two ways to change code and run it on macOS, 20,000 times each.
 *
 * Memory is never writable and executable at once. Either one mapping is switched back and forth, which is what FineWine
 * does on faults, or the same memory is mapped twice, once to write and once to run. Prints the time for each and how many
 * results were wrong. The second way needs mach_vm_remap() to be allowed for the program's signature.
 *
 * clang -O2 -o code-alias code-alias.c && ./code-alias */
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>

enum { COUNT = 20000, PAGE = 16384, SIZE = 1 << 24 };
typedef int (*function)(void);

static double now(void)
{
    static mach_timebase_info_data_t base;
    if (!base.denom) mach_timebase_info(&base);
    return (double)mach_absolute_time()*base.numer/base.denom/1e3;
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

int main(void)
{
    uint32_t *code = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    mach_vm_address_t alias = 0;
    vm_prot_t current, most;
    kern_return_t result;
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

    mprotect(code, PAGE, PROT_READ | PROT_WRITE);
    result = mach_vm_remap(mach_task_self(), &alias, SIZE, 0, VM_FLAGS_ANYWHERE, mach_task_self(), (mach_vm_address_t)code,
                           FALSE, &current, &most, VM_INHERIT_NONE);
    if (result || mprotect(code, SIZE, PROT_READ | PROT_EXEC)) { printf("a writable alias is refused: %d\n", result); return 1; }
    bad = 0;
    begin = now();
    for (i = 0; i < COUNT; ++i) { write_code((uint32_t *)alias, i); bad += wrong(code, i); }
    printf("written through an alias: %.2f us each, %d wrong\n", (now() - begin)/COUNT, bad);
    return bad != 0;
}
