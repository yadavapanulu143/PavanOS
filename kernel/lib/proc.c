#include <proc.h>

#include <kstring.h>
#include <wait_queue.h>

static const char *const state_names[] = {
    "FREE", "READY", "RUNNING", "BLOCKED", "TERMINATED",
};

void proc_table_init(struct proc_table *table)
{
    if (table == NULL)
        return;

    memset(table, 0, sizeof(*table));

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        table->slots[i].pid = 0;
        table->slots[i].state = PROC_FREE;
        table->slots[i].name[0] = '\0';
        table->slots[i].next = NULL;
    }

    table->live = 0;
    table->next_pid = 2;   /* 0 is the idle thread, 1 the boot context */
}

const char *proc_state_name(enum proc_state state)
{
    if (state > PROC_TERMINATED)
        return "?";

    return state_names[state];
}

bool proc_name_valid(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return false;

    size_t length = strlen(name);

    if (length >= PROC_NAME_MAX)
        return false;

    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (c < 0x20 || c > 0x7E)
            return false;
    }

    return true;
}

static void proc_clear(struct process *process)
{
    if (process->wait_queue != NULL)
        wait_queue_remove(process->wait_queue, process);

    memset(process, 0, sizeof(*process));
    process->state = PROC_FREE;
}

static struct process *free_slot(struct proc_table *table)
{
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (table->slots[i].state == PROC_FREE)
            return &table->slots[i];
    }

    return NULL;
}

static bool pid_in_use(const struct proc_table *table, uint32_t pid)
{
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (table->slots[i].state != PROC_FREE && table->slots[i].pid == pid)
            return true;
    }

    return false;
}

static void fill_slot(struct process *process, uint32_t pid, const char *name,
                      uint32_t flags)
{
    memset(process, 0, sizeof(*process));

    process->pid = pid;
    process->state = PROC_READY;
    process->flags = flags;
    process->start.entry = NULL;
    process->start.arg = NULL;
    process->stack_base = 0;
    process->stack_size = 0;
    process->rsp = 0;
    process->wake_tick = 0;
    process->cpu_ticks = 0;
    process->switches = 0;
    process->slice_ticks = 0;
    process->entry_align = 0;
    process->exit_code = 0;
    process->next = NULL;

    size_t length = strlen(name);

    if (length >= PROC_NAME_MAX)
        length = PROC_NAME_MAX - 1;

    memcpy(process->name, name, length);
    process->name[length] = '\0';
}

struct process *proc_create_fixed(struct proc_table *table, uint32_t pid,
                                  const char *name, uint32_t flags)
{
    if (table == NULL || !proc_name_valid(name) || pid_in_use(table, pid))
        return NULL;

    struct process *process = free_slot(table);

    if (process == NULL)
        return NULL;

    fill_slot(process, pid, name, flags);
    table->live++;

    return process;
}

struct process *proc_create(struct proc_table *table, const char *name,
                            uint32_t flags)
{
    if (table == NULL || !proc_name_valid(name))
        return NULL;

    struct process *process = free_slot(table);

    if (process == NULL)
        return NULL;

    /* Hand out pids in order and skip the ones still alive after a wrap. */
    for (uint32_t attempt = 0; attempt < PROC_MAX + 1u; attempt++) {
        uint32_t pid = table->next_pid;

        table->next_pid++;
        if (table->next_pid < 2)
            table->next_pid = 2;

        if (!pid_in_use(table, pid)) {
            fill_slot(process, pid, name, flags);
            table->live++;
            return process;
        }
    }

    return NULL;
}

struct process *proc_lookup(struct proc_table *table, uint32_t pid)
{
    if (table == NULL)
        return NULL;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (table->slots[i].state != PROC_FREE && table->slots[i].pid == pid)
            return &table->slots[i];
    }

    return NULL;
}

struct process *proc_at(struct proc_table *table, uint32_t index)
{
    if (table == NULL || index >= PROC_MAX)
        return NULL;

    return &table->slots[index];
}

bool proc_transition_allowed(enum proc_state from, enum proc_state to)
{
    switch (from) {
    case PROC_FREE:
        return to == PROC_READY;
    case PROC_READY:
        return to == PROC_RUNNING || to == PROC_TERMINATED;
    case PROC_RUNNING:
        return to == PROC_READY || to == PROC_BLOCKED || to == PROC_TERMINATED;
    case PROC_BLOCKED:
        return to == PROC_READY || to == PROC_TERMINATED;
    case PROC_TERMINATED:
        return to == PROC_FREE;
    default:
        return false;
    }
}

int proc_set_state(struct proc_table *table, struct process *process,
                   enum proc_state next)
{
    if (process == NULL || next > PROC_TERMINATED)
        return PROC_EINVAL;

    if (!proc_transition_allowed(process->state, next))
        return PROC_EBADSTATE;

    if (next == PROC_FREE) {
        proc_clear(process);

        if (table != NULL && table->live > 0)
            table->live--;

        return PROC_OK;
    }

    process->state = next;

    if (next == PROC_RUNNING)
        process->slice_ticks = 0;

    return PROC_OK;
}

/* Destroy a slot from any state. Used for the reaper and for cleaning up a
 * half-built process, so it bypasses the state machine on purpose. */
int proc_release(struct proc_table *table, struct process *process)
{
    if (process == NULL)
        return PROC_EINVAL;

    if (process->state == PROC_FREE)
        return PROC_EBADSTATE;

    proc_clear(process);

    if (table != NULL && table->live > 0)
        table->live--;

    return PROC_OK;
}

uint32_t proc_count_state(const struct proc_table *table, enum proc_state state)
{
    uint32_t count = 0;

    if (table == NULL)
        return 0;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (table->slots[i].state == state)
            count++;
    }

    return count;
}

uint32_t proc_live_count(const struct proc_table *table)
{
    return table != NULL ? table->live : 0;
}

struct process *proc_find_child(struct proc_table *table, uint32_t parent_pid,
                                uint32_t pid, bool terminated_only)
{
    if (table == NULL || parent_pid == 0)
        return NULL;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct process *process = &table->slots[i];

        if (process->state == PROC_FREE)
            continue;

        if (process->parent_pid != parent_pid)
            continue;

        if (pid != PROC_WAIT_ANY && process->pid != pid)
            continue;

        if (terminated_only && process->state != PROC_TERMINATED)
            continue;

        return process;
    }

    return NULL;
}

uint32_t proc_child_count(const struct proc_table *table, uint32_t parent_pid)
{
    uint32_t count = 0;

    if (table == NULL || parent_pid == 0)
        return 0;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        const struct process *process = &table->slots[i];

        if (process->state != PROC_FREE && process->parent_pid == parent_pid)
            count++;
    }

    return count;
}

uint32_t proc_orphan_children(struct proc_table *table, uint32_t parent_pid)
{
    uint32_t count = 0;

    if (table == NULL || parent_pid == 0)
        return 0;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct process *process = &table->slots[i];

        if (process->state == PROC_FREE)
            continue;

        if (process->parent_pid != parent_pid)
            continue;

        process->parent_pid = 0;
        count++;
    }

    return count;
}

bool proc_parent_can_wait(struct proc_table *table,
                          const struct process *child)
{
    if (table == NULL || child == NULL || child->parent_pid == 0)
        return false;

    struct process *parent = proc_lookup(table, child->parent_pid);

    if (parent == NULL || parent == child)
        return false;

    if ((parent->flags & PROC_FLAG_USER) == 0)
        return false;

    return parent->state != PROC_TERMINATED;
}
