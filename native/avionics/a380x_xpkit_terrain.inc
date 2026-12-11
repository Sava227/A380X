/* SPDX-License-Identifier: GPL-3.0-or-later */
/* TERRAIN on ND for the web NDs (xp-kit-nd/terrain-layer.js, docs/ND_TERRAIN.md): per ND the displayed
 * raster as a run-length string (re-encoded only when its revision changes), its geometry and the FBW
 * TERR box values; the TAWS state the FBW ND shows (TERR INOP, NO TERR AND WX DATA) and the EFIS CP
 * overlay (0 none, 1 WX, 2 TERR). A raster that would not fit the state leaves "cells" empty
 * ("overflow":1) rather than fail the whole publication. */
static void xpkit_terrain_json(XpKitJson *j) {
    static char cells[2][TERR_ROWS_MAX*TERR_COLS_MAX*4+1];
    static int encoded_rev[2]={-1,-1},encoded_len[2];
    xpkit_append(j,"{\"sys\":%d,\"terrOff\":%d,\"failed\":%d,\"overlay\":[%d,%d],\"nd\":[",
        terrain.taws_sys,terrain.terr_off,terrain.failed,efis[0].terr?2:efis[0].wx_requested?1:0,efis[1].terr?2:efis[1].wx_requested?1:0);
    for(int s=0;s<2;++s) {
        const TerrDisplay *d=&nd_data.terrain[s];
        if(!d->on){xpkit_append(j,"%s{\"on\":0,\"rev\":%d}",s?",":"",d->rev);continue;}
        if(encoded_rev[s]!=d->rev){encoded_len[s]=terr_rle_encode(d,cells[s],sizeof(cells[s]));encoded_rev[s]=d->rev;}
        int fits=encoded_len[s]>=0 && sizeof(j->data)-j->size>(size_t)encoded_len[s]+8192;
        xpkit_append(j,"%s{\"on\":1,\"rev\":%d,\"mode\":%d,\"range\":%.10g,\"x0\":%d,\"y0\":%d,\"cols\":%d,\"rows\":%d,"
            "\"min\":%d,\"minMode\":%d,\"max\":%d,\"maxMode\":%d,\"peaks\":%d,\"overflow\":%d,\"cells\":\"%s\"}",
            s?",":"",d->rev,d->geo.mode,d->geo.range_nm,d->geo.x0,d->geo.y0,d->geo.cols,d->geo.rows,
            d->shown.min_elev,d->shown.min_mode,d->shown.max_elev,d->shown.max_mode,d->shown.peaks,!fits,fits?cells[s]:"");
    }
    xpkit_append(j,"]}");
}

/* Vertical display terrain (xp-kit-nd/vd-layer.js): per ND the terrain profile ahead along the ground track out to the
 * VD range (FBW VerticalDisplay vdRange: ARC 10..160 NM = the ND range, ROSE half of it), VD_SAMPLES points, each
 * the highest probed elevation across a corridor of +-VD_CORRIDOR (feet, "w" sea, "n" no data). Sampled on that
 * ND's TERRAIN elevation level when TERR is shown there, else on the TAWS level (0.16 NM nodes, about 15 NM).
 * Shown only while TAWS terrain is available; "alt" is the aircraft altitude the layer colours the profile by. */
#define XPKIT_VD_SAMPLES 96
static inline float xpkit_vd_range(int side) {
    float range=efis[side].range_nm, vd=efis[side].mode==3?range:range*0.5f;
    return vd<(efis[side].mode==3?10.0f:5.0f)?(efis[side].mode==3?10.0f:5.0f):vd>160.0f?160.0f:vd;
}
static inline void xpkit_vd_json(XpKitJson *j) {
    /* the ground track once moving (20 m/s, about 40 kt), else the heading */
    double track=terrain.hpath&&terrain.groundspeed&&XPLMGetDataf(terrain.groundspeed)>20.0f?XPLMGetDataf(terrain.hpath):nd_data.true_heading;
    int taws=terrain_taws_available();
    xpkit_append(j,"[");
    for(int s=0;s<2;++s) {
        const TerrLevel *L=terrain.side_level[s]?terrain.side_level[s]:terrain.taws_level;
        float range=xpkit_vd_range(s), corridor=range/80.0f<0.25f?0.25f:range/80.0f>1.0f?1.0f:range/80.0f;
        if(!taws||!L||!nd_data.position_valid||!isfinite(track)||!isfinite(nd_data.altitude_ft)){xpkit_append(j,"%s{\"on\":0}",s?",":"");continue;}
        xpkit_append(j,"%s{\"on\":1,\"range\":%.6g,\"alt\":%.0f,\"elev\":\"",s?",":"",range,nd_data.altitude_ft);
        for(int k=0;k<XPKIT_VD_SAMPLES;++k) {
            double d=range*k/(XPKIT_VD_SAMPLES-1),lat,lon,clat,clon;
            int land=0,water=0;float best=-1e9f;
            terr_destination(nd_data.lat,nd_data.lon,track,d,&clat,&clon);
            for(int o=-1;o<=1;++o) {
                float e;int kind;
                terr_destination(clat,clon,track+90.0,corridor*o,&lat,&lon);
                kind=terr_level_sample(L,lat,lon,&e);
                if(kind==TERR_NODE_LAND){land=1;if(e>best)best=e;}
                else if(kind==TERR_NODE_WATER)water=1;
            }
            if(land)xpkit_append(j,"%s%d",k?",":"",(int)lrintf(best));
            else xpkit_append(j,"%s%s",k?",":"",water?"w":"n");
        }
        xpkit_append(j,"\"}");
    }
    xpkit_append(j,"]");
}

/* TAWS / GPWS alerts for the FBW PFD (TawsPublisher: L:A32NX_EGPWS_ALERT_#index#_DISCRETE_WORD_1; the
 * A380 warning group reads index 1, both are published): bit 12 PULL UP (red) for the TAWS warning or
 * GPWS modes 1/2, bit 13 TERRAIN (amber) for the TAWS caution. Word 2 stays 0: its bit 15 is the
 * windshear display. Words carry the integer value, as the FG words do (bridge.js rawWord). */
static void xpkit_taws_words(XpKitJson *j) {
    const int pull_up=nd_data.taws_warning||nd_data.gpws_pull_up;
    const unsigned w1=(pull_up?1u<<11:0u)|(nd_data.taws_caution&&!pull_up?1u<<12:0u);
    for(int unit=1;unit<=2;++unit)
        xpkit_append(j,"\"L:A32NX_EGPWS_ALERT_%d_DISCRETE_WORD_1\":[%u,true],\"L:A32NX_EGPWS_ALERT_%d_DISCRETE_WORD_2\":[0,true],",
                     unit,w1,unit);
}
