// SPDX-License-Identifier: GPL-2.0
/* DVB CA compatibility for the frozen SF8008 kernel / SDK050.
 * Only normal SDK descramblers; no key ladder or card protocol is implemented.
 * Mutable key/routing state belongs exclusively to the demux SDK-owner worker.
 */
#ifndef HIDVB_CA_CONTRACT_TEST
#include <linux/dvb/ca.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include "dvbdev.h"
#include "hi_drv_descrambler.h"
#include "hi_error_mpi.h"
#endif
#include "frontend-ca.h"
#include "frontend-dmx.h"

/* Exported by the pinned dmx-oem-bridges.inc SDK overlay. */
extern HI_S32 HI_DRV_DMX_GetMultiChannelHandle(HI_U32 demux, HI_U32 pid,
		HI_HANDLE *channels, HI_U32 *count);

#define HIDVB_CA_SLOTS 16
#define HIDVB_CA_PIDS 32
#define HIDVB_CA_CHANNELS 96
#define HIDVB_CA_ATTACHMENTS (5 * HIDVB_CA_CHANNELS)
#define HIDVB_CA_INVALID (~0U)

struct hidvb_ca_key {
	HI_HANDLE handle;
	HI_UNF_DMX_DESCRAMBLER_TYPE_E type;
	u8 bytes[2][16];
	bool valid[2];
};
struct hidvb_ca_pid { unsigned int pid, slot; };
struct hidvb_ca_attachment {
	HI_HANDLE channel, alias;
	unsigned int slot;
	bool used, seen;
};
struct hidvb_ca {
	struct dvb_device *device;
	struct hidvb_dmx *dmx;
	struct mutex lifecycle;
	wait_queue_head_t closed;
	unsigned int opens;
	bool dying;
	/* All fields below are accessed only inside the SDK-owner worker. */
	struct file *sdk_owner;
	unsigned int sdk_demux;
	struct hidvb_ca_key keys[HIDVB_CA_SLOTS];
	struct hidvb_ca_pid pids[HIDVB_CA_PIDS];
	struct hidvb_ca_attachment attachments[HIDVB_CA_ATTACHMENTS];
	int last_error;
};
struct hidvb_ca_command {
	struct hidvb_ca *ca;
	unsigned int command;
	bool release_lease;
	union { ca_pid_t pid; ca_descr_t descr; ca_descr_mode_t mode; } value;
};

static int ca_error(HI_S32 result)
{
	if (result == HI_SUCCESS) return 0;
	if (result == HI_ERR_DMX_INVALID_PARA) return -EINVAL;
	if (result == HI_ERR_DMX_NOFREE_KEY) return -ENOSPC;
	if (result == HI_ERR_DMX_ATTACHED_KEY) return -EBUSY;
	if (result == HI_ERR_DMX_NOT_SUPPORT) return -EOPNOTSUPP;
	return -EIO;
}
static int ca_find_pid(struct hidvb_ca *ca, unsigned int pid)
{
	unsigned int i;
	for (i = 0; i < HIDVB_CA_PIDS; i++)
		if (ca->pids[i].slot != HIDVB_CA_INVALID && ca->pids[i].pid == pid)
			return i;
	return -1;
}
static bool ca_slot_used(struct hidvb_ca *ca, unsigned int slot)
{
	unsigned int i;
	for (i = 0; i < HIDVB_CA_PIDS; i++)
		if (ca->pids[i].slot == slot) return true;
	return false;
}
static int ca_zero_key(HI_HANDLE handle)
{
	u8 zero[16] = { 0 };
	int even = ca_error(HI_DRV_DMX_SetDescramblerEvenKey(handle, zero));
	int odd = ca_error(HI_DRV_DMX_SetDescramblerOddKey(handle, zero));
	return even ? even : odd;
}
static int ca_detach(struct hidvb_ca *ca, struct hidvb_ca_attachment *a)
{
	HI_HANDLE found;
	HI_S32 result;
	if (!a->used) return 0;
	result = HI_DRV_DMX_GetDescramblerKeyHandle(a->channel, &found);
	/* A destroyed/reused channel may already have another owner's key.
	 * Compare the real channel alias saved after attach, not guessed bits. */
	if (result == HI_SUCCESS && found == a->alias) {
		result = HI_DRV_DMX_DetachDescrambler(ca->keys[a->slot].handle, a->channel);
		if (result != HI_SUCCESS) return ca_error(result);
	} else if (result != HI_SUCCESS && result != HI_ERR_DMX_NOATTACH_KEY) {
		return ca_error(result);
	}
	memset(a, 0, sizeof(*a));
	return 0;
}
static int ca_drop_key(struct hidvb_ca *ca, unsigned int slot)
{
	unsigned int i;
	int error = 0, ret;
	struct hidvb_ca_key *key = &ca->keys[slot];
	if (key->handle == HIDVB_CA_INVALID) return 0;
	for (i = 0; i < HIDVB_CA_ATTACHMENTS; i++)
		if (ca->attachments[i].used && ca->attachments[i].slot == slot) {
			ret = ca_detach(ca, &ca->attachments[i]);
			if (ret && !error) error = ret;
		}
	ret = ca_zero_key(key->handle);
	if (ret && !error) error = ret;
	/* SDK Destroy also detaches remaining channels under LockAllChn.
	 * Keep the handle on failure so a later close/reconcile can retry. */
	ret = ca_error(HI_DRV_DMX_DestroyDescrambler(key->handle));
	if (ret) return ret;
	key->handle = HIDVB_CA_INVALID;
	for (i = 0; i < HIDVB_CA_ATTACHMENTS; i++)
		if (ca->attachments[i].used && ca->attachments[i].slot == slot)
			memset(&ca->attachments[i], 0, sizeof(ca->attachments[i]));
	return error;
}
static int ca_replay_key(struct hidvb_ca_key *key)
{
	int ret;
	if (key->valid[0]) {
		ret = ca_error(HI_DRV_DMX_SetDescramblerEvenKey(key->handle, key->bytes[0]));
		if (ret) return ret;
	}
	if (key->valid[1]) {
		ret = ca_error(HI_DRV_DMX_SetDescramblerOddKey(key->handle, key->bytes[1]));
		if (ret) return ret;
	}
	return 0;
}
static int ca_ensure_key(struct hidvb_ca *ca, unsigned int slot)
{
	struct hidvb_ca_key *key = &ca->keys[slot];
	HI_UNF_DMX_DESCRAMBLER_ATTR_S attr;
	int ret;
	if (key->handle != HIDVB_CA_INVALID) return 0;
	if (ca->sdk_demux >= 5 || !ca->sdk_owner) return -ENODEV;
	attr.enCaType = HI_UNF_DMX_CA_NORMAL;
	attr.enDescramblerType = key->type;
	attr.enEntropyReduction = HI_UNF_DMX_CA_ENTROPY_REDUCTION_CLOSE;
	ret = ca_error(HI_DRV_DMX_CreateDescrambler(ca->sdk_demux, &attr,
		&key->handle, ca->sdk_owner));
	if (ret) { key->handle = HIDVB_CA_INVALID; return ret; }
	/* SDK DescCreate zeroes IVs, but not both hardware control-word banks.
	 * A newly allocated area must never retain the preceding owner's parity. */
	ret = ca_zero_key(key->handle);
	if (!ret) ret = ca_replay_key(key);
	if (ret) ca_drop_key(ca, slot);
	return ret;
}
static int ca_attach(struct hidvb_ca *ca, unsigned int slot, HI_HANDLE channel)
{
	struct hidvb_ca_key *key = &ca->keys[slot];
	struct hidvb_ca_attachment *a = NULL;
	HI_HANDLE found;
	HI_S32 result;
	unsigned int i;
	int ret;
	if (!key->valid[0] && !key->valid[1]) return 0;
	for (i = 0; i < HIDVB_CA_ATTACHMENTS; i++) {
		struct hidvb_ca_attachment *candidate = &ca->attachments[i];
		if (!candidate->used) { if (!a) a = candidate; continue; }
		if (candidate->channel != channel) continue;
		result = HI_DRV_DMX_GetDescramblerKeyHandle(channel, &found);
		if (candidate->slot == slot && result == HI_SUCCESS && found == candidate->alias) {
			candidate->seen = true;
			return 0;
		}
		ret = ca_detach(ca, candidate);
		if (ret) return ret;
		a = candidate;
	}
	if (!a) return -ENOSPC;
	ret = ca_ensure_key(ca, slot);
	if (ret) return ret;
	result = HI_DRV_DMX_GetDescramblerKeyHandle(channel, &found);
	if (result == HI_SUCCESS) return -EBUSY;
	if (result != HI_ERR_DMX_NOATTACH_KEY) return ca_error(result);
	ret = ca_error(HI_DRV_DMX_AttachDescrambler(key->handle, channel));
	if (ret) return ret;
	result = HI_DRV_DMX_GetDescramblerKeyHandle(channel, &found);
	if (result != HI_SUCCESS) {
		HI_DRV_DMX_DetachDescrambler(key->handle, channel);
		return ca_error(result);
	}
	a->channel = channel; a->alias = found; a->slot = slot;
	a->used = true; a->seen = true;
	return 0;
}
static int ca_reconcile(struct hidvb_ca *ca)
{
	HI_HANDLE channels[HIDVB_CA_CHANNELS];
	unsigned int routes[5], routes_count, i, j, k;
	HI_U32 count;
	HI_S32 result;
	int error = 0, ret;
	routes_count = hidvb_dmx_ca_routes(ca->dmx, routes);
	if (routes_count > 5) return -EIO;
	for (i = 0; i < HIDVB_CA_ATTACHMENTS; i++) ca->attachments[i].seen = false;
	for (i = 0; i < HIDVB_CA_PIDS; i++) {
		if (ca->pids[i].slot == HIDVB_CA_INVALID) continue;
		for (j = 0; j < routes_count; j++) {
			count = 0;
			result = HI_DRV_DMX_GetMultiChannelHandle(routes[j], ca->pids[i].pid, channels, &count);
			if (result == HI_ERR_DMX_UNMATCH_CHAN) continue;
			/* Do not detach anything based on an incomplete SDK snapshot. */
			if (result != HI_SUCCESS || count > HIDVB_CA_CHANNELS)
				return result == HI_SUCCESS ? -EOVERFLOW : ca_error(result);
			for (k = 0; k < count; k++) {
				ret = ca_attach(ca, ca->pids[i].slot, channels[k]);
				if (ret && !error) error = ret;
			}
		}
	}
	for (i = 0; i < HIDVB_CA_ATTACHMENTS; i++)
		if (ca->attachments[i].used && !ca->attachments[i].seen) {
			ret = ca_detach(ca, &ca->attachments[i]);
			if (ret && !error) error = ret;
		}
	return error;
}
void hidvb_ca_reconcile(struct hidvb_ca *ca)
{
	if (ca) ca->last_error = ca_reconcile(ca);
}
int hidvb_ca_channel_open(struct hidvb_ca *ca, unsigned int pid, unsigned int channel)
{
	int index;
	if (!ca) return 0;
	index = ca_find_pid(ca, pid);
	if (index < 0) return 0;
	return ca_attach(ca, ca->pids[index].slot, channel);
}
void hidvb_ca_channel_close(struct hidvb_ca *ca, unsigned int channel)
{
	unsigned int i;
	if (!ca) return;
	for (i = 0; i < HIDVB_CA_ATTACHMENTS; i++)
		if (ca->attachments[i].used && ca->attachments[i].channel == channel)
			ca->last_error = ca_detach(ca, &ca->attachments[i]);
}
static int ca_acquire(void *data, unsigned int sdk_demux, struct file *owner)
{
	struct hidvb_ca *ca = data;
	if (sdk_demux >= 5 || !owner) return -ENODEV;
	ca->sdk_demux = sdk_demux;
	ca->sdk_owner = owner;
	return 0;
}
static int ca_clear(void *data, unsigned int sdk_demux, struct file *owner)
{
	struct hidvb_ca *ca = data;
	unsigned int i;
	int error = 0, ret;
	(void)sdk_demux; (void)owner;
	for (i = 0; i < HIDVB_CA_SLOTS; i++) {
		ret = ca_drop_key(ca, i);
		if (ret && !error) error = ret;
		memzero_explicit(ca->keys[i].bytes, sizeof(ca->keys[i].bytes));
		memset(ca->keys[i].valid, 0, sizeof(ca->keys[i].valid));
		ca->keys[i].type = HI_UNF_DMX_DESCRAMBLER_TYPE_CSA2;
	}
	for (i = 0; i < HIDVB_CA_PIDS; i++) ca->pids[i].slot = HIDVB_CA_INVALID;
	if (!error) { ca->sdk_demux = HIDVB_CA_INVALID; ca->sdk_owner = NULL; }
	return error;
}
static int ca_idle_release(void *data, unsigned int sdk_demux, struct file *owner)
{
	struct hidvb_ca *ca = data;
	unsigned int i;
	int error = 0, ret;
	(void)sdk_demux; (void)owner;
	for (i = 0; i < HIDVB_CA_SLOTS; i++) {
		ret = ca_drop_key(ca, i);
		if (ret && !error) error = ret;
	}
	if (!error) { ca->sdk_demux = HIDVB_CA_INVALID; ca->sdk_owner = NULL; }
	return error;
}
static int ca_mode(ca_descr_mode_t *mode, HI_UNF_DMX_DESCRAMBLER_TYPE_E *type)
{
	if (mode->index >= HIDVB_CA_SLOTS || mode->algo > CA_ALGO_AES128 ||
		mode->cipher_mode > CA_MODE_CBC || (int)mode->algo < 0 || (int)mode->cipher_mode < 0)
		return -EINVAL;
	switch (mode->algo) {
	case CA_ALGO_DVBCSA: *type = HI_UNF_DMX_DESCRAMBLER_TYPE_CSA2; break;
	case CA_ALGO_DES: *type = mode->cipher_mode == CA_MODE_ECB ?
		HI_UNF_DMX_DESCRAMBLER_TYPE_DES_CI : HI_UNF_DMX_DESCRAMBLER_TYPE_DES_CBC; break;
	case CA_ALGO_AES128: *type = mode->cipher_mode == CA_MODE_ECB ?
		HI_UNF_DMX_DESCRAMBLER_TYPE_AES_ECB : HI_UNF_DMX_DESCRAMBLER_TYPE_AES_CBC; break;
	default: return -EINVAL;
	}
	return 0;
}
static int ca_command(void *data, unsigned int sdk_demux, struct file *owner)
{
	struct hidvb_ca_command *cmd = data;
	struct hidvb_ca *ca = cmd->ca;
	struct hidvb_ca_key *key;
	HI_UNF_DMX_DESCRAMBLER_TYPE_E type;
	unsigned int i, old_slot = HIDVB_CA_INVALID;
	int index, ret;
	(void)sdk_demux; (void)owner;
	switch (cmd->command) {
	case CA_RESET:
		for (i = 0; i < HIDVB_CA_SLOTS; i++)
			if (ca->keys[i].handle != HIDVB_CA_INVALID) {
				ret = ca_replay_key(&ca->keys[i]);
				if (ret) return ret;
			}
		return ca_reconcile(ca);
	case CA_SET_PID:
		index = ca_find_pid(ca, cmd->value.pid.pid);
		if (index >= 0) old_slot = ca->pids[index].slot;
		if (cmd->value.pid.index == -1) {
			if (index < 0) return 0;
			ca->pids[index].slot = HIDVB_CA_INVALID;
		} else {
			if (index < 0)
				for (i = 0; i < HIDVB_CA_PIDS; i++)
					if (ca->pids[i].slot == HIDVB_CA_INVALID) { index = i; break; }
			if (index < 0) return -ENOSPC;
			ca->pids[index].pid = cmd->value.pid.pid;
			ca->pids[index].slot = cmd->value.pid.index;
		}
		ret = ca_reconcile(ca);
		if (old_slot != HIDVB_CA_INVALID && !ca_slot_used(ca, old_slot)) {
			int drop = ca_drop_key(ca, old_slot);
			memzero_explicit(ca->keys[old_slot].bytes, sizeof(ca->keys[old_slot].bytes));
			memset(ca->keys[old_slot].valid, 0, sizeof(ca->keys[old_slot].valid));
			if (!ret) ret = drop;
		}
		/* A CAM process may keep its FD across zaps. The last PID removal
		 * must release the route so a later DMX_SET_SOURCE is possible. */
		cmd->release_lease = true;
		for (i = 0; i < HIDVB_CA_PIDS; i++)
			if (ca->pids[i].slot != HIDVB_CA_INVALID) cmd->release_lease = false;
		return ret;
	case CA_SET_DESCR:
		key = &ca->keys[cmd->value.descr.index];
		/* The legacy ioctl supplies exactly8 bytes, never a128-bit AES key.
		 * Accept the mode independently, but do not pretend this is a full key. */
		if (key->type == HI_UNF_DMX_DESCRAMBLER_TYPE_AES_ECB ||
			key->type == HI_UNF_DMX_DESCRAMBLER_TYPE_AES_CBC) return -EOPNOTSUPP;
		memset(key->bytes[cmd->value.descr.parity], 0, 16);
		memcpy(key->bytes[cmd->value.descr.parity], cmd->value.descr.cw, 8);
		key->valid[cmd->value.descr.parity] = true;
		if (key->handle != HIDVB_CA_INVALID) {
			ret = ca_replay_key(key);
			if (ret) return ret;
		}
		return ca_reconcile(ca);
	case CA_SET_DESCR_MODE:
		ret = ca_mode(&cmd->value.mode, &type);
		if (ret) return ret;
		key = &ca->keys[cmd->value.mode.index];
		if (key->type != type) {
			ret = ca_drop_key(ca, cmd->value.mode.index);
			if (ret) return ret;
			memzero_explicit(key->bytes, sizeof(key->bytes));
			memset(key->valid, 0, sizeof(key->valid));
			key->type = type;
		}
		return ca_reconcile(ca);
	default: return -ENOTTY;
	}
}
static struct hidvb_ca *ca_from_file(struct file *file)
{
	struct dvb_device *device = file->private_data;
	return device->priv;
}
static int ca_open(struct inode *inode, struct file *file)
{
	struct hidvb_ca *ca = ca_from_file(file);
	int ret;
	mutex_lock(&ca->lifecycle);
	ret = ca->dying ? -ENODEV : dvb_generic_open(inode, file);
	if (!ret) ca->opens++;
	mutex_unlock(&ca->lifecycle);
	return ret;
}
static int ca_release(struct inode *inode, struct file *file)
{
	struct hidvb_ca *ca = ca_from_file(file);
	int ret;
	mutex_lock(&ca->lifecycle);
	if ((file->f_flags & O_ACCMODE) != O_RDONLY)
		hidvb_dmx_ca_execute(ca->dmx, 2, ca_clear, ca);
	ret = dvb_generic_release(inode, file);
	ca->opens--;
	wake_up_all(&ca->closed);
	mutex_unlock(&ca->lifecycle);
	return ret;
}
static long ca_ioctl(struct file *file, unsigned int command, unsigned long argument)
{
	struct hidvb_ca *ca = ca_from_file(file);
	void __user *user = (void __user *)argument;
	struct hidvb_ca_command cmd;
	HI_UNF_DMX_DESCRAMBLER_TYPE_E type;
	int ret = 0;
	memset(&cmd, 0, sizeof(cmd)); cmd.ca = ca; cmd.command = command;
	mutex_lock(&ca->lifecycle);
	if (ca->dying) { ret = -ENODEV; goto out; }
	switch (command) {
	case CA_GET_CAP: {
		/* Exact OEM discovery tuple; it is not a CI transport implementation. */
		ca_caps_t caps = { 2, 0x89, HIDVB_CA_SLOTS, 7 };
		ret = copy_to_user(user, &caps, sizeof(caps)) ? -EFAULT : 0; goto out;
	}
	case CA_GET_DESCR_INFO: {
		ca_descr_info_t info = { HIDVB_CA_SLOTS, 1 };
		ret = copy_to_user(user, &info, sizeof(info)) ? -EFAULT : 0; goto out;
	}
	case CA_GET_SLOT_INFO: {
		ca_slot_info_t info;
		if (copy_from_user(&info, user, sizeof(info))) { ret = -EFAULT; goto out; }
		if (info.num < 0 || info.num >= 2) { ret = -EINVAL; goto out; }
		/* OEM only validates num. Explicitly return no detected CI/card. */
		info.type = CA_DESCR; info.flags = 0;
		ret = copy_to_user(user, &info, sizeof(info)) ? -EFAULT : 0; goto out;
	}
	case CA_SET_PID:
		if (copy_from_user(&cmd.value.pid, user, sizeof(cmd.value.pid))) { ret = -EFAULT; goto out; }
		if (cmd.value.pid.pid >= 0x1fff || cmd.value.pid.index < -1 ||
			cmd.value.pid.index >= HIDVB_CA_SLOTS) { ret = -EINVAL; goto out; }
		break;
	case CA_SET_DESCR:
		if (copy_from_user(&cmd.value.descr, user, sizeof(cmd.value.descr))) { ret = -EFAULT; goto out; }
		if (cmd.value.descr.index >= HIDVB_CA_SLOTS || cmd.value.descr.parity > 1) { ret = -EINVAL; goto out; }
		break;
	case CA_SET_DESCR_MODE:
		if (copy_from_user(&cmd.value.mode, user, sizeof(cmd.value.mode))) { ret = -EFAULT; goto out; }
		ret = ca_mode(&cmd.value.mode, &type); if (ret) goto out;
		break;
	case CA_RESET: break;
	case CA_GET_MSG: case CA_SEND_MSG: ret = -EOPNOTSUPP; goto out;
	default: ret = -ENOTTY; goto out;
	}
	if ((file->f_flags & O_ACCMODE) == O_RDONLY) { ret = -EBADF; goto out; }
	/* Acquire separately: a later SDK error must not roll back a route whose
	 * pending mappings/keys we must still be able to clean up or retry. */
	if (command == CA_SET_PID && cmd.value.pid.index != -1)
		ret = hidvb_dmx_ca_execute(ca->dmx, 1, ca_acquire, ca);
	if (!ret) ret = hidvb_dmx_ca_execute(ca->dmx, 0, ca_command, &cmd);
	if (!ret && cmd.release_lease)
		ret = hidvb_dmx_ca_execute(ca->dmx, 2, ca_idle_release, ca);
 out:
	memzero_explicit(&cmd.value, sizeof(cmd.value));
	mutex_unlock(&ca->lifecycle);
	return ret;
}
static ssize_t ca_read(struct file *file, char __user *data, size_t length, loff_t *offset)
{
	(void)file; (void)data; (void)length; (void)offset;
	return 0;
}
static ssize_t ca_write(struct file *file, const char __user *data, size_t length, loff_t *offset)
{
	(void)file; (void)data; (void)length; (void)offset;
	return 0;
}
static const struct file_operations ca_fops = {
	.owner = THIS_MODULE, .open = ca_open, .release = ca_release,
	.unlocked_ioctl = ca_ioctl, .read = ca_read, .write = ca_write, .llseek = no_llseek,
};
static const struct dvb_device ca_template = {
	.users = -1, .readers = -1, .writers = 1, .fops = &ca_fops,
};
int hidvb_ca_create(struct dvb_adapter *adapter, unsigned int logical_id,
		struct hidvb_dmx *ctx, struct hidvb_ca **out)
{
	struct hidvb_ca *ca;
	unsigned int i;
	int ret;
	if (!adapter || !ctx || !out || logical_id >= 5) return -EINVAL;
	*out = NULL;
	BUILD_BUG_ON(sizeof(ca_descr_t) != 16);
	BUILD_BUG_ON(sizeof(ca_pid_t) != 8);
	BUILD_BUG_ON(sizeof(ca_descr_mode_t) != 12);
	ca = kzalloc(sizeof(*ca), GFP_KERNEL);
	if (!ca) return -ENOMEM;
	ca->dmx = ctx; ca->sdk_demux = HIDVB_CA_INVALID;
	for (i = 0; i < HIDVB_CA_SLOTS; i++) ca->keys[i].handle = HIDVB_CA_INVALID;
	for (i = 0; i < HIDVB_CA_PIDS; i++) ca->pids[i].slot = HIDVB_CA_INVALID;
	mutex_init(&ca->lifecycle); init_waitqueue_head(&ca->closed);
	ret = dvb_register_device(adapter, &ca->device, &ca_template, ca, DVB_DEVICE_CA);
	if (!ret && ca->device->id != logical_id) { dvb_unregister_device(ca->device); ret = -ENODEV; }
	if (ret) { kfree(ca); return ret; }
	*out = ca;
	return 0;
}
void hidvb_ca_destroy(struct hidvb_ca *ca)
{
	if (!ca) return;
	mutex_lock(&ca->lifecycle); ca->dying = true; mutex_unlock(&ca->lifecycle);
	wait_event(ca->closed, !READ_ONCE(ca->opens));
	/* release wakes us before dropping lifecycle. Wait for that final unlock
	 * before destroying the mutex/state; device unregister excludes opens. */
	mutex_lock(&ca->lifecycle); mutex_unlock(&ca->lifecycle);
	dvb_unregister_device(ca->device);
	/* A previous close error gets one final retry while SDK owner is alive. */
	hidvb_dmx_ca_execute(ca->dmx, 2, ca_clear, ca);
	memzero_explicit(ca->keys, sizeof(ca->keys));
	kfree(ca);
}
