#ifndef PAVANOS_PIC_H
#define PAVANOS_PIC_H

#include <stdint.h>

/* Remapped vector bases: IRQ0-7 -> 0x20-0x27, IRQ8-15 -> 0x28-0x2F. */
#define PIC_MASTER_OFFSET 0x20
#define PIC_SLAVE_OFFSET  0x28

void pic_remap(uint8_t master_offset, uint8_t slave_offset);
void pic_set_mask_all(void);
void pic_set_mask(uint8_t irq);
void pic_clear_mask(uint8_t irq);
void pic_send_eoi(uint8_t irq);

#endif
