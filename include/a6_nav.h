/* Copyright (C) 2026 Retrom Contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#ifndef AI5_SDL2_A6_NAV_H
#define AI5_SDL2_A6_NAV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nulib/little_endian.h"

#define A6_NAV_RECORD_SIZE 10
#define A6_NAV_MAX_ENTRIES 256

struct a6_nav_entry {
	uint16_t id;
	int16_t x0;
	int16_t y0;
	int16_t x1;
	int16_t y1;
};

/*
 * Universal directional hotspot lookup over an AI5WIN A6 segment table.
 *
 * Groups multi-rectangle segments by ID into bounding boxes (preserving
 * first-seen order), identifies the segment containing (cur_x, cur_y), and
 * finds the nearest neighbor in direction dir (0=UP, 1=DOWN, 2=LEFT, 3=RIGHT)
 * within the engine's +/-16px search corridor.
 */
static inline bool a6_nav_find_neighbor(const uint8_t *a6_data, size_t a6_max_bytes,
		unsigned dir, int cur_x, int cur_y,
		uint16_t *out_id, uint16_t *out_x, uint16_t *out_y)
{
	struct a6_nav_entry bbox[A6_NAV_MAX_ENTRIES];
	unsigned nr_bbox = 0;
	uint16_t cur_id = 0xffff;

	if (!a6_data || a6_max_bytes < A6_NAV_RECORD_SIZE) {
		*out_id = 0xffff;
		return false;
	}

	for (size_t off = 0; off + A6_NAV_RECORD_SIZE <= a6_max_bytes; off += A6_NAV_RECORD_SIZE) {
		uint16_t id = le_get16(a6_data, off);
		if (id == 0xffff)
			break;
		int16_t x0 = (int16_t)le_get16(a6_data, off + 2);
		int16_t y0 = (int16_t)le_get16(a6_data, off + 4);
		int16_t x1 = (int16_t)le_get16(a6_data, off + 6);
		int16_t y1 = (int16_t)le_get16(a6_data, off + 8);

		if (cur_id == 0xffff && x0 <= cur_x && x1 >= cur_x && y0 <= cur_y && y1 >= cur_y)
			cur_id = id;

		unsigned found = nr_bbox;
		for (unsigned i = 0; i < nr_bbox; i++) {
			if (bbox[i].id == id) {
				found = i;
				break;
			}
		}
		if (found < nr_bbox) {
			if (x0 < bbox[found].x0) bbox[found].x0 = x0;
			if (y0 < bbox[found].y0) bbox[found].y0 = y0;
			if (x1 > bbox[found].x1) bbox[found].x1 = x1;
			if (y1 > bbox[found].y1) bbox[found].y1 = y1;
		} else if (nr_bbox < A6_NAV_MAX_ENTRIES) {
			bbox[nr_bbox++] = (struct a6_nav_entry) {
				.id = id, .x0 = x0, .y0 = y0, .x1 = x1, .y1 = y1
			};
		}
	}

	struct a6_nav_entry cur = {
		.id = cur_id,
		.x0 = (int16_t)cur_x,
		.y0 = (int16_t)cur_y,
		.x1 = (int16_t)cur_x,
		.y1 = (int16_t)cur_y,
	};
	if (cur_id != 0xffff) {
		for (unsigned i = 0; i < nr_bbox; i++) {
			if (bbox[i].id == cur_id) {
				cur = bbox[i];
				break;
			}
		}
	}

	uint16_t best_id = 0xffff;
	unsigned best_idx = 0;
	int best_dist = 0xffff;
	int16_t target_x = (int16_t)cur_x;
	int16_t target_y = (int16_t)cur_y;

	for (unsigned i = 0; i < nr_bbox; i++) {
		const struct a6_nav_entry *e = &bbox[i];
		if (e->id == cur.id)
			continue;

		int dist = 0;
		switch (dir) {
		case 0: { // UP
			int16_t x_lo = (cur_x - 16 > 16) ? (int16_t)(cur_x - 16) : 16;
			uint16_t x_hi_u = (uint16_t)(x_lo + 32);
			int16_t x_hi = (x_hi_u < 624) ? (int16_t)x_hi_u : 624;
			if (e->y0 >= cur.y0 || e->y1 >= cur.y1)
				continue;
			if (!((e->x0 <= x_lo && e->x1 >= x_lo) || (e->x0 <= x_hi && e->x1 >= x_hi)))
				continue;
			dist = (int)cur.y0 - (int)e->y0;
			break;
		}
		case 1: { // DOWN
			int16_t x_lo = (cur_x - 16 > 16) ? (int16_t)(cur_x - 16) : 16;
			uint16_t x_hi_u = (uint16_t)(x_lo + 32);
			int16_t x_hi = (x_hi_u < 624) ? (int16_t)x_hi_u : 624;
			if (e->y0 <= cur.y0 || e->y1 <= cur.y1)
				continue;
			if (!((e->x0 <= x_lo && e->x1 >= x_lo) || (e->x0 <= x_hi && e->x1 >= x_hi)))
				continue;
			dist = (int)e->y0 - (int)cur.y0;
			break;
		}
		case 2: { // LEFT
			int16_t y_lo = (cur_y - 16 > 16) ? (int16_t)(cur_y - 16) : 16;
			uint16_t y_hi_u = (uint16_t)(y_lo + 32);
			int16_t y_hi = (y_hi_u < 440) ? (int16_t)y_hi_u : 440;
			if (e->x0 >= cur.x0 || e->x1 >= cur.x1)
				continue;
			if (!((e->y0 <= y_lo && e->y1 >= y_lo) || (e->y0 <= y_hi && e->y1 >= y_hi)))
				continue;
			dist = (int)cur.x0 - (int)e->x0;
			break;
		}
		case 3: { // RIGHT
			int16_t y_lo = (cur_y - 16 > 16) ? (int16_t)(cur_y - 16) : 16;
			uint16_t y_hi_u = (uint16_t)(y_lo + 32);
			int16_t y_hi = (y_hi_u < 440) ? (int16_t)y_hi_u : 440;
			if (e->x0 <= cur.x0 || e->x1 <= cur.x1)
				continue;
			if (!((e->y0 <= y_lo && e->y1 >= y_lo) || (e->y0 <= y_hi && e->y1 >= y_hi)))
				continue;
			dist = (int)e->x0 - (int)cur.x0;
			break;
		}
		default:
			continue;
		}

		if (dist < best_dist) {
			best_dist = dist;
			best_id = e->id;
			best_idx = i;
			target_x = (int16_t)(e->x0 + ((int)e->x1 - (int)e->x0) / 2);
			target_y = (int16_t)(e->y0 + ((int)e->y1 - (int)e->y0) / 2);
		}
	}

	if (best_id == 0xffff) {
		*out_id = 0xffff;
		return false;
	}

	// Verify target center is not occluded by an earlier segment; adjust Y if needed.
	for (unsigned i = 0; i < nr_bbox; i++) {
		const struct a6_nav_entry *e = &bbox[i];
		if (e->x0 <= target_x && e->x1 >= target_x && e->y0 <= target_y && e->y1 >= target_y) {
			if (e->id == best_id)
				break;
			target_y = (int16_t)(bbox[best_idx].y0 + 8);
		}
	}

	*out_id = best_id;
	*out_x = (uint16_t)target_x;
	*out_y = (uint16_t)target_y;
	return true;
}

#endif // AI5_SDL2_A6_NAV_H
