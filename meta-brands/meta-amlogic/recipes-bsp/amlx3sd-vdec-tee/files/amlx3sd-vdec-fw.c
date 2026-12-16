// SPDX-License-Identifier: GPL-2.0
/*
 * Hand the signed video decoder firmware package to the Amlogic secure OS,
 * as the vendor tee_preload_fw does: the trusted application checks it and
 * keeps it, the kernel then loads each decoder firmware through the TEE.
 *
 * Two trusted application interfaces exist:
 * - SM1 (S905X3): the session opens without parameters, one command takes
 *   the package body and its 256-byte header.
 * - SC2 (S905X4): the session opens with the package size and the header
 *   size, then the package follows in 128 KiB pieces (as libtee_load_video_fw
 *   of the box's Android does). The SM1 open is refused there with
 *   TEEC_ERROR_BAD_PARAMETERS from the trusted application.
 * - S7 (S905Y5): as SC2, but the second open parameter is the version of the
 *   caller (1.0). The session also opens without parameters, only the SM1
 *   command is refused with TEEC_ERROR_BAD_PARAMETERS. The box's package has a
 *   32 KiB clear part ("PWEN") in front, which the trusted application does not take.
 *
 * Exit status: 0 loaded, 1 refused, 2 the secure OS is not ready yet (retry).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tee_client_api.h>

#define FW_HEAD 256
#define SC2_CHUNK 0x20000
#define PWEN_SKIP 0x8000

static const TEEC_UUID video_fw_ta = {
	0x526fc4fc, 0x7ee6, 0x4a12,
	{ 0x96, 0xe3, 0x83, 0xda, 0x95, 0x65, 0xbc, 0xe8 }
};

static TEEC_Result load_sm1(TEEC_Session *sess, unsigned char *buf, long size,
			    uint32_t *origin)
{
	TEEC_Operation op = { 0 };

	op.paramTypes = TEEC_PARAM_TYPES(TEEC_MEMREF_TEMP_INPUT,
					 TEEC_MEMREF_TEMP_INPUT,
					 TEEC_VALUE_INPUT, TEEC_NONE);
	op.params[0].tmpref.buffer = buf + FW_HEAD;
	op.params[0].tmpref.size = size - FW_HEAD;
	op.params[1].tmpref.buffer = buf;
	op.params[1].tmpref.size = FW_HEAD;
	op.params[2].value.a = 0;
	return TEEC_InvokeCommand(sess, 0, &op, origin);
}

static TEEC_Result load_sc2(TEEC_Session *sess, unsigned char *buf, long size,
			    uint32_t *origin)
{
	TEEC_Result res = TEEC_SUCCESS;
	long done = 0;

	while (done < size) {
		TEEC_Operation op = { 0 };
		long n = size - done < SC2_CHUNK ? size - done : SC2_CHUNK;

		op.paramTypes = TEEC_PARAM_TYPES(TEEC_MEMREF_TEMP_INPUT, TEEC_NONE,
						 TEEC_NONE, TEEC_NONE);
		op.params[0].tmpref.buffer = buf + done;
		op.params[0].tmpref.size = n;
		res = TEEC_InvokeCommand(sess, 0, &op, origin);
		/* TEEC_ERROR_BUSY: piece taken, the trusted application wants more */
		if (res != TEEC_SUCCESS && res != TEEC_ERROR_BUSY)
			return res;
		done += op.params[0].tmpref.size ? (long)op.params[0].tmpref.size : n;
	}
	return res;
}

static TEEC_Result open_sized(TEEC_Context *ctx, TEEC_Session *sess, long size,
			      uint32_t second, uint32_t *origin)
{
	TEEC_Operation op = { 0 };

	op.paramTypes = TEEC_PARAM_TYPES(TEEC_VALUE_INPUT, TEEC_VALUE_INPUT,
					 TEEC_NONE, TEEC_NONE);
	op.params[0].value.a = size;
	op.params[1].value.a = second;
	return TEEC_OpenSession(ctx, sess, &video_fw_ta, TEEC_LOGIN_PUBLIC,
				NULL, &op, origin);
}

/* as load_sec_firmware() of the S7 libtee_load_video_fw */
static long clear_part(const unsigned char *buf, long size)
{
	if (size > PWEN_SKIP + 2 * FW_HEAD && !memcmp(buf, "PWEN", 4) &&
	    memcmp(buf + PWEN_SKIP + FW_HEAD, "KCAP", 4))
		return PWEN_SKIP;
	return 0;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/lib/firmware/video/video_ucode.bin";
	TEEC_Context ctx;
	TEEC_Session sess;
	TEEC_Result res;
	uint32_t origin = 0;
	unsigned char *buf;
	const char *iface = "SM1";
	long size;
	FILE *f;

	f = fopen(path, "rb");
	if (!f) {
		perror(path);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size <= FW_HEAD) {
		fprintf(stderr, "%s: too small\n", path);
		return 1;
	}
	buf = malloc(size);
	if (!buf || fread(buf, 1, size, f) != (size_t)size) {
		fprintf(stderr, "%s: read failed\n", path);
		return 1;
	}
	fclose(f);

	res = TEEC_InitializeContext(NULL, &ctx);
	if (res != TEEC_SUCCESS) {
		fprintf(stderr, "TEEC_InitializeContext: 0x%x\n", res);
		return 2;
	}
	res = TEEC_OpenSession(&ctx, &sess, &video_fw_ta, TEEC_LOGIN_PUBLIC,
			       NULL, NULL, &origin);
	if (res == TEEC_ERROR_BAD_PARAMETERS && origin == TEEC_ORIGIN_TRUSTED_APP) {
		iface = "SC2";
		res = open_sized(&ctx, &sess, size, FW_HEAD, &origin);
	}
	if (res != TEEC_SUCCESS) {
		fprintf(stderr, "TEEC_OpenSession (%s): 0x%x origin 0x%x\n", iface, res, origin);
		TEEC_FinalizeContext(&ctx);
		free(buf);
		/* the secure OS cannot load trusted applications yet */
		return res == TEEC_ERROR_BAD_STATE ? 2 : 1;
	}

	if (iface[1] == 'C')
		res = load_sc2(&sess, buf, size, &origin);
	else
		res = load_sm1(&sess, buf, size, &origin);
	TEEC_CloseSession(&sess);

	if (iface[1] == 'M' && res == TEEC_ERROR_BAD_PARAMETERS &&
	    origin == TEEC_ORIGIN_TRUSTED_APP) {
		long skip = clear_part(buf, size);

		iface = "S7";
		res = open_sized(&ctx, &sess, size - skip, 1, &origin);
		if (res == TEEC_SUCCESS) {
			res = load_sc2(&sess, buf + skip, size - skip, &origin);
			TEEC_CloseSession(&sess);
		}
	}
	TEEC_FinalizeContext(&ctx);
	free(buf);
	if (res != TEEC_SUCCESS) {
		fprintf(stderr, "load video firmware (%s): 0x%x origin 0x%x\n", iface, res, origin);
		return 1;
	}
	printf("video firmware loaded into the TEE (%s interface)\n", iface);
	return 0;
}
