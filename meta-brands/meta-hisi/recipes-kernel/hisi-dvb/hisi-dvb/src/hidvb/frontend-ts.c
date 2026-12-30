// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef HIDVB_TS_CONTRACT_TEST
#include <linux/errno.h>
#include <linux/kernel.h>
#endif
#include "frontend-ts.h"

static bool twin_format(const HI_UNF_DMX_PORT_ATTR_S *attr)
{
	return attr->enPortType == HI_UNF_DMX_PORT_TYPE_SERIAL &&
		attr->u32TunerInClk == 0 && attr->u32SerialBitSelector == 1;
}

int hidvb_ts_prepare(struct hidvb_ts_port *port, unsigned int tsi)
{
	HI_UNF_DMX_CAPABILITY_S cap = { 0 };
	HI_UNF_DMX_PORT_ATTR_S attr;
	unsigned int index;

	if (tsi < HI_UNF_DMX_PORT_TSI_0 || tsi > HI_UNF_DMX_PORT_TSI_15)
		return -EINVAL;
	if (HI_DRV_DMX_GetCapability(&cap) != HI_SUCCESS)
		return -EIO;
	index = tsi - HI_UNF_DMX_PORT_TSI_0;
	if (index >= cap.u32TSIPortNum || cap.u32IFPortNum > UINT_MAX - index)
		return -ENODEV;
	port->raw = cap.u32IFPortNum + index;
	if (HI_DRV_DMX_TunerPortGetAttr(port->raw, &port->original) != HI_SUCCESS)
		return -EIO;
	if (port->original.enPortMod != HI_UNF_DMX_PORT_MODE_EXTERNAL)
		return -ENODEV;
	if (twin_format(&port->original))
		return 0;
	attr = port->original;
	attr.enPortType = HI_UNF_DMX_PORT_TYPE_SERIAL;
	attr.u32TunerInClk = 0;
	attr.u32SerialBitSelector = 1;
	if (HI_DRV_DMX_TunerPortSetAttr(port->raw, &attr) != HI_SUCCESS)
		return -EIO;
	port->changed = true;
	return 0;
}

void hidvb_ts_restore(struct hidvb_ts_port *port)
{
	HI_UNF_DMX_PORT_ATTR_S attr = { 0 };

	if (!port->changed)
		return;
	port->changed = false;
	if (HI_DRV_DMX_TunerPortGetAttr(port->raw, &attr) != HI_SUCCESS) {
		pr_warn("hi-dvb: cannot read TSI port %u during detach\n", port->raw);
		return;
	}
	if (!twin_format(&attr))
		return;
	/* Preserve unrelated attributes changed since attach. */
	attr.enPortType = port->original.enPortType;
	attr.u32TunerInClk = port->original.u32TunerInClk;
	attr.u32SerialBitSelector = port->original.u32SerialBitSelector;
	if (HI_DRV_DMX_TunerPortSetAttr(port->raw, &attr) != HI_SUCCESS)
		pr_warn("hi-dvb: cannot restore TSI port %u\n", port->raw);
}
