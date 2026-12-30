/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HIDVB_FRONTEND_CA_H
#define HIDVB_FRONTEND_CA_H
struct dvb_adapter;
struct hidvb_dmx;
struct hidvb_ca;

int hidvb_ca_create(struct dvb_adapter *adapter, unsigned int logical_id,
		struct hidvb_dmx *ctx, struct hidvb_ca **out);
/* Caller removes the worker's ca pointer and completes its barrier first.
 * Destroy unregisters the node, waits for open descriptors and clears keys
 * through the still-running demux worker before freeing its state. */
void hidvb_ca_destroy(struct hidvb_ca *ca);

/* All three hooks run ONLY in the demux SDK-owner worker. Channel-open is
 * after SetChannelPID and before OpenChannel; close is before DestroyChannel.
 * A failure must stop channel-open, never report an attached key on failure. */
int hidvb_ca_channel_open(struct hidvb_ca *ca, unsigned int pid,
		unsigned int channel);
void hidvb_ca_channel_close(struct hidvb_ca *ca, unsigned int channel);
void hidvb_ca_reconcile(struct hidvb_ca *ca);
#endif
