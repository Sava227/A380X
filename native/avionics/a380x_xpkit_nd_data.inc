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
        if((leg->type==A380X_LEG_TF||leg->type==A380X_LEG_DF||leg->type==A380X_LEG_CF)&&isfinite(leg->start_lat)&&isfinite(leg->start_lon)) {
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
    /* Brake to vacate (a380x_btv_adapter.inc): FBW's OANS BTV L:vars for the pages (native-bridge.js), null = no
     * computed data; clear bumps when the PRIM cleared BTV so the OANS drops its selection. */
    {
        const A380XBtvPrim *p=&btva.prim;
        const A380XAutobrake *ab=&center_right.ab;
        int ta_max=0,ta_idle=0,rot=a380x_btv_rot_s(&ab->btv);
        a380x_btv_turnaround_min(&ab->btv,&ta_max,&ta_idle);
        xpkit_append(j,",\"btv\":{\"msg\":");xpkit_string(j,p->nd_message);
        xpkit_append(j,",\"runway\":");xpkit_string(j,p->runway.valid?p->runway.ident:"");
        xpkit_append(j,",\"reqStop\":");xpkit_scalar(j,p->req_stop.valid?p->req_stop.value:NAN);
        xpkit_append(j,",\"rwyLength\":");xpkit_scalar(j,p->rwy_length.valid?p->rwy_length.value:NAN);
        xpkit_append(j,",\"rwyBearing\":");xpkit_scalar(j,p->rwy_bearing.valid?p->rwy_bearing.value:NAN);
        xpkit_append(j,",\"remExit\":");xpkit_scalar(j,p->rem_exit.valid?p->rem_exit.value:NAN);
        xpkit_append(j,",\"remEnd\":");xpkit_scalar(j,p->rem_end.valid?p->rem_end.value:NAN);
        xpkit_append(j,",\"rot\":");xpkit_scalar(j,rot>0?(double)rot:NAN);
        xpkit_append(j,",\"taMax\":");xpkit_scalar(j,ta_max>0?(double)ta_max:NAN);
        xpkit_append(j,",\"taIdle\":");xpkit_scalar(j,ta_idle>0?(double)ta_idle:NAN);
        xpkit_append(j,",\"dry\":%.1f,\"wet\":%.1f,\"stopBar\":%.1f,\"state\":%d,\"exitMissed\":%d,\"differentRunway\":%d,\"clear\":%u}}",
            ab->dist.dry_m,ab->dist.wet_m,ab->dist.current_m>0.0?a380x_btv_stop_bar_m(&ab->dist):0.0,ab->btv.state,
            a380x_btv_exit_missed(&ab->btv),p->appr_different_runway,btva.clear_generation);
    }
}
