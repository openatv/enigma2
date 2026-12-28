/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright 2026 FARES3NZI. */
#ifndef __lib_gdi_smoothscale_h
#define __lib_gdi_smoothscale_h

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#pragma GCC push_options
#pragma GCC optimize("O2") /* also where the rest is made for size */

/*
 * Pictures in another size, filtered: every new pixel is the weighted mean of all the pixels it
 * covers (a triangle), so edges and small text stay smooth. Transparent pixels count by their
 * alpha. Only the wanted part of the new picture is made.
 */
class eSmoothScaler
{
	static constexpr int SHIFT = 14;

	/* the pixels of one line that make up each new pixel, and their weights */
	struct Taps
	{
		int stride, low, high;
		std::vector<int> first;
		std::vector<uint16_t> weight;

		Taps(int in, int out, int from, int count) : low(in), high(0), first(count)
		{
			const double scale = (double)in / out, support = std::max(scale, 1.0);
			stride = (int)std::ceil(support) * 2 + 1;
			weight.assign((size_t)count * stride, 0);
			for (int i = 0; i < count; ++i)
			{
				const double centre = (from + i + 0.5) * scale;
				const int lo = std::max(0, (int)std::floor(centre - support)), hi = std::min(in, lo + stride);
				uint16_t *w = &weight[(size_t)i * stride];
				double sum = 0;
				for (int x = lo; x < hi; ++x)
					sum += std::max(0.0, 1.0 - std::fabs(x + 0.5 - centre) / support);
				int left = 1 << SHIFT, best = 0;
				for (int x = lo; x < hi; ++x)
				{
					const double part = std::max(0.0, 1.0 - std::fabs(x + 0.5 - centre) / support) / sum;
					w[x - lo] = (uint16_t)(part * (1 << SHIFT));
					left -= w[x - lo];
					if (w[x - lo] > w[best])
						best = x - lo;
				}
				w[best] += left; /* the weights add up to one: plain areas keep their colour */
				/* the window stays inside the line */
				first[i] = std::min(lo, std::max(0, in - stride));
				if (first[i] != lo)
				{
					std::move_backward(w, w + stride - (lo - first[i]), w + stride);
					std::fill(w, w + (lo - first[i]), 0);
				}
				low = std::min(low, first[i]);
				high = std::max(high, std::min(in, first[i] + stride));
			}
			if (stride > in)
				narrow(in, count);
		}

		void narrow(int in, int count)
		{
			for (int i = 0; i < count; ++i)
				std::copy(&weight[(size_t)i * stride], &weight[(size_t)i * stride] + in, &weight[(size_t)i * in]);
			stride = in;
		}
	};

	static inline void mix(uint16_t *out, const uint16_t *in, size_t step, const uint16_t *weight, int count)
	{
#ifdef __ARM_NEON
		uint32x4_t sum = vdupq_n_u32(1 << (SHIFT - 1));
		for (int i = 0; i < count; ++i, in += step)
			sum = vmlal_n_u16(sum, vld1_u16(in), weight[i]);
		vst1_u16(out, vshrn_n_u32(sum, SHIFT));
#else
		uint32_t sum[4] = {1 << (SHIFT - 1), 1 << (SHIFT - 1), 1 << (SHIFT - 1), 1 << (SHIFT - 1)};
		for (int i = 0; i < count; ++i, in += step)
			for (int c = 0; c < 4; ++c)
				sum[c] += (uint32_t)in[c] * weight[i];
		for (int c = 0; c < 4; ++c)
			out[c] = sum[c] >> SHIFT;
#endif
	}

	static inline uint32_t by255(uint32_t v)
	{
		v += 128;
		return (v + (v >> 8)) >> 8;
	}

public:
	/* how much work it is: weighted pixels */
	static double cost(int in_width, int in_height, int out_width, int out_height, int width, int height)
	{
		const double x = std::max(1.0, (double)in_width / out_width), y = std::max(1.0, (double)in_height / out_height);
		return (height * (double)in_height / out_height + 2 * y) * width * 2 * x + (double)height * width * 2 * y;
	}

	/*
	 * The part left, top, width x height of the picture in the size out_width x out_height.
	 * row(y, line) writes a line of the picture as ARGB; blend: colours count by their alpha.
	 */
	template <typename Row>
	static void scale(int in_width, int in_height, Row row, bool blend, int out_width, int out_height,
		int left, int top, int width, int height, uint32_t *out, size_t out_stride)
	{
		const Taps tx(in_width, out_width, left, width), ty(in_height, out_height, top, height);
		const size_t line = (size_t)width * 4;
		std::vector<uint32_t> source(in_width);
		std::vector<uint16_t> wide((size_t)in_width * 4), lines(line * (ty.high - ty.low)), result(line);

		for (int y = ty.low; y < ty.high; ++y)
		{
			row(y, source.data());
			const uint32_t *s = source.data() + tx.low;
			uint16_t *w = &wide[(size_t)tx.low * 4];
			for (int x = tx.low; x < tx.high; ++x, w += 4)
			{
				const uint32_t p = *s++, a = blend ? p >> 24 : 255;
				w[0] = (p & 0xFF) * a;
				w[1] = ((p >> 8) & 0xFF) * a;
				w[2] = ((p >> 16) & 0xFF) * a;
				w[3] = (p >> 24) * 255;
			}
			uint16_t *o = &lines[line * (y - ty.low)];
			for (int x = 0; x < width; ++x, o += 4)
				mix(o, &wide[(size_t)tx.first[x] * 4], 4, &tx.weight[(size_t)x * tx.stride], tx.stride);
		}
		for (int y = 0; y < height; ++y)
		{
			const uint16_t *l = &lines[line * (ty.first[y] - ty.low)], *weight = &ty.weight[(size_t)y * ty.stride];
			uint16_t *r = result.data();
			for (int x = 0; x < width; ++x, l += 4, r += 4)
				mix(r, l, line, weight, ty.stride);
			r = result.data();
			for (int x = 0; x < width; ++x, r += 4)
			{
				const uint32_t a = r[3];
				if (!blend || a == 255 * 255)
					out[x] = by255(a) << 24 | by255(r[2]) << 16 | by255(r[1]) << 8 | by255(r[0]);
				else if (a < 128)
					out[x] = 0;
				else
				{
					const uint32_t half = a / 2;
					out[x] = by255(a) << 24 | std::min(255u, (r[2] * 255u + half) / a) << 16 |
						std::min(255u, (r[1] * 255u + half) / a) << 8 | std::min(255u, (r[0] * 255u + half) / a);
				}
			}
			out = (uint32_t *)((uint8_t *)out + out_stride);
		}
	}
};

#pragma GCC pop_options

#endif
