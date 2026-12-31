#ifndef PAVANOS_SHELL_CMDS_H
#define PAVANOS_SHELL_CMDS_H

#include <shell.h>
#include <shell_parse.h>

#define SHELL_CONTINUE 0
#define SHELL_EXIT     1

struct shell_command {
    const char *name;
    const char *usage;
    const char *summary;
    int (*handler)(struct shell_state *state, const struct shell_args *args);
};

/* Memory diagnostics and self test (shell/shell_mem.c). */
int cmd_mem(struct shell_state *state, const struct shell_args *args);
int cmd_memtest(struct shell_state *state, const struct shell_args *args);

/* PCI diagnostics (shell/shell_pci.c). */
int cmd_pci(struct shell_state *state, const struct shell_args *args);
void shell_pci_print(void);

/* Hardware diagnostics (shell/shell_hw.c). */
int cmd_acpi(struct shell_state *state, const struct shell_args *args);
int cmd_ata(struct shell_state *state, const struct shell_args *args);
int cmd_devices(struct shell_state *state, const struct shell_args *args);
int cmd_drivers(struct shell_state *state, const struct shell_args *args);
int cmd_hwinfo(struct shell_state *state, const struct shell_args *args);
int cmd_nvme(struct shell_state *state, const struct shell_args *args);
int cmd_power(struct shell_state *state, const struct shell_args *args);
int cmd_reboot(struct shell_state *state, const struct shell_args *args);
int cmd_shutdown(struct shell_state *state, const struct shell_args *args);

/* USB diagnostics and volumes (shell/shell_usb.c). */
int cmd_usb(struct shell_state *state, const struct shell_args *args);
int cmd_usbinfo(struct shell_state *state, const struct shell_args *args);

/* Volume table, MOUNT, DISKS and BOOTINFO (shell/shell_storage.c). */
int cmd_mount(struct shell_state *state, const struct shell_args *args);
int cmd_unmount(struct shell_state *state, const struct shell_args *args);
int cmd_disks(struct shell_state *state, const struct shell_args *args);
int cmd_bootinfo(struct shell_state *state, const struct shell_args *args);
void shell_volumes_print(void);

/* Task manager (shell/shell_sched.c). */
int cmd_tasklist(struct shell_state *state, const struct shell_args *args);
int cmd_kill(struct shell_state *state, const struct shell_args *args);
int cmd_start(struct shell_state *state, const struct shell_args *args);
int cmd_sched(struct shell_state *state, const struct shell_args *args);
int cmd_run(struct shell_state *state, const struct shell_args *args);
int cmd_exec(struct shell_state *state, const struct shell_args *args);
int cmd_spawn(struct shell_state *state, const struct shell_args *args);
int cmd_userinfo(struct shell_state *state, const struct shell_args *args);

extern const struct shell_command shell_commands[];
extern const size_t shell_command_count;

/* Dispatch one parsed command line. */
int shell_execute(struct shell_state *state, const struct shell_args *args);

#endif
