/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_FRONTEND_BOARD_H
#define HIDVB_FRONTEND_BOARD_H

struct dvb_frontend;
struct i2c_adapter;
struct hidvb_slot_config;
struct hidvb_board;
struct proc_dir_entry;

/* The caller owns i2c and keeps it until hidvb_board_detach. The board owns *out_fe: unregister it from
 * DVB before the detach, without dvb_frontend_detach. Calls are serialised by the caller. */
int hidvb_board_attach(const struct hidvb_slot_config *slot, struct i2c_adapter *i2c,
		       struct hidvb_board **out_board, struct dvb_frontend **out_fe);
/* Files of the tuner below root (/proc/stb), which exists already. They go with root, before the detach. */
int hidvb_board_proc(struct hidvb_board *board, struct proc_dir_entry *root);
void hidvb_board_detach(struct hidvb_board *board);

#endif
