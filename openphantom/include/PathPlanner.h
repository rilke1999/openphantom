// SPDX-License-Identifier: MIT
// ============================================================================
//  PathPlanner.h — carry a piece between its neighbours without touching them
// ----------------------------------------------------------------------------
//  Works on a grid of half squares, so a piece can travel along the lines
//  between squares (how a knight leaves its starting square). A route never
//  comes closer than half a square to the centre of an occupied square, and
//  takes open squares where that is not much longer.
//
//  Only straight and 45-degree legs are used. On a CoreXY machine one motor
//  stands still or both run at the same rate on those, so two independent
//  acceleration ramps still give a straight line.
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
// ============================================================================
#pragma once
#include "Magnets.h"
#include <math.h>
#include <stdint.h>

namespace path {

constexpr int N = 10;                 // squares per side, outer lane included
constexpr int G = 2 * N - 1;          // half-square nodes per side: 0..18
constexpr int MAX_POINTS = 48;

struct Point { float x, y; };         // in squares

// Distance in half squares from (px,py) to the segment (x,y)-(x+dx,y+dy).
inline float segmentDistance(int x, int y, int dx, int dy, int px, int py) {
    float t = (float)((px - x) * dx + (py - y) * dy) / (float)(dx * dx + dy * dy);
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    const float ex = x + t * dx - px, ey = y + t * dy - py;
    return sqrtf(ex * ex + ey * ey);
}

// occ[rank][file]. The start square may be marked occupied (it is the piece
// being moved); the destination must be free. Writes the corner points after
// the start, ending with the destination, and returns how many, or 0 if there
// is no way through.
// Not reentrant: the work area is static to keep it off the task stack.
inline int plan(const bool occ[N][N], int ff, int fr, int tf, int tr, Point* out, int max) {
    static uint16_t cost[G * G]; static int16_t from[G * G]; static bool done[G * G];
    auto in = [](int v) { return v >= 0 && v < N; };
    if (!in(ff) || !in(fr) || !in(tf) || !in(tr) || occ[tr][tf] || (ff == tf && fr == tr)) return 0;
    for (int i = 0; i < G * G; i++) { cost[i] = 0xFFFF; from[i] = -1; done[i] = false; }
    const int start = 2 * fr * G + 2 * ff, goal = 2 * tr * G + 2 * tf;
    cost[start] = 0;
    for (;;) {
        int u = -1;
        for (int i = 0; i < G * G; i++) if (!done[i] && cost[i] != 0xFFFF && (u < 0 || cost[i] < cost[u])) u = i;
        if (u < 0) return 0;
        if (u == goal) break;
        done[u] = true;
        const int x = u % G, y = u / G;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
            const int nx = x + dx, ny = y + dy;
            if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= G || ny >= G || !magnets::carries(x / 2.0f, y / 2.0f, nx / 2.0f, ny / 2.0f)) continue;
            float near = 9;
            for (int r = y / 2 - 1; r <= y / 2 + 2; r++) for (int f = x / 2 - 1; f <= x / 2 + 2; f++) {
                if (!in(r) || !in(f) || !occ[r][f] || (r == fr && f == ff)) continue;
                const float d = segmentDistance(x, y, dx, dy, 2 * f, 2 * r);
                if (d < near) near = d;
            }
            if (near < 0.99f) continue;                       // would hit a piece
            int c = (dx && dy) ? 141 : 100;
            if (near < 1.3f) c += c / 2;                      // a squeeze: avoid if cheap
            if (from[u] >= 0 && (x - from[u] % G != dx || y - from[u] / G != dy)) c += 10;  // a corner
            const int v = ny * G + nx;
            if (cost[u] + c < cost[v]) { cost[v] = (uint16_t)(cost[u] + c); from[v] = (int16_t)u; }
        }
    }
    // Walk back, keep only the corners, then turn the list round.
    int n = 0, v = goal, pdx = 9, pdy = 9;
    while (v != start) {
        const int u = from[v], dx = v % G - u % G, dy = v / G - u / G;
        if (dx != pdx || dy != pdy) {
            if (n == max) return 0;
            out[n++] = { (v % G) / 2.0f, (v / G) / 2.0f };
        }
        pdx = dx; pdy = dy; v = u;
    }
    for (int i = 0; i < n / 2; i++) { const Point t = out[i]; out[i] = out[n - 1 - i]; out[n - 1 - i] = t; }
    return n;
}

// The free outer-lane square with the shortest way from (ff,fr), for a captured
// piece. False if the lane is full or cut off.
inline bool nearestLane(const bool occ[N][N], int ff, int fr, int& lf, int& lr) {
    Point p[MAX_POINTS]; float best = 1e9f;
    for (int r = 0; r < N; r++) for (int f = 0; f < N; f++) {
        if ((r != 0 && r != N - 1 && f != 0 && f != N - 1) || occ[r][f]) continue;
        // Straight-line distance is a lower bound: skip hopeless candidates.
        if (hypotf((float)(f - ff), (float)(r - fr)) >= best) continue;
        const int n = plan(occ, ff, fr, f, r, p, MAX_POINTS);
        if (!n) continue;
        float len = 0, x = (float)ff, y = (float)fr;
        for (int i = 0; i < n; i++) { len += hypotf(p[i].x - x, p[i].y - y); x = p[i].x; y = p[i].y; }
        if (len < best) { best = len; lf = f; lr = r; }
    }
    return best < 1e9f;
}

} // namespace path
