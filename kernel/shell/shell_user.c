/* User mode commands: RUN and USERINFO. */

#include <console.h>
#include <fdtable.h>
#include <gdt.h>
#include <kstring.h>
#include <shell_cmds.h>
#include <stdint.h>
#include <thread.h>
#include <user.h>
#include <user_image.h>
#include <uspace.h>

static void print_padded(const char *text, size_t width)
{
    size_t length = strlen(text);

    console_puts(text);

    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static void print_uint_padded(uint64_t value, size_t width)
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

static void print_hex64(uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    char buffer[17];

    for (int i = 15; i >= 0; i--) {
        buffer[i] = digits[value & 0xFull];
        value >>= 4;
    }

    buffer[16] = '\0';
    console_puts("0x");
    console_puts(buffer);
}

static void list_programs(void)
{
    kprintf("User programs:\n");

    for (unsigned int i = 0; i < user_image_total(); i++) {
        const struct user_image *image = user_image_at(i);

        kprintf("  ");
        print_padded(image->name, 10);
        kprintf("%u bytes\n", image->size);
    }

    kprintf("Usage: RUN <program>\n");
}

int cmd_run(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (!thread_active() || !user_ready()) {
        kprintf("User mode is not available.\n");
        return SHELL_CONTINUE;
    }

    if (args->count < 2) {
        list_programs();
        return SHELL_CONTINUE;
    }

    const struct user_image *image = user_find(args->argv[1]);

    if (image == NULL) {
        kprintf("'%s' is not a known user program.\n", args->argv[1]);
        list_programs();
        return SHELL_CONTINUE;
    }

    int image_status = 0;
    int pid = thread_spawn_user(image->name, image, &image_status);

    if (pid < 0) {
        if (pid == USER_EBADIMAGE)
            kprintf("%s: %s\n", image->name,
                    user_image_status_string(image_status));
        else
            kprintf("%s\n", user_status_string(pid));

        return SHELL_CONTINUE;
    }

    kprintf("Started %s with PID %d in ring 3.\n", image->name, pid);
    return SHELL_CONTINUE;
}

int cmd_userinfo(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    if (!thread_active()) {
        kprintf("The scheduler is not running.\n");
        return SHELL_CONTINUE;
    }

    const struct proc_table *table = thread_table();
    const struct process *current = thread_current();

    kprintf("Privilege: ring 0 kernel, ring 3 user via int 0x80\n");
    kprintf("Selectors: kernel CS 0x%x DS 0x%x, user CS 0x%x DS 0x%x\n",
            (unsigned)GDT_KERNEL_CS, (unsigned)GDT_KERNEL_DS,
            (unsigned)GDT_USER_CS_SEL, (unsigned)GDT_USER_DS_SEL);

    kprintf("TSS selector 0x%x, RSP0 ", (unsigned)(GDT_TSS | 0u));
    print_hex64(tss_get_rsp0());
    kprintf(" (0 while the CPU runs in ring 0)\n");

    if (current != NULL) {
        kprintf("Current task: PID %u %s (%s)\n", (unsigned)current->pid,
                current->name,
                (current->flags & PROC_FLAG_USER) != 0 ? "ring 3" : "ring 0");
    }

    kprintf("User layout: code ");
    print_hex64(USPACE_BASE);
    kprintf(", data ");
    print_hex64(USPACE_DATA_ADDR);
    kprintf(", stack ");
    print_hex64(USPACE_STACK_TOP);
    kprintf("\n");

    uint32_t users = 0;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        const struct process *p = &table->slots[i];

        if (p->state == PROC_FREE || (p->flags & PROC_FLAG_USER) == 0)
            continue;

        if (users == 0)
            kprintf("PID  Name      State      CR3               Entry             "
                    " Pages FDs\n");

        print_uint_padded(p->pid, 3);
        kprintf("  ");
        print_padded(p->name, 10);
        print_padded(proc_state_name(p->state), 11);
        print_hex64(p->pml4_phys);
        kprintf(" ");
        print_hex64(p->user_entry);
        kprintf(" ");
        print_uint_padded(p->user_pages, 6);
        kprintf(" ");
        print_uint_padded(fd_table_used(&p->fds), 3);
        kprintf("\n");
        users++;
    }

    if (users == 0)
        kprintf("No user processes.\n");

    return SHELL_CONTINUE;
}
