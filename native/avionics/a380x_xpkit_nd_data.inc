/* SPDX-License-Identifier: GPL-3.0-or-later
 * Live map boundary: native aircraft flight plan, raw navigation database and
 * actual sensor/EFIS state. Never imports X-Plane's stock FMS route/map.
 */
#include "a380x_magvar.h"
static void xpkit_string(XpKitJson *j,const char *text) {
    const unsigned char *c=(const unsigned char *)text;
    while(*c && *c!='"' && *c!='\\' && *c>=32) ++c;
    /* Nothing to escape (the usual ident): one append. The state is now published at up to 75 Hz. */
    if(!*c) { xpkit_append(j,"\"%s\"",text); return; }
    xpkit_append(j,"\"");
    for(const unsigned char *p=(const unsigned char *)text;*p;++p) {
        if(*p=='"'||*p=='\\')xpkit_append(j,"\\%c",*p);
        else if(*p<32)xpkit_append(j,"\\u%04x",*p);
        else xpkit_append(j,"%c",*p);
    }
    xpkit_append(j,"\"");
}
static void xpkit_scalar(XpKitJson *j,double value) {
    if(isfinite(value))xpkit_append(j,"%.10g",value);else xpkit_append(j,"null");
}
/* ---- ND option symbols: WPT / VOR.D / NDB (one of them) and ARPT ----
 * The nearest facilities of the FMS navigation database around the displayed map, 200 waypoints or 100 others as
 * FlyByWire's EfisSymbols.ts. The search runs over several frames (a380x_nav_scan_step, about 0.1 ms each) and the
 * previous list stays until it is complete, so nothing flickers. The text is kept: the state goes out 75 times a second. */
enum { XPKIT_ND_SCAN_POINTS = 40000, XPKIT_ND_OPT_TEXT = 12000 };
#define XPKIT_ND_MIN_RWY_FT 4921.0f   /* 1500 m, the suitable runway of EfisSymbols.ts */
typedef struct {
    A380XNavScan scan;
    unsigned mask;                    /* what is searched, 0 = key off */
    int mode,range,running;
    double lat,lon,heading;           /* map centre and top of the search that is shown or running */
    int text_size; char text[XPKIT_ND_OPT_TEXT];   /* ["ident",lat,lon,NdSymbolTypeFlags],... */
} XpKitNdOption;
static XpKitNdOption xpkit_nd_option[2][2];   /* [side][0 WPT / VOR.D / NDB, 1 ARPT] */

static int xpkit_nd_fix_flag(const A380XNavFix *f) {
    if(f->kind==A380X_NAV_WAYPOINT)return 8;
    if(f->kind==A380X_NAV_NDB)return 4;
    if(f->kind==A380X_NAV_DME)return 512;                        /* DME, TACAN */
    if(f->kind==A380X_NAV_VOR)return f->flags&A380X_NAVF_VOR_ONLY?1:2;
    if(f->kind!=A380X_NAV_AIRPORT)return 0;
    for(int k=0;k<4;++k)if(f->ident[k]<'A'||f->ident[k]>'Z')return 0;   /* ICAO codes only */
    return f->ident[4]?0:16;
}
static void xpkit_nd_option_text(XpKitNdOption *o) {
    o->text_size=0;o->text[0]=0;
    for(int k=0;k<o->scan.count;++k) {
        A380XNavFix f;char id[2*A380X_NAV_IDENT_LEN+1];int n=0,flag,wrote;
        if(!a380x_nav_scan_fix(fmsa_nav,&o->scan,k,&f)||!(flag=xpkit_nd_fix_flag(&f)))continue;
        for(const char *c=f.ident;*c;++c)if((*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9'))id[n++]=*c;
        id[n]=0;
        wrote=snprintf(o->text+o->text_size,sizeof(o->text)-(size_t)o->text_size,"%s[\"%s\",%.5f,%.5f,%d]",
            o->text_size?",":"",id,f.lat,f.lon,flag);
        if(wrote<0||o->text_size+wrote>=(int)sizeof(o->text)){o->text[o->text_size]=0;break;}
        o->text_size+=wrote;
    }
}
/* to: the map centre in PLAN (the TO waypoint), NULL = the aircraft */
static void xpkit_nd_option_update(int side,const A380XFplnLeg *to) {
    const EfisSide *e=&efis[side];
    const double r=e->range_nm,heading=fmsa_getf(FMSA_IN_TRUE_PSI);
    const unsigned mask[2]={e->wpt?A380X_NAVMASK(A380X_NAV_WAYPOINT):
        e->vord?A380X_NAVMASK(A380X_NAV_VOR)|A380X_NAVMASK(A380X_NAV_DME):e->ndb?A380X_NAVMASK(A380X_NAV_NDB):0u,
        e->arpt?A380X_NAVMASK(A380X_NAV_AIRPORT):0u};
    double lat=nd_data.lat,lon=nd_data.lon;
    if(e->mode==4&&to){lat=to->term_lat;lon=to->term_lon;}
    for(int k=0;k<2;++k) {
        XpKitNdOption *o=&xpkit_nd_option[side][k];
        const unsigned want=fmsa_nav&&nd_data.position_valid&&!e->zoom?mask[k]:0u;
        if(!want){o->mask=0;o->running=0;o->text_size=0;o->text[0]=0;continue;}
        if(o->mask!=want||o->mode!=e->mode||o->range!=e->range_index||a380x_geo_distance_nm(o->lat,o->lon,lat,lon)>fmax(1.0,0.05*r)
            ||(e->mode==3&&isfinite(heading)&&fabs(remainder(heading-o->heading,360.0))>15.0)) {
            /* the circle around the edit area of the mode (EfisSymbols.ts calculateEditArea / calculateNearbyParams) */
            double clat=lat,clon=lon,radius=(e->mode==3?1.08:1.04)*r;
            if(e->mode==3&&isfinite(heading))a380x_geo_destination(lat,lon,heading,0.325*r,&clat,&clon);
            if(o->mask!=want){o->text_size=0;o->text[0]=0;}      /* another key: not the old facilities meanwhile */
            o->mask=want;o->mode=e->mode;o->range=e->range_index;o->lat=lat;o->lon=lon;o->heading=isfinite(heading)?heading:0.0;
            a380x_nav_scan_begin(&o->scan,clat,clon,radius+1.0,want,r>=160.0,k?XPKIT_ND_MIN_RWY_FT:0.0f,
                want==A380X_NAVMASK(A380X_NAV_WAYPOINT)?A380X_NAV_SCAN_MAX:100);
            o->running=1;
        }
        if(o->running&&a380x_nav_scan_step(fmsa_nav,&o->scan,XPKIT_ND_SCAN_POINTS)){o->running=0;xpkit_nd_option_text(o);}
    }
}

/* ---- the flight plan ----
 * One object per leg with a termination. ident, lat, lon, active, start and ofs are read by native-bridge.js and
 * fmgc-offset-layer.js too; the rest is for fpln-layer.js, which does what FlyByWire's EfisVectors.ts and EfisSymbols.ts do:
 *   e     element index in the plan (nav.pred refers to it)       f  flown      m  missed approach, not flown yet
 *   w     1 airport / 2 runway leg: drawn by the airport / runway symbol
 *   t     inside a SID or STAR: hidden from 160 NM up
 *   alt   [descriptor (ARINC 424 5.29), altitude 1, altitude 2, 1 CLB / 2 DES / 0], xa = the leg ends at an altitude
 *   spd   speed constraint, kt
 *   line  start of a course / heading leg with a computed end     arc  RF / AF [start, centre, sweep, + clockwise]
 *   rev   course reversal [inbound true, 1 right / -1 left]       hold [fix, leg NM, turn radius NM] */
static double xpkit_nd_sweep(const A380XFplnLegPath *p) {
    double a=a380x_geo_bearing_deg(p->center_lat,p->center_lon,p->start_lat,p->start_lon);
    double b=a380x_geo_bearing_deg(p->center_lat,p->center_lon,p->end_lat,p->end_lon);
    return p->clockwise?fmod(b-a+720.0,360.0):-fmod(a-b+720.0,360.0);
}
static void xpkit_nd_leg_details(XpKitJson *j,const A380XFplnPlan *plan,int which,int n) {
    const A380XFplnRoute *r=&plan->pri;
    const A380XFplnLeg *leg=&r->el[n];
    const int xa=leg->type==A380X_LEG_CA||leg->type==A380X_LEG_FA||leg->type==A380X_LEG_VA;
    const A380XFplnSegmentClass cls=a380x_fpln_segment_class(leg->segment);
    A380XFplnAltCstr alt=a380x_fpln_eff_alt(leg);
    A380XFplnSpdCstr spd=a380x_fpln_eff_spd(leg);
    A380XFplnLegPath path;
    xpkit_append(j,",\"e\":%d",n);
    if(n<plan->active_leg_index)xpkit_append(j,",\"f\":1");
    else if(n>=r->first_missed_appr_index&&plan->active_leg_index<r->first_missed_appr_index)xpkit_append(j,",\"m\":1");
    if(leg->wp_desc==A380X_WPDESC_AIRPORT||leg->wp_desc==A380X_WPDESC_RUNWAY)xpkit_append(j,",\"w\":%d",leg->wp_desc==A380X_WPDESC_RUNWAY?2:1);
    if(cls!=A380X_SEGCLASS_ENROUTE&&n>0&&n+1<r->count&&!a380x_fpln_is_disco(&r->el[n-1])&&!a380x_fpln_is_disco(&r->el[n+1])
        &&a380x_fpln_segment_class(r->el[n-1].segment)==cls)xpkit_append(j,",\"t\":1");
    if(alt.desc&&(isfinite(alt.alt1_ft)||isfinite(alt.alt2_ft))) {
        xpkit_append(j,",\"alt\":[\"%c\",",alt.desc);
        if(isfinite(alt.alt1_ft))xpkit_append(j,"%.0f,",alt.alt1_ft);else xpkit_append(j,"null,");
        if(isfinite(alt.alt2_ft))xpkit_append(j,"%.0f,",alt.alt2_ft);else xpkit_append(j,"null,");
        xpkit_append(j,"%d]",leg->cstr_type==A380X_CSTR_CLB?1:leg->cstr_type==A380X_CSTR_DES?2:0);
        if(xa)xpkit_append(j,",\"xa\":1");
    }
    if(spd.desc&&isfinite(spd.speed)&&spd.speed>2.0f)xpkit_append(j,",\"spd\":%.0f",floor(spd.speed));
    if(leg->type==A380X_LEG_TF||leg->type==A380X_LEG_DF||leg->type==A380X_LEG_CF||leg->type==A380X_LEG_IF)return;   /* "start" */
    if(leg->type==A380X_LEG_PI||a380x_leg_is_hx(leg->type)) {
        double course=leg->course_true?leg->course_deg:leg->course_deg+leg->magvar_deg;
        if(isfinite(course))xpkit_append(j,",\"rev\":[%.1f,%d]",fmod(course+720.0,360.0),leg->turn==A380X_TURN_LEFT?-1:1);
    }
    if(leg->type==A380X_LEG_PI||leg->type==A380X_LEG_HF||leg->type==A380X_LEG_FM||leg->type==A380X_LEG_VM||!a380x_fpln_leg_path(fmsa_fpln,which,0,n,&path))return;
    if(path.kind==A380X_PATH_LINE)xpkit_append(j,",\"line\":[%.10g,%.10g]",path.start_lat,path.start_lon);
    else if(path.kind==A380X_PATH_ARC)xpkit_append(j,",\"arc\":[%.10g,%.10g,%.10g,%.10g,%.2f]",path.start_lat,path.start_lon,
        path.center_lat,path.center_lon,xpkit_nd_sweep(&path));
    else if(path.kind==A380X_PATH_HOLD)xpkit_append(j,",\"hold\":[%.10g,%.10g,%.2f,%.2f]",path.center_lat,path.center_lon,path.hold_leg_nm,
        a380x_fmgc_turn_radius_nm(fmax(fmsa_fmgc_in.gs_kt,200.0),A380X_FMGC_DESIGN_BANK_DEG));
}
static void xpkit_nd_route(XpKitJson *j,const A380XFplnPlan *plan,int which) {
    int count=0,from=a380x_fpln_from_leg_index(plan);   /* what is behind the FROM waypoint is drawn nowhere */
    for(int n=from>0?from:0;n<plan->pri.count;++n) {
        const A380XFplnLeg *leg=&plan->pri.el[n];
        if((leg->flags&(A380X_LEGF_DISCONTINUITY|A380X_LEGF_PENDING_DIRTO_TP))||!isfinite(leg->term_lat)||!isfinite(leg->term_lon))continue;
        xpkit_append(j,"%s{\"ident\":",count++?",":"");xpkit_string(j,leg->ident);
        xpkit_append(j,",\"lat\":%.10g,\"lon\":%.10g,\"active\":%s",leg->term_lat,leg->term_lon,n==plan->active_leg_index?"true":"false");
        /* an IF with a start point follows a leg (no disco): it is flown as a TF (A380XAFS), so it is drawn */
        if((leg->type==A380X_LEG_TF||leg->type==A380X_LEG_DF||leg->type==A380X_LEG_CF||leg->type==A380X_LEG_IF)&&isfinite(leg->start_lat)&&isfinite(leg->start_lon)) {
            double olat[4],olon[4],slat=leg->start_lat,slon=leg->start_lon;
            int on=which==A380X_PLAN_ACTIVE?a380x_fpln_offset_polyline(plan,n,olat,olon):0;
            /* DIR TO before INSERT: the insertion starts at the aircraft, wherever it is then (a380x_fpln_tmpy_insert) */
            if(n>0&&(plan->pri.el[n-1].flags&A380X_LEGF_PENDING_DIRTO_TP)&&nd_data.position_valid) {
                slat=round(nd_data.lat*2000.0)/2000.0;slon=round(nd_data.lon*2000.0)/2000.0;
            }
            xpkit_append(j,",\"start\":[%.10g,%.10g]",slat,slon);
            /* OFFSET (FCOM DSC-22-FMS-10-40-50): the ND shows the offset path solid, the plan dashed */
            if(on>=2){xpkit_append(j,",\"ofs\":[");for(int q=0;q<on;++q)xpkit_append(j,"%s[%.10g,%.10g]",q?",":"",olat[q],olon[q]);xpkit_append(j,"]");}
        }
        xpkit_nd_leg_details(j,plan,which,n);
        xpkit_append(j,"}");
    }
}

/* Departure and destination runway of a plan (EfisSymbols.ts "FP airports/runways"), looked up when the plan changes. */
typedef struct {
    uint32_t version;int known;
    struct { int ok;char ident[16];double lat,lon;float brg,length_nm,elev_ft; } end[2];
} XpKitNdRunways;
static XpKitNdRunways xpkit_nd_runways;
static void xpkit_nd_runway_json(XpKitJson *j,const A380XFplnPlan *plan) {
    XpKitNdRunways *c=&xpkit_nd_runways;
    int count=0;
    if(!c->known||c->version!=plan->version) {
        memset(c,0,sizeof(*c));c->known=1;c->version=plan->version;
        for(int d=0;d<2;++d) {
            const char *icao=d?plan->pri.dest_icao:plan->pri.origin_icao,*rwy=d?plan->pri.dest_rwy:plan->pri.origin_rwy;
            const A380XNavAirport *apt=icao[0]?a380x_nav_airport(fmsa_nav,icao):NULL;
            const A380XNavRunway *r=apt&&rwy[0]?a380x_nav_runway(apt,rwy):NULL;
            A380XNavAirportInfo info;
            if(r&&isfinite(r->true_brg)&&isfinite(r->start_lat)) {
                a380x_fpln_runway_display(&plan->pri,d,c->end[d].ident,sizeof(c->end[d].ident));
                c->end[d].lat=r->start_lat;c->end[d].lon=r->start_lon;c->end[d].brg=r->true_brg;
                c->end[d].length_nm=isfinite(r->length_ft)?r->length_ft/6076.12f:0.0f;
                c->end[d].elev_ft=isfinite(r->thr_elev_ft)?r->thr_elev_ft:0.0f;c->end[d].ok=2;
            }else if(icao[0]&&a380x_nav_airport_info(fmsa_nav,icao,&info)&&isfinite(info.lat)) {   /* no runway yet: the airport */
                snprintf(c->end[d].ident,sizeof(c->end[d].ident),"%.7s",icao);
                c->end[d].lat=info.lat;c->end[d].lon=info.lon;c->end[d].elev_ft=isfinite(info.elev_ft)?info.elev_ft:0.0f;c->end[d].ok=1;
            }
        }
    }
    xpkit_append(j,",\"ends\":[");
    for(int d=0;d<2;++d)if(c->end[d].ok) {
        xpkit_append(j,"%s{\"d\":%d,\"rwy\":%d,\"ident\":",count++?",":"",d,c->end[d].ok==2);xpkit_string(j,c->end[d].ident);
        xpkit_append(j,",\"lat\":%.10g,\"lon\":%.10g,\"brg\":%.2f,\"len\":%.3f,\"elev\":%.0f",c->end[d].lat,c->end[d].lon,c->end[d].brg,c->end[d].length_nm,c->end[d].elev_ft);
        if(d&&isfinite(fmsa_pred_feed.dest_dist_nm)&&fmsa_pred_current(plan))xpkit_append(j,",\"dist\":%.2f",fmsa_pred_feed.dest_dist_nm);
        xpkit_append(j,"}");
    }
    xpkit_append(j,"]");
}

/* The flight plan is flown (or the localizer on it), not a selected heading or track. */
static int xpkit_nd_nav_flown(void) {
    const int c1=guidance.lateral_mode;
    return c1==A380X_C1_NAV||c1==A380X_C1_LOC||c1==A380X_C1_LOC_STAR||c1==A380X_C1_F_LOC||c1==A380X_C1_F_LOC_STAR||c1==A380X_C1_RWY;
}
/* What the page cannot know: how the plan is flown (FlyByWire EfisVectors.ts / EfisInterface.ts / VnavDriver.ts). */
static void xpkit_nd_fm_json(XpKitJson *j,const A380XFplnPlan *plan) {   /* plan: NULL without a flight plan */
    const int phase=a380x_fms_phase(&fmsa_fms),c1=guidance.lateral_mode,b1=guidance.vertical_mode,nav=xpkit_nd_nav_flown();
    const int track=c1==A380X_C1_HDG||c1==A380X_C1_TRACK||c1==A380X_C1_GA_TRK||c1==A380X_C1_RWY_TRK;
    const int armed=guidance.nav_armed&&!track;
    const int solid=phase==A380X_FMS_PHASE_PREFLIGHT||(phase==A380X_FMS_PHASE_TAKEOFF?nav||guidance.nav_armed:!track&&c1!=A380X_C1_NONE);
    const int selected=b1==A380X_B1_VS||b1==A380X_B1_FPA||b1==A380X_B1_OP_CLB||b1==A380X_B1_OP_DES;
    /* the missed approach appears when the F-PLN page (8 lines, 7 with a TMPY) reaches it */
    const int lines=a380x_fpln_has_tmpy(fmsa_fpln)?7:8;
    const int missed=plan&&plan->pri.first_missed_appr_index<plan->pri.count&&plan->active_leg_index+lines-2>=plan->pri.first_missed_appr_index;
    const double tl=fmsa_perf(A380X_FMS_F_TRANS_FL);
    xpkit_append(j,",\"fm\":{\"solid\":%d,\"nav\":%d,\"man\":%d,\"phase\":%d,\"ta\":%.0f,\"tl\":%.0f,\"missed\":%d}",
        solid,nav||armed,!selected,phase,fmsa_perf(A380X_FMS_F_TRANS_ALT),tl*100.0,missed);
}

/* The vertical mode and the limiting altitude constraint as FlyByWire's L:vars (VerticalMode of its autopilot.ts). Only
 * the VD reads them: a constraint that limits CLB / DES is its target altitude, magenta instead of the FCU altitude, and
 * the constraints of the waypoints get their colours. */
static void xpkit_nd_fma_numbers(XpKitJson *j) {
    const A380XLandingState *l=&guidance.land;
    const A380XFmgcOutputs *o=a380x_fmgc_outputs(&fmsa_fmgc);
    int mode=0;
    switch(a380x_guidance_fma_vertical(&guidance)) {
        case A380X_B1_ALT:case A380X_B1_ALT_CRZ:mode=10;break;
        case A380X_B1_ALT_STAR:case A380X_B1_ALT_CRZ_STAR:mode=11;break;
        case A380X_B1_OP_CLB:mode=12;break;
        case A380X_B1_OP_DES:mode=13;break;
        case A380X_B1_VS:mode=14;break;
        case A380X_B1_FPA:mode=15;break;
        case A380X_B1_ALT_CST:mode=20;break;
        case A380X_B1_ALT_CST_STAR:mode=21;break;
        case A380X_B1_CLB:mode=22;break;
        case A380X_B1_DES:mode=23;break;
        case A380X_B1_APP_DES:mode=24;break;
        case A380X_B1_GS_STAR:case A380X_B1_F_GS_STAR:mode=30;break;
        case A380X_B1_GS:case A380X_B1_F_GS:mode=31;break;
        case A380X_B1_SRS:mode=l->go_around_active?41:40;break;
        case A380X_B1_TCAS:mode=50;break;
        default:break;
    }
    if(l->rollout_active)mode=34;
    else if(l->land_active)mode=l->flare_active?33:32;
    xpkit_number(j,"L:A32NX_FMA_VERTICAL_MODE",mode);
    xpkit_number(j,"L:A32NX_FG_ALTITUDE_CONSTRAINT",o->managed_altitude_is_constraint&&isfinite(o->managed_altitude_ft)?o->managed_altitude_ft:0.0);
}

static void xpkit_nd_json(XpKitJson *j) {
    xpkit_append(j,"{\"positionValid\":%s,",nd_data.position_valid?"true":"false");
    xpkit_number(j,"lat",nd_data.lat);xpkit_number(j,"lon",nd_data.lon);
    xpkit_number(j,"magVar",a380x_magvar_here());xpkit_number(j,"tas",fmsa_getf(FMSA_IN_TAS)*1.94384449);
    xpkit_number(j,"windDir",fmsa_getf(FMSA_IN_WIND_DIR));xpkit_number(j,"windSpeed",fmsa_getf(FMSA_IN_WIND_SPD)*1.94384449);
    xpkit_number(j,"groundSpeed",ground_speed_knots);xpkit_number(j,"zulu",fmsa_getf(FMSA_IN_ZULU));
    xpkit_number(j,"selectedHeading",guidance.selected_heading_deg);xpkit_number(j,"headingShown",!guidance.heading_dashes);
    xpkit_number(j,"selectedAltitude",guidance.selected_altitude_ft);
    xpkit_append(j,"\"controls\":[");
    for(int s=0;s<2;++s) {
        EfisSide *e=&efis[s];
        /* FlyByWire's A32NX_EFIS_x_OPTION is a set of bits (A380FcuComputer.cpp) */
        int option=(e->cstr?1:0)|(e->vord?2:0)|(e->wpt?4:0)|(e->ndb?8:0)|(e->arpt?16:0);
        xpkit_append(j,"%s{\"mode\":%d,\"range\":%d,\"zoom\":%d,\"option\":%d,\"vor1\":%d,\"vor2\":%d,\"ls\":%d,\"powered\":%d}",
            s?",":"",e->mode,e->range_index,xpkit_nd[s].zoom,option,e->vor1,e->vor2,e->ls,e->powered);
    }
    xpkit_append(j,"],\"pointers\":[");
    for(int s=0;s<2;++s) {
        XpKitNd *d=&xpkit_nd[s];
        xpkit_append(j,"%s{\"x\":%d,\"y\":%d,\"inside\":%d,\"events\":[",s?",":"",d->x,d->y,d->inside);
        unsigned first=d->serial>XPKIT_ND_EVENTS?d->serial-XPKIT_ND_EVENTS+1:1;
        for(unsigned seq=first;seq<=d->serial;++seq) {
            XpKitNdEvent *e=&d->events[(seq-1)%XPKIT_ND_EVENTS];
            xpkit_append(j,"%s[%u,%d,%d,%d,%d]",seq==first?"":",",e->seq,e->type,e->x,e->y,e->amount);
        }
        xpkit_append(j,"]}");
    }
    xpkit_append(j,"],\"radios\":[");
    for(int s=0;s<2;++s) {
        EfisNdVor *r=&nd_data.vor[s];
        xpkit_append(j,"%s{\"ident\":",s?",":"");xpkit_string(j,r->id);
        xpkit_append(j,",\"valid\":%s,\"dmeValid\":%s,",r->valid?"true":"false",r->dme_valid?"true":"false");
        xpkit_number(j,"frequency",r->frequency_mhz);xpkit_number(j,"bearing",r->bearing_mag);
        xpkit_number(j,"distance",r->distance_nm);xpkit_number(j,"course",r->course_mag);
        xpkit_append(j,"\"deviation\":");xpkit_scalar(j,r->deviation_dots);xpkit_append(j,"}");
    }
    xpkit_append(j,"],\"airports\":[");
    int count=0;
    for(int n=0;n<nd_data.nav_count[0];++n) {
        EfisNdNavPoint *p=&nd_data.nav[0][n];if(!p->id[0])continue;
        xpkit_append(j,"%s{\"idarpt\":",count++?",":"");xpkit_string(j,p->id);
        xpkit_append(j,",\"name\":");xpkit_string(j,p->id);
        xpkit_append(j,",\"iata\":\"\",\"coordinates\":{\"lat\":%.10g,\"lon\":%.10g},\"elev\":null}",p->lat,p->lon);
    }
    xpkit_append(j,"],\"airport\":");
    float nearest_nm;   /* to the aircraft: the first one of the list was the nearest where the list was made */
    const EfisNdNavPoint *nearest=efis_nd_nearest_to(&nd_data,nd_data.lat,nd_data.lon,&nearest_nm);
    xpkit_string(j,nearest&&nearest_nm<20?nearest->id:"");
    /* "symbols" was X-Plane's nearest 64 of each kind; the option symbols are in "opt" now (fpln-layer.js) */
    xpkit_append(j,",\"symbols\":[],\"route\":[");
    const A380XFplnPlan *plan=fmsa_fpln?a380x_fpln_plan(fmsa_fpln,A380X_PLAN_ACTIVE):NULL;
    if(plan)xpkit_nd_route(j,plan,A380X_PLAN_ACTIVE);
    xpkit_append(j,"],\"to\":");
    const A380XFplnLeg *to=plan&&plan->active_leg_index>=0&&plan->active_leg_index<plan->pri.count?&plan->pri.el[plan->active_leg_index]:NULL;
    if(to&&!(to->flags&A380X_LEGF_DISCONTINUITY)&&isfinite(to->term_lat)&&isfinite(to->term_lon)) {
        xpkit_append(j,"{\"ident\":");xpkit_string(j,to->ident);xpkit_append(j,",\"lat\":%.10g,\"lon\":%.10g}",to->term_lat,to->term_lon);
    }else xpkit_append(j,"null");
    xpkit_append(j,",\"opt\":[");
    for(int s=0;s<2;++s) {
        xpkit_nd_option_update(s,to&&!(to->flags&A380X_LEGF_DISCONTINUITY)&&isfinite(to->term_lat)&&isfinite(to->term_lon)?to:NULL);
        const XpKitNdOption *o=xpkit_nd_option[s];
        xpkit_append(j,"%s[%s%s%s]",s?",":"",o[0].text,o[0].text_size&&o[1].text_size?",":"",o[1].text);
    }
    xpkit_append(j,"]");
    if(plan) {
        const A380XFplnPlan *tmpy=a380x_fpln_has_tmpy(fmsa_fpln)?a380x_fpln_plan(fmsa_fpln,A380X_PLAN_TEMPORARY):NULL;
        if(tmpy){xpkit_append(j,",\"tmpy\":[");xpkit_nd_route(j,tmpy,A380X_PLAN_TEMPORARY);xpkit_append(j,"]");}
        xpkit_nd_runway_json(j,plan);
    }
    xpkit_nd_fm_json(j,plan);
    /* OFFSET flown: "OFST R05" (xp-kit-nd/fmgc-offset-layer.js) */
    if(plan&&plan->offset.valid&&a380x_fmgc_outputs(&fmsa_fmgc)->offset_flying)
        xpkit_append(j,",\"offset\":\"%c%02.0f\"",plan->offset.right?'R':'L',plan->offset.dist_nm);
    /* FMGC pseudo waypoints for the bundle's PseudoWaypointLayer (xp-kit-nd/fmgc-pwp-layer.js), see
     * a380x_fmgc_nd_pwp_json: on the path (lat/lon) or along the track (dist only); dist + alt feed the VD. */
    {
        char pseudo[2048];
        if(!a380x_fmgc_nd_pwp_json(fmsa_nd_pwp,fmsa_nd_pwp_count,pseudo,sizeof(pseudo)))snprintf(pseudo,sizeof(pseudo),"[]");
        xpkit_append(j,",\"pseudo\":%s",pseudo);
    }
    /* Vertical display: the predicted vertical path from the aircraft (FBW a32nx_fms_vertical_target_profile), the path in
     * the present mode to the FCU altitude (a32nx_fms_vertical_actual_profile, only while climbing or descending), and
     * [element, distance, altitude, constraint met] of the waypoints ahead (vdSymbols). Out to 250 NM. "pred" is null for the
     * frame between a change of the plan and its new predictions: the page keeps what it shows. */
    if(plan&&!fmsa_pred_current(plan))xpkit_append(j,",\"pred\":null");
    else {
        const A380XFplnPredFeed *f=&fmsa_pred_feed;
        int count=0;
        xpkit_append(j,",\"vdProfile\":[");
        for(int k=0;plan&&f->vpath_count>1&&k<f->vpath_count;++k) {
            xpkit_append(j,"%s[%.2f,%.0f]",k?",":"",f->vpath[k].dist_nm,f->vpath[k].alt_ft);
            if(f->vpath[k].dist_nm>250.0f)break;
        }
        xpkit_append(j,"],\"vdActual\":[");
        for(int k=0;plan&&f->tactical_count>1&&k<f->tactical_count;++k) {
            xpkit_append(j,"%s[%.2f,%.0f]",k?",":"",f->tactical[k].dist_nm,f->tactical[k].alt_ft);
            if(f->tactical[k].dist_nm>250.0f)break;
        }
        xpkit_append(j,"],\"pred\":[");
        for(int k=0;plan&&k<plan->pri.count&&k<A380X_FPLN_MAX_ELEMENTS;++k) {
            const A380XFplnWptPred *pr=&fmsa_leg_pred[k];
            if(!pr->valid||!isfinite(pr->dist_from_aircraft_nm)||!isfinite(pr->altitude_ft)||pr->dist_from_aircraft_nm>250.0f)continue;
            xpkit_append(j,"%s[%d,%.2f,%.0f,%d]",count++?",":"",k,pr->dist_from_aircraft_nm,pr->altitude_ft,pr->alt_cstr_met);
        }
        xpkit_append(j,"]");
    }
    tcas_nd_json(j); ndl_nd_json(j);
    /* Brake to vacate (a380x_xwb_btv_adapter.inc): FBW's OANS BTV L:vars for the pages (btv-layer.js), null = no
     * value; distances from the landing threshold; clear bumps after BTV braking so the OANS drops its selection. */
    {
        const XwbBtv *b=&btva.b;
        const XwbEnd *E=b->rwy;
        int armable=xwb_armable(b),ground=E&&btva.on_ground,state;
        double disp=E?E->disp:0.0,stop=NAN;
        char ident[16]="",msg[40]="";
        if(E)snprintf(ident,sizeof(ident),"%.7s%.3s",btva.apt.icao,E->id);
        if(armable)snprintf(msg,sizeof(msg),"BTV %.3s/%.15s",E->id,b->manual_dist>0?"MANUAL":b->exits[b->exit_idx].name);
        if(armable)stop=b->manual_dist>0?b->manual_dist:b->exits[b->exit_idx].dist;
        state=b->mode==XWB_ARMED?1:b->mode==XWB_ENGAGED?(b->braking?3:2):b->mode==XWB_RELEASE||b->mode==XWB_DONE?4:0;
        xpkit_append(j,",\"btv\":{\"msg\":");xpkit_string(j,msg);
        xpkit_append(j,",\"runway\":");xpkit_string(j,ident);
        xpkit_append(j,",\"reqStop\":");xpkit_scalar(j,stop);
        xpkit_append(j,",\"rwyLength\":");xpkit_scalar(j,E?E->len-disp:NAN);
        xpkit_append(j,",\"rwyBearing\":");xpkit_scalar(j,E?E->hdg:NAN);
        xpkit_append(j,",\"remExit\":");xpkit_scalar(j,ground&&b->has_target?b->t_s+XWB_LEAD_M-btva.s:NAN);
        xpkit_append(j,",\"remEnd\":");xpkit_scalar(j,ground?E->len-btva.s:NAN);
        xpkit_append(j,",\"rot\":null,\"taMax\":null,\"taIdle\":null");
        xpkit_append(j,",\"dry\":%.1f,\"wet\":%.1f,\"stopBar\":%.1f,\"state\":%d,\"exitMissed\":%d,\"differentRunway\":0,\"clear\":%u",
            E?b->row_dry_s-disp:0.0,E?b->row_wet_s-disp:0.0,
            ground&&b->mode==XWB_ENGAGED&&b->a_meas>0.3?btva.s-disp+btva.v*btva.v/(2.0*b->a_meas):0.0,state,
            (b->mode==XWB_ENGAGED||b->mode==XWB_RELEASE)&&b->has_target&&b->exit_idx>=0&&strcmp(b->t_name,b->exits[b->exit_idx].name),
            btva.clear_generation);
        /* The XWB OANS map (oans-xwb-layer.js): core state, the runway end, exits as runway (s, d) paths, ROW lines. */
#define F(v) (isfinite(v)?(v):0.0)
        xpkit_append(j,",\"mode\":%d,\"air\":%d,\"icao\":",b->mode,!btva.on_ground);xpkit_string(j,btva.apt.icao);
        xpkit_append(j,",\"id\":");xpkit_string(j,E?E->id:"");
        xpkit_append(j,",\"sel\":%d,\"rec\":%d,\"manual\":%.1f,\"braking\":%d,\"rop\":%d,\"rowOn\":%d,\"cond\":",
            b->exit_idx,b->rec_idx,F(b->manual_dist),b->braking,b->rop,b->row_on);
        xpkit_string(j,btva.cond_name?btva.cond_name:"DRY");
        xpkit_append(j,",\"condCode\":%d,\"aMeas\":%.3f,\"aCmd\":%.3f,\"s\":%.1f,\"v\":%.2f,\"rowDry\":%.1f,\"rowWet\":%.1f,\"rowPri\":%.1f",
            btva.oans_cond,F(b->a_meas),F(b->a_cmd),F(btva.s),F(btva.v),F(b->row_dry_s),F(b->row_wet_s),
            btva.cond_max>0?F(b->row_td+b->row_v*b->row_v/(2.0*btva.cond_max)):0.0);
        xpkit_append(j,",\"target\":");
        if(b->has_target){xpkit_append(j,"[%.1f,",F(b->t_s));xpkit_string(j,b->t_name);xpkit_append(j,"]");}
        else xpkit_append(j,"null");
        xpkit_append(j,",\"exits\":[");
        for(int i=0;E&&i<b->n_exits;++i){
            const XwbExit *x=&b->exits[i];
            xpkit_append(j,"%s{\"n\":",i?",":"");xpkit_string(j,x->name);
            xpkit_append(j,",\"s\":%.1f,\"d\":%.1f,\"t0\":%.1f,\"pl\":%.1f,\"sh\":%d,\"p\":[",F(x->s),F(x->dist),F(x->t0),F(x->plen),x->too_short);
            for(int k=0;k<x->n_pts;++k)xpkit_append(j,"%s%.1f,%.1f",k?",":"",F(x->pts[k].s),F(x->pts[k].d));
            xpkit_append(j,"]}");
        }
        xpkit_append(j,"]}");
        {
            const A380XFplnPlan *plan=fmsa_fpln?a380x_fpln_plan(fmsa_fpln,A380X_PLAN_ACTIVE):NULL;
            xpkit_append(j,",\"fms\":{\"from\":");xpkit_string(j,plan?plan->pri.origin_icao:"");
            xpkit_append(j,",\"dest\":");xpkit_string(j,plan?plan->pri.dest_icao:"");
            xpkit_append(j,",\"altn\":");xpkit_string(j,plan?plan->alt.dest_icao:"");xpkit_append(j,"}}");
        }
#undef F
    }
}
