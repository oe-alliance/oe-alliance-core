/* Wiring taken from the Android system (tvh8.exe, board "cvlcdais"): the satellite tuner is the inner
 * one, the tuner for DVB-T2 and cable the outer one. */
	{
		.id = 0,
		.type = HIDVB_FRONTEND_SI2166_AV2017,
		.bus = 1,
		.demod_addr = 0x64,
		.rf_addr = 0x62,
		.reset_gpio = 67,
		.ts_port = 0x20,	/* HI_UNF_DMX_PORT_TSI_0 */
	},
	{
		.id = 1,
		.type = HIDVB_FRONTEND_AVL6762_MXL608,
		.bus = 2,
		.demod_addr = 0x14,
		.rf_addr = 0x60,
		.reset_gpio = 60,
		.ts_port = 0x21,	/* HI_UNF_DMX_PORT_TSI_1 */
	},
