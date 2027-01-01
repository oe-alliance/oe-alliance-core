/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * NationalChip GX1137 - start-up values
 *
 * All accesses of the start in their order, as the chip gets them on a box with a 27 MHz
 * crystal and a serial transport stream, taken from a recording of its I2C traffic. Many
 * registers are read before they are written, and some are written several times with the
 * same value. Leave it so: with a shorter list, each value once, the chip received, but its
 * memory test failed on two boxes. The names are those of the GX1133 driver, whose registers
 * these are.
 */

#ifndef GX1137_INIT_H
#define GX1137_INIT_H

#define GX_WRITE(r, v)		{ .reg = (r), .val = (v), .op = GX_OP_WRITE, .count = 1 }
/* read, then write */
#define GX_CHANGE(r, v)		GX_CHANGES(r, v, 1)
#define GX_CHANGES(r, v, n)	{ .reg = (r), .val = (v), .op = GX_OP_CHANGE, .count = (n) }
#define GX_READ(r)		{ .reg = (r), .op = GX_OP_READ, .count = 1 }
#define GX_WAIT(ms)		{ .val = (ms), .op = GX_OP_WAIT, .count = 1 }

/* clocks, pins, memory interface; resets, transport stream, PLLs, ADC, channel, DiSEqC */
static const struct gx1137_step gx1137_init_1[] = {
	GX_CHANGE(0x8100000c, 0x00000080),
	GX_CHANGES(0x8100000c, 0x00000180, 5),
	GX_WRITE(0x8200000c, 0x00000000),
	GX_WRITE(0x82000000, 0x00049024),
	GX_CHANGE(0x82000008, 0x04030103),
	GX_CHANGES(0x82000008, 0x04030183, 3),
	GX_CHANGES(0x82000008, 0x040301c3, 2),
	GX_CHANGES(0x82000008, 0x040381c3, 3),
	GX_CHANGES(0x82000008, 0x0403c1c3, 2),
	GX_CHANGES(0x82000008, 0x0483c1c3, 3),
	GX_CHANGES(0x82000008, 0x04c3c1c3, 2),
	GX_CHANGES(0x82000008, 0x84c3c1c3, 3),
	GX_CHANGE(0x82000008, 0xc4c3c1c3),
	GX_CHANGE(0x82000004, 0x05070b01),
	GX_CHANGES(0x82000004, 0x05070b81, 3),
	GX_CHANGES(0x82000004, 0x05070bc1, 2),
	GX_CHANGE(0x82000004, 0x05078bc1),
	GX_CHANGES(0x82000004, 0x05078fc1, 2),
	GX_CHANGES(0x82000004, 0x0507cfc1, 2),
	GX_CHANGES(0x82000004, 0x0587cfc1, 3),
	GX_CHANGES(0x82000004, 0x05c7cfc1, 2),
	GX_CHANGE(0x82000004, 0x85c7cfc1),
	GX_CHANGES(0x82000004, 0x87c7cfc1, 2),
	GX_CHANGE(0x82000004, 0xc7c7cfc1),
	GX_CHANGES(0x8200000c, 0x00000001, 2),
	GX_CHANGE(0x8200000c, 0x00000005),
	GX_CHANGE(0x8200000c, 0x0000000d),
	GX_CHANGE(0x8200000c, 0x0000001d),
	GX_CHANGE(0x8200000c, 0x0000003d),
	GX_CHANGE(0x8200000c, 0x0000007d),
	GX_CHANGE(0x8200000c, 0x000000fd),
	GX_CHANGE(0x8200000c, 0x000001fd),
	GX_CHANGE(0x8200000c, 0x000003fd),
	GX_CHANGE(0x8200000c, 0x000007fd),
	GX_CHANGE(0x8200000c, 0x00000ffd),
	GX_CHANGE(0x8200000c, 0x00001ffd),
	GX_CHANGES(0x82000014, 0x00000000, 5),
	GX_CHANGE(0x82000014, 0x00000800),
	GX_CHANGE(0x82000014, 0x00001800),
	GX_CHANGES(0x82000014, 0x00003800, 19),
	GX_CHANGE(0x82000010, 0x00000001),
	GX_CHANGE(0x82000010, 0x00000003),
	GX_CHANGE(0x82000010, 0x00000007),
	GX_CHANGE(0x82000010, 0x0000000f),
	GX_CHANGE(0x82000010, 0x0000001f),
	GX_CHANGE(0x82000010, 0x0000003f),
	GX_CHANGE(0x82000010, 0x0000007f),
	GX_CHANGE(0x82000010, 0x000000ff),
	GX_CHANGE(0x82000010, 0x000001ff),
	GX_CHANGES(0x82000010, 0x000003ff, 2),
	GX_CHANGE(0x82000010, 0x000013ff),
	GX_CHANGE(0x82000010, 0x000033ff),
	GX_CHANGE(0x82000010, 0x000073ff),
	GX_CHANGE(0x81000040, 0x00000113),
	GX_CHANGE(0x81000000, 0x00000001),
	GX_CHANGE(0x81000004, 0x00000414),
	GX_CHANGE(0x81000004, 0x00001414),
	GX_CHANGE(0x81000004, 0x00005414),
	GX_CHANGE(0x81000004, 0x00015414),
	GX_CHANGE(0x81000004, 0x00055414),
	GX_CHANGE(0x81000004, 0x00155414),
	GX_CHANGE(0x81000004, 0x00555414),
	GX_CHANGE(0x81000004, 0x01555414),
	GX_CHANGE(0x81000004, 0x05555414),
	GX_CHANGE(0x81000004, 0x15555414),
	GX_CHANGE(0x81000000, 0x80000001),
	GX_CHANGE(0x81000004, 0x15555416),
	GX_CHANGE(0x81000004, 0x15555456),
	GX_CHANGES(0x81000000, 0x80000011, 2),
	GX_CHANGE(0x81000020, 0xfff3ffef),
	GX_CHANGE(0x81000028, 0x000c0010),
	GX_CHANGE(0x81000000, 0x80000051),
	GX_CHANGE(0x81000000, 0x80000151),
	GX_CHANGE(0x81000010, 0x00000000),
	GX_CHANGE(0x81000018, 0x00000000),
	GX_CHANGE(0x81000010, 0x00000000),
	GX_CHANGE(0x81000018, 0x00000000),
	GX_CHANGE(0x81000010, 0x00000000),
	GX_CHANGE(0x81000018, 0x00000000),
	GX_CHANGE(0x81000010, 0x00001000),
	GX_CHANGE(0x81000018, 0x00000000),
	GX_CHANGE(0x81000010, 0x00003000),
	GX_CHANGE(0x81000018, 0x00000000),
	GX_CHANGE(0x81000010, 0x00003000),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x00003080),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x00003180),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x00003380),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x00003780),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x00007780),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x0000f780),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x0001f780),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x0003f780),
	GX_CHANGE(0x81000018, 0x00040000),
	GX_CHANGE(0x81000010, 0x0003f781),
	GX_CHANGE(0x81000018, 0x00040001),
	GX_CHANGE(0x81000010, 0x2003f781),
	GX_CHANGE(0x81000018, 0x20040001),
	GX_CHANGE(0x81000010, 0x6003f781),
	GX_CHANGE(0x81000018, 0x60040001),
	GX_CHANGE(0x81000010, 0xe003f781),
	GX_CHANGE(0x81000018, 0xe0040001),
	GX_CHANGE(0x81000014, 0x00000001),
	GX_CHANGE(0x8100001c, 0x00000001),
	GX_CHANGE(0x81000014, 0x00000003),
	GX_CHANGE(0x8100001c, 0x00000003),
	GX_CHANGE(0x81000014, 0x00000007),
	GX_CHANGE(0x8100001c, 0x00000007),
	GX_CHANGE(0x81000014, 0x0000000f),
	GX_CHANGE(0x8100001c, 0x0000000f),
	GX_CHANGE(0x81000014, 0x0000001f),
	GX_CHANGE(0x8100001c, 0x0000001f),
	GX_CHANGE(0x81000014, 0x0000003f),
	GX_CHANGE(0x8100001c, 0x0000003f),
	GX_CHANGE(0x81000014, 0x0000007f),
	GX_CHANGE(0x8100001c, 0x0000007f),
	GX_WRITE(0xff9b, 0x02),
	GX_WRITE(0xff9b, 0x00),
	GX_WRITE(0xff9b, 0x01),
	GX_WRITE(0xff9b, 0x00),
	GX_WRITE(0xff9b, 0x10),
	GX_WRITE(0xff9b, 0x00),
	GX_CHANGE(0xff90, 0x00),
	GX_READ(0xfffa),
	GX_CHANGE(0xfff4, 0x27),
	GX_CHANGE(0xfff4, 0x07),
	GX_CHANGE(0xffce, 0x79),
	GX_CHANGE(0xffc2, 0x08),
	GX_WRITE(0xffc8, 0x90),
	GX_WRITE(0xffc9, 0xff),
	GX_WRITE(0xffca, 0xff),
	GX_WRITE(0xffcb, 0xff),
	GX_WRITE(0xffcc, 0xf8),
	GX_WRITE(0xffcd, 0xfa),
	GX_CHANGE(0xffd1, 0x02),
	GX_WAIT(10),
	GX_WRITE(0xffd1, 0x00),
	GX_WRITE(0x0f23, 0x80),
	GX_CHANGE(0xfd1f, 0x08),
	GX_WRITE(0xffa0, 0xc1),
	GX_WRITE(0xffa1, 0x35),
	GX_WRITE(0xffa2, 0xe1),
	GX_WRITE(0xffa3, 0x35),
	GX_WRITE(0xffa4, 0xa1),
	GX_WRITE(0xffa5, 0x25),
	GX_WRITE(0xff9f, 0x0f),
	GX_WRITE(0xff9f, 0x00),
	GX_WRITE(0xff91, 0xf3),
	GX_WRITE(0xff92, 0x01),
	GX_CHANGE(0xff92, 0x01),
	GX_CHANGE(0xff91, 0xf3),
	GX_CHANGE(0xff92, 0x01),
	GX_WAIT(17),
	GX_CHANGE(0xff91, 0xf0),
	GX_WRITE(0xff91, 0xf3),
	GX_CHANGE(0xff91, 0x73),
	GX_WRITE(0xff91, 0xf3),
	GX_WRITE(0xffe5, 0x01),
	GX_CHANGE(0xffae, 0x01),
	GX_CHANGE(0xffe7, 0xad),
	GX_CHANGE(0xffc4, 0x02),
	GX_CHANGE(0xffc4, 0x22),
	GX_CHANGE(0xffea, 0xf0),
	GX_WRITE(0xffc0, 0x01),
	GX_WRITE(0xffd1, 0x0d),
	GX_WAIT(12),
	GX_WRITE(0xffd1, 0x00),
	GX_WRITE(0xf235, 0x75),                 /* clk_ok_sel */
	GX_CHANGE(0xf236, 0x4f),                /* auto_rst */
	GX_READ(0xff90),
	GX_READ(0xfffe),
	GX_READ(0xfff3),
	GX_CHANGE(0xf241, 0x1d),                /* agc_std */
	GX_CHANGE(0xf246, 0xdc),                /* agc_mode */
	GX_WRITE(0xf250, 0x64),                 /* min_fs */
	GX_CHANGE(0xf29e, 0xe0),                /* ffe_ctrl2 */
	GX_CHANGE(0xf29d, 0x67),                /* ffe_ctrl1 */
	GX_CHANGE(0xf279, 0x9c),                /* tim_loop_bw */
	GX_CHANGE(0xf286, 0x23),                /* bbc_bw_ctrl */
	GX_WRITE(0xf290, 0x02),                 /* equ_speed */
	GX_CHANGE(0xf236, 0x47),                /* auto_rst */
	GX_CHANGE(0xf2d0, 0x37),                /* rsd_err_static_ctrl */
	GX_CHANGE(0xf289, 0x58),                /* fb_fscan */
	GX_CHANGE(0xf28f, 0x3f),                /* msk_pll_ok */
	GX_WRITE(0xf2ac, 0x81),                 /* ldpc_bch_adj */
	GX_CHANGE(0xf261, 0x16),                /* bcs_fs_filt */
	GX_CHANGES(0xf2b3, 0x30, 2),            /* bch_tst_sel */
	GX_WRITE(0xf2b7, 0xaa),
	GX_WRITE(0xf2b8, 0x10),
	GX_WRITE(0xf2b9, 0x01),
	GX_CHANGE(0xf2fa, 0x03),                /* ca_ctrl */
	GX_CHANGE(0xf2fa, 0x01),                /* ca_ctrl */
	GX_WRITE(0xf2fb, 0x40),                 /* ca_div */
	GX_WRITE(0xf2e7, 0x00),                 /* cfg_ts_2 */
	GX_CHANGES(0xf2e0, 0x28, 2),            /* ts_mode */
	GX_CHANGE(0xf280, 0x29),                /* flag_dmy */
	GX_WRITE(0xf24e, 0x11),
	GX_WRITE(0xf26a, 0x42),
	GX_CHANGE(0xf256, 0x35),                /* bcs_rst */
	GX_WRITE(0xf270, 0xc0),                 /* fsample_cfg_l */
	GX_WRITE(0xf271, 0xd4),                 /* fsample_cfg_m */
	GX_WRITE(0xf272, 0x01),                 /* fsample_cfg_h */
	GX_CHANGE(0xf2ef, 0xc4),                /* s2_mode_code */
	GX_CHANGE(0xf208, 0x60),
	GX_WRITE(0xf20e, 0x40),
	GX_CHANGE(0xf208, 0x70),
	GX_WRITE(0xf20e, 0x28),
	GX_CHANGE(0xf20c, 0x42),
	GX_CHANGE(0xf20d, 0x04),
	GX_CHANGE(0xf21f, 0x00),
	GX_WRITE(0xf270, 0x9c),                 /* fsample_cfg_l */
	GX_WRITE(0xf271, 0xda),                 /* fsample_cfg_m */
	GX_WRITE(0xf272, 0x01),                 /* fsample_cfg_h */
	GX_CHANGE(0xff70, 0x00),
	GX_CHANGE(0xff74, 0x8f),
	GX_CHANGE(0xff73, 0x8f),
	GX_CHANGE(0xff73, 0x9f),
	GX_CHANGE(0xff74, 0x8f),
	GX_WRITE(0xff71, 0x32),
	GX_CHANGE(0xff72, 0x01),
	GX_CHANGE(0xf22b, 0x84),
	GX_CHANGE(0xf28e, 0x7c),                /* scan_speed */
	GX_CHANGE(0xf284, 0x88),                /* pd_gain */
	GX_CHANGE(0xf249, 0xd9),                /* agc_amp */
	GX_WRITE(0xf290, 0x06),                 /* equ_speed */
	GX_CHANGE(0xf281, 0xa6),                /* plh_thresh */
	GX_CHANGE(0xf280, 0x09),                /* flag_dmy */
	GX_CHANGE(0xf287, 0x81),                /* bw_ctrl2 */
	GX_CHANGES(0xf280, 0x0b, 2),            /* flag_dmy */
	GX_CHANGE(0xf28a, 0xda),                /* bbc_ok_bound */
	GX_CHANGE(0xf288, 0x41),                /* bw_phase_sel */
	GX_CHANGE(0xf28a, 0xca),                /* bbc_ok_bound */
	GX_CHANGE(0xf28a, 0xda),                /* bbc_ok_bound */
	GX_CHANGE(0xf28f, 0x3f),                /* msk_pll_ok */
	GX_CHANGE(0xf28a, 0xca),                /* bbc_ok_bound */
	GX_CHANGE(0xf28a, 0xda),                /* bbc_ok_bound */
	GX_CHANGE(0xf288, 0x4a),                /* bw_phase_sel */
	GX_CHANGE(0xf28a, 0xca),                /* bbc_ok_bound */
	GX_READ(0xfffa),
	GX_WRITE(0xf2fb, 0x31),                 /* ca_div */
	GX_CHANGE(0xf296, 0x20),                /* scram_1x1y0x_h */
	GX_WRITE(0xf29b, 0x00),                 /* scram_0x_m */
	GX_WRITE(0xf29c, 0x01),                 /* scram_0x_l */
	GX_CHANGE(0xf23d, 0x15),
	GX_CHANGE(0xf2e1, 0x5e),                /* pls_0 */
	GX_CHANGE(0xf296, 0x20),                /* scram_1x1y0x_h */
	GX_CHANGE(0xf2ab, 0x36),                /* ldpc_bch_jump */
	GX_CHANGE(0xf296, 0x60),                /* scram_1x1y0x_h */
	GX_CHANGES(0xf216, 0x00, 2),
	GX_CHANGE(0xf2b4, 0x08),                /* bch_err_sta_len_mod */
	GX_WRITE(0xf23f, 0x98),                 /* tst_mod_sel */
	GX_CHANGES(0xf211, 0xa0, 2),
	GX_CHANGE(0xf227, 0x40),
	GX_CHANGE(0xf227, 0x41),
	GX_CHANGE(0xf227, 0xc1),
	GX_CHANGE(0xf227, 0xd1),
	GX_WRITE(0xf227, 0xc1),
	GX_CHANGE(0xf281, 0x66),                /* plh_thresh */
	GX_CHANGE(0xf264, 0x56),                /* bcs_pls2 */
	GX_CHANGE(0xf221, 0xc0),
	GX_WRITE(0xf220, 0x96),
	GX_CHANGE(0xf22b, 0xa4),
	GX_CHANGE(0xf265, 0x04),                /* bcs_pls3 */
	GX_CHANGE(0xf289, 0x56),                /* fb_fscan */
	GX_CHANGE(0xf287, 0x8e),                /* bw_ctrl2 */
	GX_CHANGE(0xf212, 0x33),
	GX_CHANGE(0xf261, 0x16),                /* bcs_fs_filt */
	GX_CHANGE(0xf291, 0x36),                /* equ_ctl */
	GX_CHANGE(0xf291, 0x06),                /* equ_ctl */
	GX_CHANGE(0xf216, 0xc0),
	GX_CHANGE(0xf21c, 0xff),
	GX_CHANGE(0xf21b, 0xff),
	GX_CHANGE(0xf21d, 0x3f),
	GX_CHANGE(0xf22a, 0x63),
	GX_CHANGE(0xf2a7, 0x04),                /* ldpc_tsid_ctrl */
	GX_CHANGE(0xf266, 0xbf),                /* bcs_pls4 */
	GX_CHANGE(0xf2af, 0x20),                /* ldpc_pls_rout */
	GX_CHANGES(0xf225, 0x4f, 4),
};

/* index written one after the other, meaning unknown */
static const u8 gx1137_index[] = {
	0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f, 0x80, 0x81, 0x82, 0x83,
	0xb0, 0xb1, 0xbc, 0xbd, 0xc0, 0xc1, 0xc4, 0xc5, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf,
	0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
};

static const struct gx1137_step gx1137_init_2[] = {
	GX_CHANGE(0xf22b, 0xa4),
	GX_CHANGE(0xf26d, 0x3a),
	GX_CHANGE(0xf262, 0x07),                /* bcs_pls0 */
	GX_CHANGE(0xf264, 0x56),                /* bcs_pls2 */
	GX_CHANGE(0xf289, 0x36),                /* fb_fscan */
	GX_CHANGE(0xf221, 0xe1),
};

#endif
