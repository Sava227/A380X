/* SPDX-License-Identifier: GPL-3.0-or-later
 * Live map boundary: native aircraft flight plan, raw navigation database and
 * actual sensor/EFIS state. Never imports X-Plane's stock FMS route/map.
 */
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
static void xpkit_nd_json(XpKitJson *j) {
    xpkit_append(j,"{\"positionValid\":%s,",nd_data.position_valid?"true":"false");
    xpkit_number(j,"lat",nd_data.lat);xpkit_number(j,"lon",nd_data.lon);
    xpkit_number(j,"magVar",fmsa_getf(FMSA_IN_MAGVAR));xpkit_number(j,"tas",fmsa_getf(FMSA_IN_TAS)*1.94384449);
    xpkit_number(j,"windDir",fmsa_getf(FMSA_IN_WIND_DIR));xpkit_number(j,"windSpeed",fmsa_getf(FMSA_IN_WIND_SPD)*1.94384449);
    xpkit_number(j,"groundSpeed",ground_speed_knots);xpkit_number(j,"zulu",fmsa_getf(FMSA_IN_ZULU));
    xpkit_number(j,"selectedHeading",guidance.selected_heading_deg);xpkit_number(j,"selectedAltitude",guidance.selected_altitude_ft);
    xpkit_append(j,"\"controls\":[");
    for(int s=0;s<2;++s) {
        EfisSide *e=&efis[s];
        int option=e->cstr?1:e->vord?2:e->wpt?4:e->ndb?8:e->arpt?16:0;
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
    const EfisNdNavPoint *nearest=nd_data.nav_count[0]?&nd_data.nav[0][0]:NULL;
    xpkit_string(j,nearest&&nearest->distance_nm<20?nearest->id:"");
    xpkit_append(j,",\"symbols\":[");count=0;
    const int flags[]={16,2,4,8};
    for(int kind=0;kind<4;++kind)for(int n=0;n<nd_data.nav_count[kind];++n) {
        EfisNdNavPoint *p=&nd_data.nav[kind][n];
        if(!p->id[0]||!isfinite(p->lat)||!isfinite(p->lon))continue;
        xpkit_append(j,"%s{\"databaseId\":\"nav-%d-%d\",\"ident\":",count++?",":"",kind,n);xpkit_string(j,p->id);
        xpkit_append(j,",\"location\":{\"lat\":%.10g,\"long\":%.10g},\"type\":%d}",p->lat,p->lon,flags[kind]|256);
    }
    xpkit_append(j,"],\"route\":[");count=0;
    const A380XFplnPlan *plan=fmsa_fpln?a380x_fpln_plan(fmsa_fpln,A380X_PLAN_ACTIVE):NULL;
    if(plan)for(int n=0;n<plan->pri.count;++n) {
        const A380XFplnLeg *leg=&plan->pri.el[n];
        if((leg->flags&A380X_LEGF_DISCONTINUITY)||!isfinite(leg->term_lat)||!isfinite(leg->term_lon))continue;
        xpkit_append(j,"%s{\"ident\":",count++?",":"");xpkit_string(j,leg->ident);
        xpkit_append(j,",\"lat\":%.10g,\"lon\":%.10g,\"active\":%s",leg->term_lat,leg->term_lon,n==plan->active_leg_index?"true":"false");
        /* Only the native FMS's calculated straight segments are represented;
         * AF/RF/holds are not turned into invented straight guidance. */
        /* an IF with a start point follows a leg (no disco): it is flown as a TF (A380XAFS), so it is drawn */
        if((leg->type==A380X_LEG_TF||leg->type==A380X_LEG_DF||leg->type==A380X_LEG_CF||leg->type==A380X_LEG_IF)&&isfinite(leg->start_lat)&&isfinite(leg->start_lon)) {
            double olat[4],olon[4];
            int on=a380x_fpln_offset_polyline(plan,n,olat,olon);
            xpkit_append(j,",\"start\":[%.10g,%.10g]",leg->start_lat,leg->start_lon);
            /* OFFSET (FCOM DSC-22-FMS-10-40-50): the ND shows the offset path solid, the plan dashed */
            if(on>=2){xpkit_append(j,",\"ofs\":[");for(int q=0;q<on;++q)xpkit_append(j,"%s[%.10g,%.10g]",q?",":"",olat[q],olon[q]);xpkit_append(j,"]");}
        }
        xpkit_append(j,"}");
    }
    xpkit_append(j,"],\"to\":");
    const A380XFplnLeg *to=plan&&plan->active_leg_index>=0&&plan->active_leg_index<plan->pri.count?&plan->pri.el[plan->active_leg_index]:NULL;
    if(to&&!(to->flags&A380X_LEGF_DISCONTINUITY)&&isfinite(to->term_lat)&&isfinite(to->term_lon)) {
        xpkit_append(j,"{\"ident\":");xpkit_string(j,to->ident);xpkit_append(j,",\"lat\":%.10g,\"lon\":%.10g}",to->term_lat,to->term_lon);
    }else xpkit_append(j,"null");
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
    /* F-PLN vertical path for the VD (FBW a32nx_fms_vertical_target_profile: distance from the aircraft, predicted
     * altitude): the aircraft, then the active plan's predicted legs and the FMGC pseudo waypoints (T/C, T/D,
     * level-off ...) in distance order, out to 250 NM. */
    {
        double dist[A380X_FPLN_MAX_ELEMENTS+40],alt[A380X_FPLN_MAX_ELEMENTS+40];
        int n=0;
        const A380XFplnPlan *active=fmsa_fpln?a380x_fpln_plan(fmsa_fpln,A380X_PLAN_ACTIVE):NULL;
        if(active&&isfinite(nd_data.altitude_ft)) {
            dist[n]=0.0;alt[n++]=nd_data.altitude_ft;
            for(int k=0;k<active->pri.count&&k<A380X_FPLN_MAX_ELEMENTS;++k) {
                const A380XFplnWptPred *pr=&fmsa_leg_pred[k];
                if(pr->valid&&isfinite(pr->dist_from_aircraft_nm)&&isfinite(pr->altitude_ft)&&pr->dist_from_aircraft_nm>0.0f&&pr->dist_from_aircraft_nm<250.0f)
                    {dist[n]=pr->dist_from_aircraft_nm;alt[n++]=pr->altitude_ft;}
            }
            for(int k=0;k<fmsa_nd_pwp_count&&n<A380X_FPLN_MAX_ELEMENTS+40;++k) {
                const A380XFmgcNdPwp *w=&fmsa_nd_pwp[k];
                if(isfinite(w->dist_ahead_nm)&&isfinite(w->alt_ft)&&w->dist_ahead_nm>0.0&&w->dist_ahead_nm<250.0){dist[n]=w->dist_ahead_nm;alt[n++]=w->alt_ft;}
            }
            for(int a=1;a<n;++a)for(int b=a;b>1&&dist[b]<dist[b-1];--b){double t=dist[b];dist[b]=dist[b-1];dist[b-1]=t;t=alt[b];alt[b]=alt[b-1];alt[b-1]=t;}
        }
        xpkit_append(j,",\"vdProfile\":[");
        for(int k=0;k<(n>1?n:0);++k)xpkit_append(j,"%s[%.3f,%.0f]",k?",":"",dist[k],alt[k]);
        xpkit_append(j,"]");
    }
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
