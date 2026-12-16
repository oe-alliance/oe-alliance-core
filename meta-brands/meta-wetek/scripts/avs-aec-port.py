#!/usr/bin/env python3
"""Port the Amlogic avsp_trans.c (AVS+ AEC to AVS VLC transcoder) to amvdec.

Usage: avs-aec-port.py <ce_avs_avsp_trans.c> <out codec_avs_aec.c>

- every file-scope definition becomes static (the vendor file exports
  hundreds of generic names such as init, header, get_bits)
- register access goes through the amvdec DOS helpers
- the bitstream is read by the CPU from the coherent VIFIFO instead of the
  AMRISC LMEM DMA
- the buffers come from struct avs_aec_ctx instead of avs.c globals
- io_printf/pr_info become pr_debug
"""
import re
import sys

src = open(sys.argv[1]).read()

HEADER = '''// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2017 Amlogic, Inc. All rights reserved.
 *
 * AVS+ arithmetic entropy coding (AEC) to AVS VLC transcoder.  The GXBB/GXL
 * AVS firmware has no AEC decoder: for every AEC picture it parks with
 * LONG_CABAC_REQ set, and the host rewrites the picture as AVS Jizhun VLC
 * into LONG_CABAC_DES_ADDR.
 *
 * Ported from the Amlogic avsp_trans.c (media_modules, amlogic-4.9): file
 * scope made static, the stream read by the CPU from the coherent VIFIFO
 * instead of the AMRISC LMEM DMA, and the buffers taken from the codec.
 */

#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/string.h>

#include "codec_avs.h"
#include "dos_regs.h"
#include "amvdec_helpers.h"

#define AVSP_LONG_CABAC

static struct avs_aec_ctx *aec;

#define READ_VREG(reg)		meson_amvdec_read_dos(aec->core, (reg))
#define WRITE_VREG(reg, val)	meson_amvdec_write_dos(aec->core, (reg), (val))
#define avs_get_debug_flag()	0

static int u_v(int leninbits, char *tracestring);
static int read_bitstream(unsigned char *buf, int size);

'''

# Drop everything up to and including "#ifdef AVSP_LONG_CABAC" after avs.h
i = src.index('#include "avs.h"')
j = src.index('#ifdef AVSP_LONG_CABAC', i)
body = src[j + len('#ifdef AVSP_LONG_CABAC'):]
# ...and the matching #endif at the very end of the file
body = body.rstrip()
assert body.endswith('#endif'), body[-50:]
body = body[:-len('#endif')]

body = body.replace('#define io_printf pr_info', '#define io_printf pr_debug')
body = re.sub(r'\bpr_info\(', 'pr_debug(', body)

# --- buffers ---------------------------------------------------------------
body = body.replace('''	local_heap_adr = (unsigned char *)(avsp_heap_adr +
	MAX_CODED_FRAME_SIZE);''', '''	local_heap_adr = aec->heap + MAX_CODED_FRAME_SIZE;''')
body = body.replace('tmp_buf = (unsigned char *)avsp_heap_adr;',
                    'tmp_buf = aec->heap;')
body = body.replace('es_buf = es_write_addr_virt;', 'es_buf = aec->es_buf;')

# --- the bitstream read ----------------------------------------------------
a = body.index('void move_bitstream(unsigned int move_from_addr')
b = body.index('int read_bitstream(unsigned char *buf, int size)')
body = body[:a] + '''/*
 * Copy from the VIFIFO ring, as the firmware's LMEM DMA did: the addresses
 * are bus addresses inside [vld_mem_start_addr, vld_mem_end_addr + 8).
 */
void move_bitstream(unsigned int move_from_addr, u8 *move_to,
		int move_size)
{
	u32 ring = vld_mem_end_addr + 8 - vld_mem_start_addr;
	s64 off;
	u32 pos, n;

	if (vld_mem_start_addr < aec->vififo_paddr || !ring ||
	    vld_mem_start_addr - aec->vififo_paddr + ring > aec->vififo_size) {
		memset(move_to, 0, move_size);
		transcoding_error_flag = 1;
		return;
	}
	off = ((s64)move_from_addr - vld_mem_start_addr) % ring;
	pos = off < 0 ? off + ring : off;
	while (move_size > 0) {
		n = min_t(u32, move_size, ring - pos);
		memcpy(move_to, aec->vififo_vaddr +
		       (vld_mem_start_addr - aec->vififo_paddr) + pos, n);
		move_to += n;
		move_size -= n;
		pos = 0;
	}
}

''' + body[b:]

old_read = '''		dma_sync_single_for_cpu(amports_get_dma_device(),
				bitstream_read_tmp_phy, SVA_STREAM_BUF_SIZE,
				DMA_FROM_DEVICE);

		move_bitstream(bitstream_read_ptr, bitstream_read_tmp_phy,
				SVA_STREAM_BUF_SIZE);
'''
assert old_read in body
body = body.replace(old_read, '''		move_bitstream(bitstream_read_ptr, aec->read_tmp,
				SVA_STREAM_BUF_SIZE);
''')
body = body.replace('unsigned int *TMP_BUF_32 = (unsigned int *)bitstream_read_tmp;',
                    'unsigned int *TMP_BUF_32 = (unsigned int *)aec->read_tmp;')

old_sync = '''		dma_sync_single_for_device(amports_get_dma_device(),
			es_write_addr_phy,
			es_ptr, DMA_TO_DEVICE);
'''
assert old_sync in body
body = body.replace(old_sync, '')

# --- entry point -----------------------------------------------------------
body = body.replace('''#ifdef AVSP_LONG_CABAC
int process_long_cabac(void)
#else
void main(void)
#endif''', '''int meson_amvdec_avs_aec_run(struct avs_aec_ctx *ctx)''')
body = body.replace('''	transcoding_error_flag = 0;
	ret = 0;
	es_buf = aec->es_buf;''', '''	aec = ctx;
	transcoding_error_flag = 0;
	ret = 0;
	es_buf = aec->es_buf;''')
# report a transcoding error to the caller as well
body = body.replace('''	if (transcoding_error_flag == 0) {
#if 1

		wmb(); /**/
#endif
	}''', '''	if (transcoding_error_flag)
		ret = -1;
	/* the firmware reads es_buf once LONG_CABAC_REQ drops */
	wmb();''')

# --- file scope static -----------------------------------------------------
def strip_code(line, state):
    """Remove comments and string/char literals; state tracks /* */."""
    out = []
    k = 0
    n = len(line)
    while k < n:
        if state['c']:
            e = line.find('*/', k)
            if e < 0:
                return ''.join(out)
            state['c'] = False
            k = e + 2
            continue
        ch = line[k]
        if line.startswith('/*', k):
            state['c'] = True
            k += 2
            continue
        if line.startswith('//', k):
            break
        if ch in '"\'':
            q = ch
            k += 1
            while k < n and line[k] != q:
                k += 2 if line[k] == '\\' else 1
            k += 1
            continue
        out.append(ch)
        k += 1
    return ''.join(out)


TYPE_START = re.compile(
    r'^(const\s|unsigned\s|signed\s|int\s|void\s|char\s|short\s|long\s|'
    r'struct\s+\w+\s*\*|struct\s+\w+\s+\w|u8\s|u32\s)')
TYPE_DEF = re.compile(r'^struct\s+\w+\s*\{?\s*$')

lines = body.split('\n')
depth = 0
state = {'c': False}
paren = 0
for idx, line in enumerate(lines):
    code = strip_code(line, state)
    if depth == 0 and paren == 0 and not line.startswith((' ', '\t', '#')):
        if TYPE_START.match(line) and not TYPE_DEF.match(line):
            lines[idx] = 'static ' + line
    depth += code.count('{') - code.count('}')
    paren += code.count('(') - code.count(')')
    assert depth >= 0, (idx, line)
body = '\n'.join(lines)

# vendor leftovers the transcoder never calls
for pat in (r'static unsigned char bit\[8\]', r'static void readrunlenghtfrombuffer_aec\(',
            r'static void linfo_se\('):
    m = re.search('^' + pat, body, re.M)
    assert m, pat
    body = body[:m.start()] + body[m.start():].replace('static ', 'static __maybe_unused ', 1)

# the entry point stays global
body = body.replace('static int meson_amvdec_avs_aec_run(', 'int meson_amvdec_avs_aec_run(')

open(sys.argv[2], 'w').write(HEADER + body.lstrip('\n') + '\n')
