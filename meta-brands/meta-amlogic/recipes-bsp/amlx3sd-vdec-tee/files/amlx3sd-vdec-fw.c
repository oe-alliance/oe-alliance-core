// SPDX-License-Identifier: GPL-2.0
/*
 * Hand the signed video decoder firmware package to the Amlogic secure OS,
 * as the vendor tee_preload_fw does: the trusted application checks it and
 * keeps it, the kernel then loads each decoder firmware through the TEE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <tee_client_api.h>

#define FW_HEAD 256

static const TEEC_UUID video_fw_ta = {
	0x526fc4fc, 0x7ee6, 0x4a12,
	{ 0x96, 0xe3, 0x83, 0xda, 0x95, 0x65, 0xbc, 0xe8 }
};

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/lib/firmware/video/video_ucode.bin";
	TEEC_Context ctx;
	TEEC_Session sess;
	TEEC_Operation op = { 0 };
	TEEC_Result res;
	uint32_t origin = 0;
	unsigned char *buf;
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
		return 1;
	}
	res = TEEC_OpenSession(&ctx, &sess, &video_fw_ta, TEEC_LOGIN_PUBLIC,
			       NULL, NULL, &origin);
	if (res != TEEC_SUCCESS) {
		fprintf(stderr, "TEEC_OpenSession: 0x%x origin 0x%x\n", res, origin);
		TEEC_FinalizeContext(&ctx);
		return 1;
	}

	op.paramTypes = TEEC_PARAM_TYPES(TEEC_MEMREF_TEMP_INPUT,
					 TEEC_MEMREF_TEMP_INPUT,
					 TEEC_VALUE_INPUT, TEEC_NONE);
	op.params[0].tmpref.buffer = buf + FW_HEAD;
	op.params[0].tmpref.size = size - FW_HEAD;
	op.params[1].tmpref.buffer = buf;
	op.params[1].tmpref.size = FW_HEAD;
	op.params[2].value.a = 0;
	res = TEEC_InvokeCommand(&sess, 0, &op, &origin);

	TEEC_CloseSession(&sess);
	TEEC_FinalizeContext(&ctx);
	free(buf);
	if (res != TEEC_SUCCESS) {
		fprintf(stderr, "load video firmware: 0x%x origin 0x%x\n", res, origin);
		return 1;
	}
	printf("video firmware loaded into the TEE\n");
	return 0;
}
