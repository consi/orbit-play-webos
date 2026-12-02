// SPDX-License-Identifier: AGPL-3.0-only
// A change to the PS5's HEVC frames that the TV's hardware decoder needs.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// What the slice-header rewrite needs to know from the SPS and PPS.
typedef struct
{
	bool ok;        // the stream has the shape hevc_trim_refs understands
	int poc_bits;   // log2_max_pic_order_cnt_lsb
	bool sao, cabac_init, chroma_offsets, filter_across, deblocking_off;
} HevcStream;

// True when the sample is parameter sets (VPS, SPS, PPS), not a picture.
bool hevc_is_parameters(const uint8_t *sample, size_t size);
void hevc_stream_init(HevcStream *hs, const uint8_t *params, size_t size);

// The PS5 lists every picture it still holds (up to 9) in each frame's
// reference picture set, though a frame uses one. LG's hardware decoder stops
// showing pictures once that list is long. This copies a frame to `out` with
// the list cut to the first `keep` pictures (never fewer than the frame uses),
// so the decoder releases the others. Returns the new size, or 0 to use the
// frame unchanged (a keyframe, or a shape not understood). *missing is set when
// the frame uses a picture an earlier cut has already released: ask for a keyframe.
size_t hevc_trim_refs(const HevcStream *hs, const uint8_t *in, size_t size, uint8_t *out, size_t cap, unsigned keep,
                      bool *missing);
