/* Task manager commands: TASKLIST, KILL, START and SCHED. */

#include <console.h>
#include <kstring.h>
#include <pit.h>
#include <shell_cmds.h>
#include <stdint.h>
#include <thread.h>

#define NAME_COLUMN 16

/* Kernel tasks that START can create. They are silent on purpose: the shell
 * keeps the console, so a task never interleaves output with a prompt. */
struct kernel_task {
    const char *name;
    void (*entry)(void *arg);
    const char *summary;
};

static volatile uint64_t task_count_spins;
static volatile uint64_t task_count_yields;
static volatile uint64_t task_count_sleeps;
static volatile uint64_t task_count_onces;

static void task_count(void *arg)
{
    (void)arg;

    for (;;) {
        task_count_spins++;
        __asm__ volatile("pause");
    }
}

static void task_yield(void *arg)
{
    (void)arg;

    for (;;) {
        task_count_yields++;
        thread_yield();
    }
}

static void task_sleep(void *arg)
{
    (void)arg;

    for (;;) {
        thread_sleep(25);
        task_count_sleeps++;
    }
}

static void task_once(void *arg)
{
    (void)arg;

    task_count_onces++;
    thread_exit(0);
}

static const struct kernel_task kernel_tasks[] = {
    { "COUNT", task_count, "busy loop, never yields" },
    { "ONCE",  task_once,  "runs once and exits" },
    { "SLEEP", task_sleep, "blocks for 25 ticks per iteration" },
    { "YIELD", task_yield, "yields the CPU every iteration" },
};

static const size_t kernel_task_count =
    sizeof(kernel_tasks) / sizeof(kernel_tasks[0]);

static void print_padded(const char *text, size_t width)
{
    size_t length = strlen(text);

    console_puts(text);

    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static void print_uint_right(uint64_t value, size_t width)
{
    char digits[21];
    size_t count = 0;

    if (value == 0) {
        digits[count++] = '0';
    } else {
        while (value > 0) {
            digits[count++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
    }

    for (size_t i = count; i < width; i++)
        console_putc(' ');

    while (count > 0)
        console_putc(digits[--count]);
}

static bool equals_ignore_case(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        char a = *left++;
        char b = *right++;

        if (a >= 'a' && a <= 'z')
            a = (char)(a - 'a' + 'A');

        if (b >= 'a' && b <= 'z')
            b = (char)(b - 'a' + 'A');

        if (a != b)
            return false;
    }

    return *left == '\0' && *right == '\0';
}

static void print_two_digits(uint32_t value)
{
    console_putc((char)('0' + (value / 10u) % 10u));
    console_putc((char)('0' + value % 10u));
}

static bool parse_pid(const char *text, uint32_t *pid)
{
    if (text == NULL || text[0] == '\0')
        return false;

    uint64_t value = 0;

    for (size_t i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9')
            return false;

        value = value * 10u + (uint64_t)(text[i] - '0');

        if (value > 0xFFFFFFFFull)
            return false;
    }

    *pid = (uint32_t)value;
    return true;
}

static void print_task_table(void)
{
    const struct proc_table *table = thread_table();
    const struct scheduler *sched = thread_scheduler();

    kprintf("Image Name      PID  State      CPU Ticks  Switches  Stack  "
            "Type    PPID\n");

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        const struct process *p = &table->slots[i];

        if (p->state == PROC_FREE)
            continue;

        print_padded(p->name, NAME_COLUMN);
        print_uint_right(p->pid, 3);
        console_puts("  ");
        print_padded(proc_state_name(p->state), 11);
        print_uint_right(p->cpu_ticks, 9);
        print_uint_right(p->switches, 10);
        console_puts("  ");

        if (p->stack_size == 0) {
            console_puts(p->state == PROC_TERMINATED ? "freed" : "boot");
        } else {
            print_uint_right(p->stack_size / 1024u, 4);
            console_puts(" KiB");
        }

        console_puts((p->flags & PROC_FLAG_USER) != 0 ? "  user" : "  kernel");
        print_uint_right(p->parent_pid, 8);

        if (p == sched->current)
            console_puts("  *");

        console_putc('\n');
    }
}

int cmd_tasklist(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    if (!thread_active()) {
        kprintf("The scheduler is not running.\n");
        return SHELL_CONTINUE;
    }

    print_task_table();
    return SHELL_CONTINUE;
}

int cmd_kill(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (args->count < 2) {
        kprintf("Usage: KILL <pid>\n");
        return SHELL_CONTINUE;
    }

    uint32_t pid;

    if (!parse_pid(args->argv[1], &pid)) {
        kprintf("Invalid PID: %s\n", args->argv[1]);
        return SHELL_CONTINUE;
    }

    int rc = thread_kill(pid);

    switch (rc) {
    case THREAD_OK:
        kprintf("Terminated process %u.\n", (unsigned)pid);
        break;
    case THREAD_EPERM:
        kprintf("Access is denied.\n");
        break;
    case THREAD_ENOENT:
        kprintf("Could not find process with PID %u.\n", (unsigned)pid);
        break;
    default:
        kprintf("%s\n", thread_status_string(rc));
        break;
    }

    return SHELL_CONTINUE;
}

static void list_kernel_tasks(void)
{
    kprintf("Kernel tasks:\n");

    for (size_t i = 0; i < kernel_task_count; i++) {
        kprintf("  ");
        print_padded(kernel_tasks[i].name, 8);
        kprintf("%s\n", kernel_tasks[i].summary);
    }
}

int cmd_start(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (args->count < 2) {
        list_kernel_tasks();
        return SHELL_CONTINUE;
    }

    for (size_t i = 0; i < kernel_task_count; i++) {
        if (!equals_ignore_case(kernel_tasks[i].name, args->argv[1]))
            continue;

        int pid = thread_spawn(kernel_tasks[i].name, kernel_tasks[i].entry, NULL);

        if (pid < 0) {
            kprintf("%s\n", thread_status_string(pid));
            return SHELL_CONTINUE;
        }

        kprintf("Started %s with PID %d.\n", kernel_tasks[i].name, pid);
        return SHELL_CONTINUE;
    }

    kprintf("'%s' is not a known kernel task.\n", args->argv[1]);
    list_kernel_tasks();
    return SHELL_CONTINUE;
}

int cmd_sched(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    const struct scheduler *sched = thread_scheduler();
    const struct proc_table *table = thread_table();
    const struct sched_stats *stats = &sched->stats;

    if (!thread_active()) {
        kprintf("The scheduler is not running.\n");
        return SHELL_CONTINUE;
    }

    uint64_t ticks = stats->ticks;
    uint32_t hz = pit_frequency();

    if (hz == 0)
        hz = THREAD_TIMER_HZ;

    if (ticks == 0)
        ticks = 1;

    uint64_t idle_percent = stats->idle_ticks * 100u / ticks;
    uint64_t seconds = stats->ticks / hz;
    uint64_t hundredths = (stats->ticks % hz) * 100u / hz;

    thread_check_stacks();

    kprintf("Scheduler statistics\n\n");
    kprintf("  policy            round-robin, %u ticks per slice\n",
            (unsigned)sched->slice_ticks);
    kprintf("  timer             PIT channel 0, %u Hz\n", (unsigned)hz);
    kprintf("  uptime            %u.", (unsigned)seconds);
    print_two_digits((uint32_t)hundredths);
    kprintf(" s (%u ticks)\n", (unsigned)stats->ticks);
    kprintf("  switches          %u (yields %u, preemptions %u, blocks %u)\n",
            (unsigned)stats->switches, (unsigned)stats->yields,
            (unsigned)stats->preemptions, (unsigned)stats->blocks);
    kprintf("  timeouts          %u timed wait queue expiries\n",
            (unsigned)stats->timeouts);
    kprintf("  tasks             live %u, ready %u, running %u, blocked %u, terminated %u\n",
            (unsigned)proc_live_count(table),
            (unsigned)proc_count_state(table, PROC_READY),
            (unsigned)proc_count_state(table, PROC_RUNNING),
            (unsigned)proc_count_state(table, PROC_BLOCKED),
            (unsigned)proc_count_state(table, PROC_TERMINATED));
    kprintf("  idle              %u ticks (%u%%)\n", (unsigned)stats->idle_ticks,
            (unsigned)idle_percent);
    kprintf("  stack entries     aligned %u, misaligned %u, overflows %u\n",
            (unsigned)stats->aligned_entries, (unsigned)stats->misaligned_entries,
            (unsigned)stats->stack_overflows);
    kprintf("  reaped            %u terminated processes\n", (unsigned)stats->reaps);
    kprintf("  task counters     COUNT %u, YIELD %u, SLEEP %u, ONCE %u\n",
            (unsigned)task_count_spins, (unsigned)task_count_yields,
            (unsigned)task_count_sleeps, (unsigned)task_count_onces);

    return SHELL_CONTINUE;
}
