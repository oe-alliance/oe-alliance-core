// SPDX-License-Identifier: GPL-2.0
#ifndef HIDVB_RAM_CONTRACT_TEST
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/jiffies.h>
#include <linux/string.h>
#include "hi_error_mpi.h"
#endif
#include "frontend-ram.h"

/* A hardware trace on SF8008 showed an entire 72 s TS consumed in 300 ms,
 * before AVPLAY opened either final PID. Keep PCR time during acquisition,
 * then leave buffering and trick playback to the regular decoder path. */
#define RAM_PREROLL_MS 2000U
#define RAM_PCR_LEAD_MS 40U

static unsigned int ram_pcr_limit(struct hidvb_ram_ts *ram, const u8 *data,
		unsigned int length, unsigned int now)
{
	unsigned int offset, pid, pcr, elapsed;
	if (ram->preroll_done)
		return length;
	if (ram->have_pcr && now - ram->first_ms >= RAM_PREROLL_MS) {
		ram->preroll_done = true;
		ram->wait_pcr = false;
		return length;
	}
	for (offset = (188 - ram->packet_offset) % 188; offset + 12 <= length; offset += 188) {
		const u8 *p = data + offset;
		if (p[0] != 0x47 || (p[1] & 0x80) || !(p[3] & 0x20) ||
		    p[4] < 7 || p[4] > 183 || !(p[5] & 0x10))
			continue;
		pid = ((p[1] & 0x1f) << 8) | p[2];
		if (ram->have_pcr && pid != ram->pcr_pid)
			continue;
		/* Modulo 2^32 suffices for a short difference even across PCR wrap. */
		pcr = ((unsigned int)p[6] << 25) | ((unsigned int)p[7] << 17) |
			((unsigned int)p[8] << 9) | ((unsigned int)p[9] << 1) | (p[10] >> 7);
		if (!ram->have_pcr) {
			ram->have_pcr = true;
			ram->pcr_pid = pid;
			ram->first_pcr = pcr;
			ram->first_ms = now;
			continue;
		}
		elapsed = (pcr - ram->first_pcr) / 90;
		if ((p[5] & 0x80) || elapsed > RAM_PREROLL_MS + 1000) {
			/* A splice or seek establishes a new timeline. Never wait for it. */
			ram->preroll_done = true;
			return length;
		}
		if (elapsed > now - ram->first_ms + RAM_PCR_LEAD_MS) {
			ram->wait_pcr = true;
			ram->next_ms = ram->first_ms + min_t(unsigned int, elapsed - RAM_PCR_LEAD_MS, RAM_PREROLL_MS);
			return offset;
		}
	}
	return length;
}

int hidvb_ram_open(struct hidvb_ram_ts *ram, unsigned int port, void *sdk_file)
{
	HI_UNF_DMX_CAPABILITY_S cap = {0};
	HI_UNF_DMX_TSBUF_ATTR_S buffer_attr = {0};
	HI_UNF_DMX_PORT_ATTR_S attr;
	HI_S32 result;
	unsigned int attempt, preferred = port;

	if (ram->created)
		return !ram->failed ? 0 : -EIO;
	if (HI_DRV_DMX_GetCapability(&cap) != HI_SUCCESS)
		return -EIO;
	if (!cap.u32RamPortNum || cap.u32RamPortNum > 16)
		return -ENODEV;
	buffer_attr.enSecureMode = HI_UNF_DMX_SECURE_MODE_NONE;
	buffer_attr.u32BufSize = 1024 * 1024;
	for (attempt = 0; attempt < cap.u32RamPortNum; attempt++) {
		port = (preferred + attempt) % cap.u32RamPortNum;
		if (HI_DRV_DMX_RamPortGetAttr(port, &ram->original) != HI_SUCCESS)
			return -EIO;
		result = HI_DRV_DMX_CreateTSBuffer(port, &buffer_attr, &ram->buffer, sdk_file);
		if (result == HI_SUCCESS)
			break;
		if (result != HI_ERR_DMX_RECREAT_TSBUFFER)
			return -EIO;
	}
	if (attempt == cap.u32RamPortNum)
		return -EBUSY;
	ram->created = true;
	ram->port = port;
	if (!ram->buffer.PhyAddr || !ram->buffer.Size ||
			(ram->buffer.Flag != DMX_MMZ_BUF && ram->buffer.Flag != DMX_MMU_BUF))
		goto fail;
	attr = ram->original;
	attr.enPortMod = HI_UNF_DMX_PORT_MODE_RAM;
	attr.enPortType = HI_UNF_DMX_PORT_TYPE_PARALLEL_NOSYNC_188;
	if (HI_DRV_DMX_RamPortSetAttr(port, &attr) != HI_SUCCESS)
		goto fail;
	ram->changed = true;
	return 0;
fail:
	hidvb_ram_close(ram);
	return -EIO;
}

void hidvb_ram_close(struct hidvb_ram_ts *ram)
{
	HI_UNF_DMX_PORT_ATTR_S attr;
	if (!ram->created)
		return;
	/* Caller has detached its routes. Restore while the buffer still reserves
	 * this port; after Destroy another SDK client could immediately acquire it. */
	if (ram->changed && HI_DRV_DMX_RamPortGetAttr(ram->port, &attr) == HI_SUCCESS &&
			attr.enPortMod == HI_UNF_DMX_PORT_MODE_RAM &&
			attr.enPortType == HI_UNF_DMX_PORT_TYPE_PARALLEL_NOSYNC_188) {
		attr.enPortMod = ram->original.enPortMod;
		attr.enPortType = ram->original.enPortType;
		if (HI_DRV_DMX_RamPortSetAttr(ram->port, &attr) != HI_SUCCESS)
			pr_warn("hidvb: cannot restore RAM%u input format\n", ram->port);
	}
	if (HI_DRV_DMX_DestroyTSBuffer(ram->port) != HI_SUCCESS)
		pr_err("hidvb: RAM%u TS buffer destruction failed\n", ram->port);
	memset(ram, 0, sizeof(*ram));
}

int hidvb_ram_reset(struct hidvb_ram_ts *ram)
{
	if (!ram->created)
		return -ENODEV;
	if (HI_DRV_DMX_ResetTSBuffer(ram->port) != HI_SUCCESS) {
		ram->failed = true;
		return -EIO;
	}
	ram->failed = false;
	ram->packet_offset = 0;
	ram->have_pcr = ram->wait_pcr = ram->preroll_done = false;
	return 0;
}

int hidvb_ram_space(struct hidvb_ram_ts *ram)
{
	HI_UNF_DMX_TSBUF_STATUS_S status = {0};
	if (!ram->created)
		return -ENODEV;
	if (ram->failed)
		return -EIO;
	if (ram->wait_pcr) {
		if ((int)(jiffies_to_msecs(jiffies) - ram->next_ms) < 0)
			return 0;
		ram->wait_pcr = false;
	}
	if (HI_DRV_DMX_GetTSBufferStatus(ram->port, &status) != HI_SUCCESS ||
			status.u32UsedSize > status.u32BufSize ||
			status.u32BufSize > ram->buffer.Size)
		return -EIO;
	/* SDK050 reports the largest usable contiguous region, including its gap. */
	return status.u32BufSize - status.u32UsedSize;
}

int hidvb_ram_write(struct hidvb_ram_ts *ram, const u8 *data, unsigned int length)
{
	DMX_DATA_BUF_S acquired = {0};
	HI_S32 result;
	unsigned int amount, offset;
	int space;
	if (!length)
		return 0;
	space = hidvb_ram_space(ram);
	if (space < 0)
		return space;
	if (!space)
		return -EAGAIN;
	amount = min_t(unsigned int, length, space);
	amount = ram_pcr_limit(ram, data, amount, jiffies_to_msecs(jiffies));
	if (!amount)
		return -EAGAIN;
	result = HI_DRV_DMX_GetTSBuffer(ram->port, amount, &acquired, 0);
	if (result != HI_SUCCESS) {
		if (result == HI_ERR_DMX_NOAVAILABLE_BUF || result == HI_ERR_DMX_TIMEOUT)
			return -EAGAIN;
		return -EIO;
	}
	/* Create returns the allocation's physical range; Get supplies its mapped
	 * kernel address. Create does not populate buffer.VirAddr in SDK050. */
	if (!acquired.BufKerAddr || acquired.BufPhyAddr < ram->buffer.PhyAddr)
		goto corrupt;
	offset = acquired.BufPhyAddr - ram->buffer.PhyAddr;
	if (acquired.BufLen < amount || amount > ram->buffer.Size ||
			offset > ram->buffer.Size - amount)
		goto corrupt;
	memcpy(acquired.BufKerAddr, data, amount);
	wmb();
	if (HI_DRV_DMX_PutTSBuffer(ram->port, amount, 0) != HI_SUCCESS)
		goto corrupt;
	ram->packet_offset = (ram->packet_offset + amount) % 188;
	return amount;
corrupt:
	/* A descriptor/commit failure is not a successful write. Do not retry an
	 * uncertain reservation; a close/reopen reset or source teardown recovers. */
	ram->failed = true;
	return -EIO;
}
