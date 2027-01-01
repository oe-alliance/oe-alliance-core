/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_FRONTEND_VTUNER_H
#define HIDVB_FRONTEND_VTUNER_H

#include <linux/types.h>

struct dvb_adapter;
struct seq_file;

/* The virtual tuners follow the built-in ones: frontend and demux source "first" and up. */
int hidvb_vtuner_create(struct dvb_adapter *adapter, unsigned int first);
void hidvb_vtuner_destroy(void);
/* Memory port of the SDK demux for this source, negative: the source is no virtual tuner. */
int hidvb_vtuner_port(unsigned int source);
/* A feed of a demux with this source starts or ends. */
void hidvb_vtuner_pid(unsigned int source, u16 pid, bool start);
void hidvb_vtuner_nims(struct seq_file *file);

#endif
