/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_FRONTEND_SCAN_H
#define HIDVB_FRONTEND_SCAN_H

struct dvb_frontend;
struct proc_dir_entry;
struct si2166_scan_ops;

struct hidvb_scan {
	struct dvb_frontend *fe;
	const struct si2166_scan_ops *ops;
	unsigned int index;	/* carrier that bs_info shows */
};

/* frontend/<n>/bs_ctrl and bs_info below root. They go with root. */
int hidvb_scan_proc_create(struct hidvb_scan *scan, struct proc_dir_entry *root);

#endif
