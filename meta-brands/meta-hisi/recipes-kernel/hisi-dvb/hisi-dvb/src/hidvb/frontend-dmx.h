/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HIDVB_FRONTEND_DMX_H
#define HIDVB_FRONTEND_DMX_H

struct dvb_adapter;
struct hidvb_dmx;
struct file;
#define HIDVB_LINUX_DEMUXES 5

/* tuner_port uses HI_UNF_DMX_PORT_TSI_n; frontend-ts converts it to the
 * SDK raw port and configures/restores its electrical format.
 * Five Linux endpoints share the five SDK demux IDs on demand. POST and each
 * decoder use separate routes because MV200 disables duplicate PIDs.
 * DMX_SET_SOURCE accepts FRONT0/FRONT1, the virtual tuners behind the built-in ones
 * (frontend-vtuner.c) and this node's DVR source16+index.
 * Changed routing requires stopped feeds and no writer. Decoder0..3 PES groups
 * are supported; frozen dmx.h has no group4. Video4 can still use memory input.
 * RAM input accepts188-byte TS (arbitrary write fragmentation). One writer/node;
 * O_RDWR and cross-node DVR input are rejected. No SDK-global deinit.
 * Destroy waits for open demux/DVR descriptors to close.
 */
int hidvb_dmx_create(struct dvb_adapter *adapter, unsigned int demux_id,
		unsigned int tuner_port, struct hidvb_dmx **out);
void hidvb_dmx_destroy(struct hidvb_dmx *ctx);

/* Internal CA callbacks execute in the private SDK-owner worker.
 * lease0: existing route or UINT_MAX; lease1: retain POST route, idempotently;
 * lease2: release retained route after a successful callback. Newly acquired
 * lease1 is rolled back if its callback fails. Keys never enter this command.
 */
int hidvb_dmx_ca_execute(struct hidvb_dmx *ctx, unsigned int lease,
		int (*execute)(void *data, unsigned int sdk_demux, struct file *owner),
		void *data);
/* Worker-only snapshot; SDK hardware indices, never Linux endpoint numbers. */
unsigned int hidvb_dmx_ca_routes(struct hidvb_dmx *ctx, unsigned int ids[5]);

#endif
