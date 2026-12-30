/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HIDVB_FRONTEND_RAM_H
#define HIDVB_FRONTEND_RAM_H
#ifndef HIDVB_RAM_CONTRACT_TEST
#include "hi_drv_demux.h"
#endif
struct hidvb_ram_ts {
	DMX_MMZ_BUF_S buffer;
	HI_UNF_DMX_PORT_ATTR_S original;
	unsigned int port;
	bool created, changed, failed;
	/* RAM feeds may run faster than the stream while E2 is still opening
	 * its A/V PIDs. Use the program clock for the initial acquisition. */
	unsigned int packet_offset, first_pcr, first_ms, next_ms, pcr_pid;
	bool have_pcr, wait_pcr, preroll_done;
};
/* All calls belong to the context's SDK-owner kthread. */
int hidvb_ram_open(struct hidvb_ram_ts *ram, unsigned int port, void *sdk_file);
void hidvb_ram_close(struct hidvb_ram_ts *ram);
int hidvb_ram_reset(struct hidvb_ram_ts *ram);
int hidvb_ram_space(struct hidvb_ram_ts *ram);
int hidvb_ram_write(struct hidvb_ram_ts *ram, const u8 *data, unsigned int length);
#endif
