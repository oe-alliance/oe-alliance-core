#ifndef HIDVB_BOARD_PROFILE_H
#define HIDVB_BOARD_PROFILE_H

#include <linux/types.h>
#include "board.h"

enum hidvb_frontend_type {
	HIDVB_FRONTEND_SI2166_AV2017,	/* DVB-S2 */
	HIDVB_FRONTEND_AVL6762_MXL608,	/* DVB-T2 and DVB-C */
};

struct hidvb_slot_config {
	unsigned int id;
	enum hidvb_frontend_type type;
	unsigned int bus;
	unsigned int demod_addr;
	unsigned int rf_addr;
	unsigned int reset_gpio;	/* active low */
	unsigned int ts_port;		/* HI_UNF_DMX_PORT_TSI_n, serial */
};

#endif
