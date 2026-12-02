// SPDX-License-Identifier: AGPL-3.0-only
#include "media/hevc.h"

#include <stdbool.h>
#include <string.h>

#define NAL_SPS 33
#define NAL_PPS 34
#define MAX_BITS (256 * 8) // parameter sets and slice headers are well under 256 bytes

// One NAL unit as a string of bits, without emulation prevention bytes.
typedef struct
{
	uint8_t bit[MAX_BITS + 64];
	uint16_t raw_end[MAX_BITS / 8 + 8]; // input bytes used up to and including each byte kept
	size_t count, pos;
	bool bad;
} Bits;

static void load(Bits *b, const uint8_t *nal, size_t size)
{
	memset(b, 0, sizeof(*b));
	for(size_t i = 0; i < size; i++)
	{
		if(i >= 2 && nal[i] == 3 && !nal[i - 1] && !nal[i - 2])
			continue; // emulation prevention
		if(b->count + 8 > MAX_BITS)
		{
			b->bad = true;
			return;
		}
		b->raw_end[b->count / 8] = (uint16_t)(i + 1);
		for(int k = 7; k >= 0; k--)
			b->bit[b->count++] = (nal[i] >> k) & 1;
	}
}

static unsigned u(Bits *b, int n)
{
	unsigned v = 0;
	for(int i = 0; i < n; i++)
	{
		if(b->pos >= b->count)
		{
			b->bad = true;
			return 0;
		}
		v = (v << 1) | b->bit[b->pos++];
	}
	return v;
}

static unsigned ue(Bits *b)
{
	int zeros = 0;
	while(!b->bad && !u(b, 1))
		if(++zeros > 24)
			b->bad = true;
	return b->bad ? 0 : (1u << zeros) - 1 + u(b, zeros);
}

static const uint8_t *next_start(const uint8_t *p, const uint8_t *end)
{
	for(; p + 3 <= end; p++)
		if(!p[0] && !p[1] && p[2] == 1)
			return p;
	return end;
}

static int se(Bits *b)
{
	unsigned k = ue(b);
	return k & 1 ? (int)((k + 1) / 2) : -(int)(k / 2);
}

static void put_ue(Bits *b, unsigned v)
{
	unsigned code = v + 1;
	int len = 0;
	for(unsigned t = code; t > 1; t >>= 1)
		len++;
	for(int i = 0; i < len; i++)
		b->bit[b->count++] = 0;
	for(int i = len; i >= 0; i--)
		b->bit[b->count++] = (code >> i) & 1;
}

// Writes the bits as a NAL unit body with emulation prevention; returns its size or 0.
static size_t store(const Bits *b, uint8_t *out, size_t cap)
{
	size_t n = 0;
	int zeros = 0;
	for(size_t i = 0; i < b->count; i += 8)
	{
		uint8_t byte = 0;
		for(int k = 0; k < 8; k++)
			byte = (uint8_t)(byte << 1 | b->bit[i + (size_t)k]);
		if(zeros >= 2 && byte <= 3)
		{
			if(n >= cap)
				return 0;
			out[n++] = 3;
			zeros = 0;
		}
		if(n >= cap)
			return 0;
		out[n++] = byte;
		zeros = byte ? 0 : zeros + 1;
	}
	return n;
}

// ---------------------------------------------------------------- reference picture sets

#define SLICE_HEADER_BYTES 96 // the part of a slice NAL that can hold its header

bool hevc_is_parameters(const uint8_t *sample, size_t size)
{
	const uint8_t *nal = next_start(sample, sample + (size < 8 ? size : 8)) + 3;
	if(nal >= sample + size)
		return false;
	int type = (nal[0] >> 1) & 0x3f;
	return type >= 32 && type <= NAL_PPS;
}

void hevc_stream_init(HevcStream *hs, const uint8_t *params, size_t size)
{
	memset(hs, 0, sizeof(*hs));
	bool sps_ok = false, pps_ok = false;
	const uint8_t *end = params + size;
	for(const uint8_t *sc = next_start(params, end); sc < end;)
	{
		const uint8_t *nal = sc + 3, *next = next_start(nal, end);
		int type = nal < end ? (nal[0] >> 1) & 0x3f : -1;
		Bits b;
		if(type == NAL_SPS)
		{
			load(&b, nal, (size_t)(next - nal));
			Bits r = b; // read from the start: sps ids, profile, then the fields wanted
			r.pos = 16 + 4 + 3 + 1 + 96;
			ue(&r);
			if(ue(&r) == 3)
				u(&r, 1);
			ue(&r);
			ue(&r);
			if(u(&r, 1))
				for(int i = 0; i < 4; i++)
					ue(&r);
			ue(&r);
			ue(&r);
			hs->poc_bits = (int)ue(&r) + 4;
			u(&r, 1);
			for(int i = 0; i < 3; i++)
				ue(&r); // dpb, reorder, latency (one sub-layer)
			for(int i = 0; i < 6; i++)
				ue(&r); // coding and transform block sizes and depths
			bool scaling = u(&r, 1);
			u(&r, 1); // amp_enabled_flag
			hs->sao = u(&r, 1);
			bool pcm = u(&r, 1);
			unsigned sets = pcm ? 1 : ue(&r);
			bool long_term = u(&r, 1), temporal_mvp = u(&r, 1);
			sps_ok = !r.bad && !scaling && !pcm && !sets && !long_term && !temporal_mvp;
		}
		else if(type == NAL_PPS)
		{
			load(&b, nal, (size_t)(next - nal));
			u(&b, 16);
			ue(&b); // pps_pic_parameter_set_id
			ue(&b); // pps_seq_parameter_set_id
			bool dependent = u(&b, 1), output_flag = u(&b, 1);
			unsigned extra = u(&b, 3);
			u(&b, 1); // sign_data_hiding_enabled_flag
			hs->cabac_init = u(&b, 1);
			unsigned l0 = ue(&b);
			ue(&b);   // num_ref_idx_l1_default_active_minus1
			se(&b);   // init_qp_minus26
			u(&b, 2); // constrained_intra_pred_flag, transform_skip_enabled_flag
			if(u(&b, 1))
				ue(&b); // diff_cu_qp_delta_depth
			se(&b);
			se(&b); // chroma qp offsets
			hs->chroma_offsets = u(&b, 1);
			bool weighted = u(&b, 1);
			u(&b, 2); // weighted_bipred_flag, transquant_bypass_enabled_flag
			bool tiles = u(&b, 1), wavefront = u(&b, 1);
			hs->filter_across = u(&b, 1);
			bool override = false;
			if(u(&b, 1)) // deblocking_filter_control_present_flag
			{
				override = u(&b, 1);
				hs->deblocking_off = u(&b, 1);
				if(!hs->deblocking_off)
				{
					se(&b);
					se(&b);
				}
			}
			bool scaling = u(&b, 1), list_mod = u(&b, 1);
			ue(&b); // log2_parallel_merge_level_minus2
			bool extension = u(&b, 1);
			pps_ok = !b.bad && !dependent && !output_flag && !extra && !l0 && !weighted && !tiles && !wavefront &&
			         !override && !scaling && !list_mod && !extension;
		}
		sc = next;
	}
	hs->ok = sps_ok && pps_ok;
}

size_t hevc_trim_refs(const HevcStream *hs, const uint8_t *in, size_t size, uint8_t *out, size_t cap, unsigned keep,
                      bool *missing)
{
	*missing = false;
	if(!hs->ok || size < 8 || in[0] || in[1])
		return 0;
	// One picture in one slice: a start code, then a single TRAIL slice NAL.
	size_t start = in[2] == 1 ? 3 : (!in[2] && in[3] == 1 ? 4 : 0);
	if(!start)
		return 0;
	const uint8_t *nal = in + start, *end = in + size;
	if(next_start(nal, end) != end)
		return 0;
	int type = (nal[0] >> 1) & 0x3f;
	if(type > 9) // not a trailing or leading picture: IRAP and parameter sets have no such list
		return 0;

	Bits b;
	size_t head = (size_t)(end - nal) < SLICE_HEADER_BYTES ? (size_t)(end - nal) : SLICE_HEADER_BYTES;
	load(&b, nal, head);
	u(&b, 16);
	if(!u(&b, 1)) // first_slice_segment_in_pic_flag: more slices would each need the same cut
		return 0;
	ue(&b); // slice_pic_parameter_set_id
	unsigned slice_type = ue(&b);
	u(&b, hs->poc_bits);
	if(slice_type != 1 || u(&b, 1)) // P slices with their own reference picture set only
		return 0;
	size_t set_at = b.pos;
	unsigned negative = ue(&b), positive = ue(&b);
	if(b.bad || positive || negative > 16)
		return 0;
	unsigned delta[16], used_count = 0, last_used = 0;
	bool used[16];
	for(unsigned i = 0; i < negative; i++)
	{
		delta[i] = ue(&b);
		used[i] = u(&b, 1);
		if(used[i])
		{
			used_count++;
			last_used = i;
		}
	}
	size_t set_end = b.pos;
	// The rest of the header, to find where it ends.
	if(hs->sao)
		u(&b, 2);
	if(u(&b, 1)) // num_ref_idx_active_override_flag
		ue(&b);
	if(hs->cabac_init)
		u(&b, 1);
	ue(&b); // five_minus_max_num_merge_cand
	se(&b); // slice_qp_delta
	if(hs->chroma_offsets)
	{
		se(&b);
		se(&b);
	}
	if(hs->filter_across && (hs->sao || !hs->deblocking_off))
		u(&b, 1);
	size_t header_end = b.pos;
	// byte_alignment(): a one, then zeros to the byte boundary. If it is not here,
	// the header was not what this code expects: leave the frame alone.
	if(b.bad || !u(&b, 1))
		return 0;
	while(b.pos % 8)
		if(u(&b, 1))
			return 0;
	if(b.bad)
		return 0;
	size_t data_at = b.raw_end[b.pos / 8 - 1]; // slice data starts here in the NAL

	if(used_count && last_used >= keep)
		*missing = true; // it uses a picture beyond what was kept before
	unsigned kept = negative < keep ? negative : keep;
	if(used_count && last_used + 1 > kept)
		kept = last_used + 1;
	if(kept == negative)
		return 0;

	Bits w;
	memset(&w, 0, sizeof(w));
	memcpy(w.bit, b.bit, set_at);
	w.count = set_at;
	put_ue(&w, kept);
	put_ue(&w, 0);
	for(unsigned i = 0; i < kept; i++)
	{
		put_ue(&w, delta[i]);
		w.bit[w.count++] = used[i];
	}
	memcpy(w.bit + w.count, b.bit + set_end, header_end - set_end);
	w.count += header_end - set_end;
	w.bit[w.count++] = 1;
	while(w.count % 8)
		w.bit[w.count++] = 0;

	if(cap < 4 + SLICE_HEADER_BYTES + size)
		return 0;
	memcpy(out, "\0\0\0\1", 4);
	size_t n = 4 + store(&w, out + 4, SLICE_HEADER_BYTES);
	if(n == 4)
		return 0;
	// The header ends in a byte that holds the alignment one, so no escape
	// sequence spans the join with the slice data, which is copied as it is.
	memcpy(out + n, nal + data_at, (size_t)(end - nal) - data_at);
	return n + (size_t)(end - nal) - data_at;
}
