/* SPDX-License-Identifier: GPL-2.0 */
#ifndef SF8008_CEC_WIRE_H
#define SF8008_CEC_WIRE_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
typedef uint8_t u8;
typedef uint32_t u32;
#endif

/* ARM32 SDK HDMI_CEC_CMD_S / HDMI_CEC_INFO_S layouts, checked in overlay. */
struct hi_cec_command {
	u32 source;
	u32 destination;
	u8 opcode;
	u8 reserved[3];
	u8 length;
	u8 operands[15];
};

struct hi_cec_status {
	u32 enabled;
	u8 physical[4];
	u32 received;
	u32 network_valid;
	u8 logical;
	u8 network[16];
};

#define CEC_LEGACY_MAX_WRITE 258
#define CEC_LEGACY_FRAME_SIZE 18

/* Return wire length, or -1 for a malformed frame. Trailing bytes are allowed. */
static inline int cec_wire_decode(const u8 *wire, unsigned int count,
		u8 source, struct hi_cec_command *command)
{
	unsigned int i;

	if (count < 3 || count > CEC_LEGACY_MAX_WRITE ||
			wire[1] < 1 || wire[1] > 16 || count < 2U + wire[1])
		return -1;
	command->source = source;
	command->destination = wire[0];
	command->opcode = wire[2];
	command->length = wire[1] - 1;
	for (i = 0; i < command->length; ++i)
		command->operands[i] = wire[3 + i];
	return 2 + wire[1];
}

static inline int cec_wire_encode(const struct hi_cec_command *command, u8 *wire)
{
	unsigned int i;

	if (command->length > 15)
		return -1;
	wire[0] = command->source;
	wire[1] = command->length + 1;
	wire[2] = command->opcode;
	for (i = 0; i < command->length; ++i)
		wire[3 + i] = command->operands[i];
	return command->length + 3;
}

static inline void cec_wire_address(const struct hi_cec_status *status, u8 *wire)
{
	wire[0] = status->logical;
	wire[1] = (status->physical[0] << 4) | (status->physical[1] & 15);
	wire[2] = (status->physical[2] << 4) | (status->physical[3] & 15);
	/* The OEM returns logical address here, not a derived CEC device type. */
	wire[3] = status->logical;
}
#endif
