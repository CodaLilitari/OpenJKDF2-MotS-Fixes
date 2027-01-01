/* Preloaded by scripts/compare_captures.py: a clock that repeats from run to run.
 *
 * The program's own monotonic clock moves 2 ms every time the program asks for it and
 * its calendar time stands still. Shared libraries keep the real ones, so a driver's
 * worker threads cannot disturb the count. */
#define _GNU_SOURCE
#include <link.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static uintptr_t programStart, programEnd;
static long long programMs = 1000000;

static int findProgram(struct dl_phdr_info* info, size_t size, void* unused)
{
    (void)size;
    (void)unused;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)* segment = &info->dlpi_phdr[i];
        if (segment->p_type == PT_LOAD && (segment->p_flags & PF_X)) {
            programStart = info->dlpi_addr + segment->p_vaddr;
            programEnd = programStart + segment->p_memsz;
        }
    }
    return 1; /* the first object is the program itself */
}

__attribute__((constructor)) static void start(void)
{
    dl_iterate_phdr(findProgram, NULL);
}

static int fromProgram(const void* caller)
{
    return (uintptr_t)caller >= programStart && (uintptr_t)caller < programEnd;
}

int clock_gettime(clockid_t clock, struct timespec* result)
{
    if (clock == CLOCK_MONOTONIC && fromProgram(__builtin_return_address(0))) {
        long long now = __sync_add_and_fetch(&programMs, 2);
        result->tv_sec = now / 1000;
        result->tv_nsec = (now % 1000) * 1000000;
        return 0;
    }
    return (int)syscall(SYS_clock_gettime, clock, result);
}

time_t time(time_t* result)
{
    struct timespec now = { 1760000000, 0 };
    if (!fromProgram(__builtin_return_address(0)))
        syscall(SYS_clock_gettime, CLOCK_REALTIME, &now);
    if (result)
        *result = now.tv_sec;
    return now.tv_sec;
}
