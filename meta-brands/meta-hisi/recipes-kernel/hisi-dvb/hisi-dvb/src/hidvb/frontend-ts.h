/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_FRONTEND_TS_H
#define HIDVB_FRONTEND_TS_H

#ifndef HIDVB_TS_CONTRACT_TEST
#include "hi_drv_demux.h"
#endif

struct hidvb_ts_port {
	HI_UNF_DMX_PORT_ATTR_S original;
	unsigned int raw;
	bool changed;
};

int hidvb_ts_prepare(struct hidvb_ts_port *port, unsigned int tsi);
void hidvb_ts_restore(struct hidvb_ts_port *port);

#endif
