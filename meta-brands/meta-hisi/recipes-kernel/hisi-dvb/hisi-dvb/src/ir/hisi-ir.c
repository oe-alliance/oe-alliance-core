// SPDX-License-Identifier: GPL-2.0-only
/* Infrared receiver of the Hi3798MV200 and Hi3798CV200 (same registers and interrupt), NEC protocol. */
#include <linux/module.h>
#include <linux/io.h>
#include <linux/interrupt.h>
#include <linux/timer.h>
#include <linux/slab.h>
#include <linux/swab.h>
#include <linux/iopoll.h>
#include <media/rc-core.h>

#define IR_BASE 0xf8001000
#define IR_SIZE 0x1000
#define IR_IRQ 79
extern int HI_DRV_SYS_SetIrqAffinity(unsigned int, unsigned int, const char *);
extern int osal_request_irq(unsigned int, irq_handler_t, unsigned long,
	const char *, void *);
extern void osal_free_irq(unsigned int, const char *, void *);

struct hisi_ir {
	void __iomem *registers;
	struct rc_dev *rc;
	struct timer_list repeat_timer;
	u32 last_low, last_high;
	bool last_valid, released, repeat_gate;
};
static struct hisi_ir *receiver;
static struct rc_map_table ir_codes[] = {
#include "board-ir-keymap.inc"
};
static struct rc_map_list ir_map = {
	.map = { .scan = ir_codes, .size = ARRAY_SIZE(ir_codes),
		.rc_type = RC_TYPE_NEC, .name = "rc-hi3798" }
};

static void repeat_timeout(unsigned long data)
{
	struct hisi_ir *ir = (struct hisi_ir *)data;
	WRITE_ONCE(ir->repeat_gate, false);
}

static irqreturn_t ir_interrupt(int irq, void *data)
{
	struct hisi_ir *ir = data;
	u32 status = readl(ir->registers + 0x2c);
	u32 low, high;
	bool same;
	if (status & 0x20000) {
		pr_debug("hisi-ir: frame error\n");
		writel(2, ir->registers + 0x30);
	} else if (status & 0x40000) {
		pr_debug("hisi-ir: fifo overflow\n");
		writel(4, ir->registers + 0x30);
	} else if (status & 0x80000) {
		writel(8, ir->registers + 0x30);
		WRITE_ONCE(ir->repeat_gate, false);
		if (ir->last_valid && !ir->released)
			rc_keyup(ir->rc);
		ir->released = true;
	} else if (status & 0x10000) {
		writel(1, ir->registers + 0x30);
		low = readl(ir->registers + 0x20);
		high = readl(ir->registers + 0x24);
		same = ir->last_valid && low == ir->last_low && high == ir->last_high;
		if (READ_ONCE(ir->repeat_gate) && same)
			return IRQ_HANDLED;
		mod_timer(&ir->repeat_timer, jiffies + msecs_to_jiffies(100));
		WRITE_ONCE(ir->repeat_gate, true);
		if (same && !ir->released) {
			rc_repeat(ir->rc);
		} else {
			/* OEM passes its allowed-protocol bitmask, not enum value 9. */
			rc_keydown(ir->rc, (enum rc_type)RC_BIT_NEC, swab32(high), 0);
		}
		ir->last_low = low;
		ir->last_high = high;
		ir->last_valid = true;
		ir->released = false;
	} else {
		/* Preserve the OEM no-recognized-status acknowledgement sequence. */
		writel(0x10000, ir->registers + 0x30);
		writel(0x20000, ir->registers + 0x30);
		writel(0x40000, ir->registers + 0x30);
	}
	return IRQ_HANDLED;
}

static int __init ir_init(void)
{
	struct hisi_ir *ir;
	u32 busy;
	int result;
	ir = kzalloc(sizeof(*ir), GFP_KERNEL);
	if (!ir) return -ENOMEM;
	ir->registers = ioremap(IR_BASE, IR_SIZE);
	if (!ir->registers) { result = -ENOMEM; goto free_ir; }
	result = rc_map_register(&ir_map);
	if (result) goto unmap;
	ir->rc = rc_allocate_device();
	if (!ir->rc) { result = -ENOMEM; goto unregister_map; }
	ir->rc->driver_type = RC_DRIVER_SCANCODE;
	ir->rc->input_name = "dreambox advanced remote control";
	ir->rc->input_phys = "hisiir/input0";
	ir->rc->driver_name = "ir_std";
	ir->rc->map_name = "rc-hi3798";
	ir->rc->input_id.bustype = BUS_HOST;
	ir->rc->input_id.vendor = 1;
	ir->rc->input_id.product = 2;
	ir->rc->input_id.version = 0x100;
	ir->rc->allowed_protocols = RC_BIT_NEC;
	ir->rc->enabled_protocols = RC_BIT_NEC;
	ir->rc->priv = ir;
	result = rc_register_device(ir->rc);
	if (result) goto free_rc;
	/* rc-core waits 500 ms and repeats every 125 ms, too slow to scroll in a menu. */
	ir->rc->input_dev->rep[REP_DELAY] = 300;
	ir->rc->input_dev->rep[REP_PERIOD] = 70;
	setup_timer(&ir->repeat_timer, repeat_timeout, (unsigned long)ir);
	ir->released = true;
	writel(1, ir->registers);
	/* OEM spins forever here; bounded failure makes a broken probe removable. */
	result = readl_poll_timeout(ir->registers + 0x1c, busy, !busy, 10, 100000);
	if (result) goto unregister_rc;
	writel(0x1f17, ir->registers + 4);
	writel(0x033c03cc, ir->registers + 8);
	writel(0x019e01e6, ir->registers + 0x0c);
	writel(0x00b4010e, ir->registers + 0x10);
	writel(0x00270054, ir->registers + 0x14);
	writel(0x008700cb, ir->registers + 0x18);
	writel(0, ir->registers + 0x28);
	writel(0, ir->registers + 0x34);
	writel(1, ir->registers + 0x4c);
	/* OSAL resolves ir_std in the device tree on Linux 4.4. 79 is the SoC
	 * interrupt number; Linux IRQ 79 is a PL061 GPIO on this image. */
	result = osal_request_irq(IR_IRQ, ir_interrupt, IRQF_SHARED, "ir_std", ir);
	if (result) goto unregister_rc;
	if (HI_DRV_SYS_SetIrqAffinity(0x51, IR_IRQ, "ir_std"))
		pr_warn("hisi-ir: IRQ affinity request failed\n");
	receiver = ir;
	return 0;
unregister_rc:
	writel(0xf, ir->registers + 0x28);
	writel(0, ir->registers);
	del_timer_sync(&ir->repeat_timer);
	rc_unregister_device(ir->rc);
	goto unregister_map;
free_rc:
	rc_free_device(ir->rc);
unregister_map:
	rc_map_unregister(&ir_map);
unmap:
	iounmap(ir->registers);
free_ir:
	kfree(ir);
	return result;
}

static void __exit ir_exit(void)
{
	struct hisi_ir *ir = receiver;
	writel(0xf, ir->registers + 0x28);
	writel(0, ir->registers);
	osal_free_irq(IR_IRQ, "ir_std", ir);
	del_timer_sync(&ir->repeat_timer);
	rc_unregister_device(ir->rc);
	rc_map_unregister(&ir_map);
	iounmap(ir->registers);
	kfree(ir);
}
module_init(ir_init);
module_exit(ir_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon infrared receiver");
