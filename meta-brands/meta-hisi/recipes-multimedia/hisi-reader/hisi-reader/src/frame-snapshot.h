/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_FRAME_SNAPSHOT_H
#define READER_FRAME_SNAPSHOT_H
#include <stdint.h>
#include <stddef.h>
#include "hi_type.h"
/* OEM MPI getter copies exactly 0x368 bytes; compiler DWARF for the matching
 * public SDK050 HI_DRV_VIDEO_FRAME_S proves sizeof=872 and source type at0.
 * ARM SDK DWARF also places width/height at 0x118/0x11c and bProgressive
 * at 0x170. Other private members stay opaque.
 * Evidence: analysis/sf8008/rea-msp-mpi-get-video-frame-assembly.json and
 * sdk050-avplay/hi_drv_video.h. This is a borrowed snapshot, not an acquired
 * video buffer: there is no frame to release. */
struct reader_frame_snapshot {
	uint32_t source_type;
	uint32_t before_geometry[69];
	uint32_t width, height;
	uint32_t before_progressive[20];
	uint32_t progressive;
	uint32_t remaining[125];
};
_Static_assert(offsetof(struct reader_frame_snapshot, width) == 0x118, "frame width offset");
_Static_assert(offsetof(struct reader_frame_snapshot, progressive) == 0x170, "frame scan offset");
_Static_assert(sizeof(struct reader_frame_snapshot) == 872, "OEM frame snapshot size");
extern HI_S32 HI_UNF_AVPLAY_GetVideoFrame(HI_HANDLE avplay, void *frame);
static inline uint32_t reader_frame_gamma(uint32_t source_type)
{
	switch (source_type) {
	case 0: return 0; /* SDR */
	case 1: case 2: return 1; /* Dolby BL/EL: HDR category, not a PQ claim */
	case 3: return 2; /* HDR10 */
	case 4: return 3; /* HLG */
	default: return UINT32_MAX; /* SLF/Technicolor do not fit E2's four values. */
	}
}
#endif
