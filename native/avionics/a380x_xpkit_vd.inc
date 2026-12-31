/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Terrain on the vertical display of the web NDs (xp-kit-nd/vd-layer.js, docs/ND_TERRAIN.md "Vertical display"): per ND
 * the terrain out to the VD range (FlyByWire VerticalDisplay.tsx vdRange: ARC 10..160 NM = the ND range, ROSE half of it)
 * in XPKIT_VD_COLUMNS columns, each the highest of three points across a corridor of +-range/80 (0.25..1 NM). It lies
 * along the flight plan while NAV or LOC flies it, else straight along the track (FlyByWire EfisTawsBridge.ts). The
 * simulator's terrain is probed directly, a few columns per publication, so a new profile comes about three times a
 * second, and the page gets complete ones only. Nothing is known where the scenery is not loaded.
 */
enum { XPKIT_VD_COLUMNS = 96, XPKIT_VD_STEP = 4, XPKIT_VD_POINTS = 32 };
typedef struct {
    float range;                                            /* of the running sweep, 0 = none */
    int column,points;
    double lat[XPKIT_VD_POINTS],lon[XPKIT_VD_POINTS],dist[XPKIT_VD_POINTS];   /* its path, from the aircraft on */
    int kind[XPKIT_VD_COLUMNS];float elev[XPKIT_VD_COLUMNS];
    float shown_range;                                      /* of the last complete one, 0 = none */
    char shown[XPKIT_VD_COLUMNS*8+1];                       /* feet, "w" sea, "n" no data */
} XpKitVd;
static XpKitVd xpkit_vd[2];

static float xpkit_vd_range(int side) {
    const EfisSide *e=&efis[side];
    if(e->zoom||(e->mode!=2&&e->mode!=3))return 0.0f;       /* only ROSE NAV and ARC have the VD */
    return e->mode==3?fminf(160.0f,fmaxf(10.0f,e->range_nm)):fminf(160.0f,fmaxf(5.0f,0.5f*e->range_nm));
}
static void xpkit_vd_begin(XpKitVd *v,float range,double track) {
    const A380XFplnPlan *plan=fmsa_fpln&&xpkit_nd_nav_flown()?a380x_fpln_plan(fmsa_fpln,A380X_PLAN_ACTIVE):NULL;
    int n=1;
    v->range=range;v->column=0;
    v->lat[0]=nd_data.lat;v->lon[0]=nd_data.lon;v->dist[0]=0.0;
    for(int k=plan?plan->active_leg_index:0;plan&&k>=0&&k<plan->pri.count&&n<XPKIT_VD_POINTS-1&&v->dist[n-1]<range;++k) {
        const A380XFplnLeg *leg=&plan->pri.el[k];
        double d;
        if((leg->flags&A380X_LEGF_DISCONTINUITY)||!isfinite(leg->term_lat)||!isfinite(leg->term_lon))break;
        if(k>=plan->pri.first_missed_appr_index&&plan->active_leg_index<plan->pri.first_missed_appr_index)break;
        d=a380x_geo_distance_nm(v->lat[n-1],v->lon[n-1],leg->term_lat,leg->term_lon);
        if(d<0.1)continue;
        v->lat[n]=leg->term_lat;v->lon[n]=leg->term_lon;v->dist[n]=v->dist[n-1]+d;++n;
        track=a380x_geo_bearing_deg(v->lat[n-2],v->lon[n-2],v->lat[n-1],v->lon[n-1]);
    }
    terr_destination(v->lat[n-1],v->lon[n-1],track,range,&v->lat[n],&v->lon[n]);   /* straight on behind the plan */
    v->dist[n]=v->dist[n-1]+range;v->points=n+1;
}
static void xpkit_vd_column(XpKitVd *v) {
    const double d=v->range*(v->column+0.5)/XPKIT_VD_COLUMNS,corridor=fmin(1.0,fmax(0.25,v->range/80.0));
    double course,clat,clon,lat,lon;
    float ft,highest=-1e9f;
    int i=1,hits=0,wet_hits=0,wet;
    while(i<v->points-1&&v->dist[i]<d)++i;
    course=a380x_geo_bearing_deg(v->lat[i-1],v->lon[i-1],v->lat[i],v->lon[i]);
    terr_destination(v->lat[i-1],v->lon[i-1],course,d-v->dist[i-1],&clat,&clon);
    for(int o=-1;o<=1;++o) {
        terr_destination(clat,clon,course+90.0,corridor*o,&lat,&lon);
        if(terrain_probe(NULL,lat,lon,&ft,&wet)){++hits;wet_hits+=wet;highest=fmaxf(highest,ft);}
    }
    v->kind[v->column]=terr_probe_kind(hits,wet_hits,highest);v->elev[v->column]=highest;
}
static void xpkit_vd_json(XpKitJson *j) {
    /* the ground track once moving (20 m/s, about 40 kt), else the heading */
    const double way=terrain.groundspeed&&XPLMGetDataf(terrain.groundspeed)>20.0f?a380x_track_here(0):NAN, track=isfinite(way)?way:nd_data.true_heading;
    const int available=terrain_taws_available()&&nd_data.position_valid&&isfinite(track);
    xpkit_append(j,"[");
    for(int s=0;s<2;++s) {
        XpKitVd *v=&xpkit_vd[s];
        const float range=available?xpkit_vd_range(s):0.0f;
        if(!(range>0.0f)){v->range=v->shown_range=0.0f;xpkit_append(j,"%s{\"on\":0}",s?",":"");continue;}
        if(v->range!=range)xpkit_vd_begin(v,range,track);
        for(int k=0;k<XPKIT_VD_STEP;++k) {
            xpkit_vd_column(v);
            if(++v->column<XPKIT_VD_COLUMNS)continue;
            for(int c=0,n=0;c<XPKIT_VD_COLUMNS;++c)
                n+=v->kind[c]==TERR_NODE_LAND?snprintf(v->shown+n,sizeof(v->shown)-(size_t)n,"%s%d",c?",":"",(int)lrintf(v->elev[c])):
                    snprintf(v->shown+n,sizeof(v->shown)-(size_t)n,"%s%c",c?",":"",v->kind[c]==TERR_NODE_WATER?'w':'n');
            v->shown_range=range;
            xpkit_vd_begin(v,range,track);
        }
        if(v->shown_range==range)xpkit_append(j,"%s{\"on\":1,\"range\":%.6g,\"elev\":\"%s\"}",s?",":"",range,v->shown);
        else xpkit_append(j,"%s{\"on\":0}",s?",":"");     /* a new range: until its first sweep is complete */
    }
    xpkit_append(j,"]");
}
