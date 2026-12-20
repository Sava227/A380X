/* SPDX-License-Identifier: GPL-3.0-or-later
 * Weather radar on the ND (WX on the EFIS CP) from X-Plane 12's own weather: XPLMGetWeatherAtLocation at the aircraft
 * altitude over a raster of the ND map (the TERRAIN geometry, a380x_terrain.h, in WXR_CELL px cells), swept like a radar:
 * a few queries per frame within a time budget (the call is not meant for per-frame use), the finished sweep replacing
 * the shown image, which keeps the position and heading it was made for. Precipitation rate -> green / amber / red
 * (light / moderate / heavy), magenta where it is wet and the turbulence ratio is high. Drawn by
 * xp-kit-nd/wx-layer.js under the map symbols. Not an A380 weather radar model (no beam, tilt, gain, attenuation or
 * predictive windshear): X-Plane's weather where the radar looks. docs/ND_TERRAIN.md "Weather radar".
 * Unity-build include of a380x_xpkit_adapter.inc (after a380x_xpkit_terrain.inc).
 */
#ifndef A380X_WXR_INC
#define A380X_WXR_INC
#include "XPLMWeather.h"
#include "a380x_elec_power.h"

#define WXR_CELL 24
#define WXR_COLS_MAX (768 / WXR_CELL + 1)
#define WXR_ROWS_MAX (640 / WXR_CELL + 1)
#define WXR_BUDGET_S 0.00025
#define WXR_MAX_QUERIES 16

typedef struct {
    int on, rev, mode, cols, rows, x0, y0, next;
    float range;
    double lat, lon, heading, alt_m;
    TerrGeometry geo;
    unsigned char shown[WXR_ROWS_MAX][WXR_COLS_MAX], sweep[WXR_ROWS_MAX][WXR_COLS_MAX];
    int has_image;
} WxrSide;
/* debt: query time spent beyond the per-frame budget (token bucket: a slow query delays the next ones, so the
 * average cost stays within WXR_BUDGET_S per frame however long one call takes) */
static struct { WxrSide side[2]; float query_us; int queries, available; double debt; } wxr;

/* 0 none, 1 green, 2 amber, 3 red, 4 magenta */
static int wxr_classify(const XPLMWeatherInfo_t *w, double alt_m)
{
    float p = w->precip_rate_alt, t = w->turbulence_alt;
    int level = !(p >= 0.08f) ? 0 : p < 0.33f ? 1 : p < 0.66f ? 2 : 3;
    for (int k = 0; k < XPLM_NUM_CLOUD_LAYERS && level; ++k) {
        const XPLMWeatherInfoClouds_t *c = &w->cloud_layers[k];
        if (c->cloud_type >= 2.5f && c->coverage >= 0.5f && alt_m >= c->alt_base - 300.0 && alt_m <= c->alt_top) {
            if (level < 3) ++level;   /* inside a cumulonimbus: one step stronger */
            break;
        }
    }
    if (level >= 2 && t >= 0.5f) return 4;
    return level;
}

static int wxr_side_wanted(int s)
{
    const EfisSide *e = &efis[s];
    const uint32_t main_ac = A380X_ELN_BIT(A380X_ELN_AC1) | A380X_ELN_BIT(A380X_ELN_AC2) | A380X_ELN_BIT(A380X_ELN_AC3) | A380X_ELN_BIT(A380X_ELN_AC4);
    return a380x_power_any(main_ac, 1) && e->wx_requested && !e->terr && e->powered && e->mode >= 0 && e->mode <= 3 && e->range_index != 0
        && nd_data.position_valid && isfinite(nd_data.true_heading) && isfinite(nd_data.altitude_ft);
}

static void wxr_start_sweep(WxrSide *w, int s)
{
    terr_geometry(efis[s].mode, efis[s].range_nm, &w->geo);
    w->mode = efis[s].mode; w->range = efis[s].range_nm;
    w->x0 = w->geo.x0; w->y0 = w->geo.y0;
    w->cols = (w->geo.cols * TERR_CELL_PX + WXR_CELL - 1) / WXR_CELL;
    w->rows = (w->geo.rows * TERR_CELL_PX + WXR_CELL - 1) / WXR_CELL;
    if (w->cols > WXR_COLS_MAX) w->cols = WXR_COLS_MAX;
    if (w->rows > WXR_ROWS_MAX) w->rows = WXR_ROWS_MAX;
    w->lat = nd_data.lat; w->lon = nd_data.lon; w->heading = nd_data.true_heading; w->alt_m = nd_data.altitude_ft * 0.3048;
    w->next = 0;
    memset(w->sweep, 0, sizeof(w->sweep));
}

static void wxr_update(void)
{
    double start = xpkit_now();
    int queries = 0;
    wxr.available = 1;
    wxr.debt = wxr.debt > WXR_BUDGET_S ? wxr.debt - WXR_BUDGET_S : 0.0;
    for (int s = 0; s < 2; ++s) {
        WxrSide *w = &wxr.side[s];
        if (!wxr_side_wanted(s)) { if (w->on) { w->on = 0; w->has_image = 0; ++w->rev; } continue; }
        if (!w->on || w->mode != efis[s].mode || w->range != efis[s].range_nm) {
            w->on = 1; w->has_image = 0; ++w->rev;
            wxr_start_sweep(w, s);
        }
        while (w->next < w->rows * w->cols && queries < WXR_MAX_QUERIES && wxr.debt <= 0.0 && xpkit_now() - start < WXR_BUDGET_S) {
            int row = w->next / w->cols, col = w->next % w->cols;
            float x = (float)(w->x0 + col * WXR_CELL) + 0.5f * WXR_CELL, y = (float)(w->y0 + row * WXR_CELL) + 0.5f * WXR_CELL;
            ++w->next;
            if (!terr_in_clip(w->geo.arc, x, y)) continue;
            {
                double lat, lon, before = xpkit_now();
                XPLMWeatherInfo_t info;
                memset(&info, 0, sizeof(info));
                info.structSize = (int)sizeof(info);
                terr_screen_latlon(&w->geo, w->lat, w->lon, w->heading, x, y, &lat, &lon);
                XPLMGetWeatherAtLocation(lat, lon, w->alt_m, &info);
                w->sweep[row][col] = (unsigned char)wxr_classify(&info, w->alt_m);
                ++queries; ++wxr.queries;
                { double spent = xpkit_now() - before; if (spent > WXR_BUDGET_S) wxr.debt += spent - WXR_BUDGET_S; }
                wxr.query_us = wxr.query_us > 0.0f ? wxr.query_us * 0.95f + (float)((xpkit_now() - before) * 1e6) * 0.05f
                                                   : (float)((xpkit_now() - before) * 1e6);
            }
        }
        if (w->next >= w->rows * w->cols) {   /* sweep done: show it, start the next from the present position */
            memcpy(w->shown, w->sweep, sizeof(w->shown));
            w->has_image = 1; ++w->rev;
            {
                int cols = w->cols, rows = w->rows, x0 = w->x0, y0 = w->y0;
                wxr_start_sweep(w, s);
                w->cols = cols; w->rows = rows; w->x0 = x0; w->y0 = y0;
            }
        }
    }
}

/* "wx":[{"on":1,"rev":n,"mode":m,"x0":..,"y0":..,"cols":..,"rows":..,"cell":24,"cells":"a12b3..."}, ...] */
static void xpkit_wx_json(XpKitJson *j)
{
    xpkit_append(j, "[");
    for (int s = 0; s < 2; ++s) {
        const WxrSide *w = &wxr.side[s];
        if (!w->on || !w->has_image) { xpkit_append(j, "%s{\"on\":%d,\"rev\":%d}", s ? "," : "", w->on, w->rev); continue; }
        xpkit_append(j, "%s{\"on\":1,\"rev\":%d,\"mode\":%d,\"x0\":%d,\"y0\":%d,\"cols\":%d,\"rows\":%d,\"cell\":%d,\"cells\":\"",
                     s ? "," : "", w->rev, w->mode, w->x0, w->y0, w->cols, w->rows, WXR_CELL);
        {
            int run = 0, last = -1;
            for (int k = 0; k <= w->rows * w->cols; ++k) {
                int c = k < w->rows * w->cols ? w->shown[k / w->cols][k % w->cols] : -2;
                if (c == last) { ++run; continue; }
                if (last >= 0) { if (run > 1) xpkit_append(j, "%c%d", 'a' + last, run); else xpkit_append(j, "%c", 'a' + last); }
                last = c; run = 1;
            }
        }
        xpkit_append(j, "\"}");
    }
    xpkit_append(j, "]");
}
#endif
