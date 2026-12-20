/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane command/state adapter for the imported FBW A380 guidance laws.
 * Source: pinned A380FcuComputer.cpp / A380PrimComputerFg.cpp; user-facing
 * controls: https://docs.flybywiresim.com/pilots-corner/a380x/a380x-briefing/flight-deck/glareshield/afs/
 * This adapter does not implement the three PRIMs, FMS, FADEC detent network,
 * SRS takeoff guidance or the full flight-envelope protections. LAND/FLARE/ROLL OUT,
 * RETARD and SRS GA / GA TRK: a380x_autoland.inc (FBW PRIM FG mode logic).
 * A/THR and final pitch/roll/yaw actuator servos are explicitly port-specific.
 */
#include "a380x_guidance.h"
#include "a380x_fbw_laws.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RAD (0.017453292519943295)
static double clamp(double x,double a,double b) { return fmax(a,fmin(x,b)); }
static double norm(double x) { x=fmod(x,360); return x<0?x+360:x; }
static double diff(double x,double y) { return fmod(norm(x-y)+180,360)-180; }
static double decay(double x,double dt) { return fmax(0,x-dt); }
static int lever_inputs_valid(const A380XGuidanceInputs *i) {
    int n;
    if(!i->throttle_levers_valid || !isfinite(i->idle_detent_ratio) || !isfinite(i->cl_detent_ratio) ||
       !isfinite(i->mct_detent_ratio) || !isfinite(i->toga_detent_ratio) || !isfinite(i->detent_tolerance_ratio) ||
       i->idle_detent_ratio<0 || i->idle_detent_ratio>=i->cl_detent_ratio ||
       i->cl_detent_ratio>=i->mct_detent_ratio || i->mct_detent_ratio>=i->toga_detent_ratio ||
       i->toga_detent_ratio>1 || i->detent_tolerance_ratio<0 ||
       2*i->detent_tolerance_ratio>=fmin(i->cl_detent_ratio-i->idle_detent_ratio,
         fmin(i->mct_detent_ratio-i->cl_detent_ratio,i->toga_detent_ratio-i->mct_detent_ratio))) return 0;
    for(n=0;n<4;n++) if(!isfinite(i->throttle_lever_ratio[n]) ||
        i->throttle_lever_ratio[n]<0 || i->throttle_lever_ratio[n]>1) return 0;
    return 1;
}
static int all_levers_at(const A380XGuidanceInputs *i,double detent) {
    int n;
    for(n=0;n<4;n++) if(fabs(i->throttle_lever_ratio[n]-detent)>i->detent_tolerance_ratio) return 0;
    return 1;
}
static int takeoff_detent(const A380XGuidanceInputs *i) {
    return lever_inputs_valid(i) && (all_levers_at(i,i->toga_detent_ratio) ||
        (i->flex_valid && all_levers_at(i,i->mct_detent_ratio)));
}
static double max_lever(const A380XGuidanceInputs *i) {
    return fmax(fmax(i->throttle_lever_ratio[0],i->throttle_lever_ratio[1]),
        fmax(i->throttle_lever_ratio[2],i->throttle_lever_ratio[3]));
}
/* FCOM DSC-22-FG-50-30: A/THR active range, all engines operative, idle excluded to CL included (the
 * idle detent itself only after an A/THR pb press there; moving all levers to idle disconnects). Above
 * CL the A/THR is armed and the levers set the thrust (MAN THR / MAN MCT / MAN TOGA / MAN FLX).
 * shortcut: no engine-out input, so the engine-out range (up to FLX-MCT) and LVR MCT are not modelled. */
static int athr_lever_range(const A380XGuidanceInputs *i,double lever) {
    return lever<=i->cl_detent_ratio+i->detent_tolerance_ratio;
}
/* A380 VMO / MMO (FCOM limitations): AP disconnect at VMO+15 kt or MMO+0.04. */
#define A380_VMO_KT 340.0
#define A380_MMO 0.89
#define REVERSION_S 10.0   /* FCOM: FD bar(s) flash 10 s with the triple click */
static A380XA1A2Message manual_thrust_mode(const A380XGuidanceInputs *i) {
    double lever;
    if(!i->powered || !lever_inputs_valid(i)) return A380X_A1A2_NONE;
    lever=max_lever(i);
    if(lever<=i->cl_detent_ratio+i->detent_tolerance_ratio) return A380X_A1A2_NONE;
    if(fabs(lever-i->toga_detent_ratio)<=i->detent_tolerance_ratio) return A380X_A1A2_MAN_TOGA;
    if(fabs(lever-i->mct_detent_ratio)<=i->detent_tolerance_ratio)
        return i->flex_valid?A380X_A1A2_MAN_FLEX:A380X_A1A2_MAN_MCT;
    return A380X_A1A2_MAN_THR;
}
static void disconnect_athr(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    s->athr_armed=s->athr_active=s->alpha_floor_latched=0;
    s->alpha_floor_inhibited=i->alpha_floor_valid && i->alpha_floor_request;
    /* An unchanged takeoff detent cannot undo a crew disconnect next frame. */
    s->takeoff_detent_active=takeoff_detent(i);
    s->athr_integral=0;
    s->thrust_mode=manual_thrust_mode(i);
    s->throttle_command=isfinite(i->throttle_ratio)?clamp(i->throttle_ratio,0,1):0;
}
/* The flight data the guidance laws need, in flight (pause aside). */
static int flight_data_valid(const A380XGuidanceInputs *i) {
    return i->powered && !i->on_ground && i->airdata_valid && i->attitude_valid &&
        isfinite(i->pitch_deg) && isfinite(i->roll_deg) && isfinite(i->heading_deg) &&
        isfinite(i->track_deg) && isfinite(i->altitude_ft) && isfinite(i->vertical_speed_fpm) &&
        isfinite(i->ias_knots) && isfinite(i->tas_knots) && isfinite(i->ground_speed_knots) &&
        isfinite(i->mach) && isfinite(i->pressure_altitude_ft) && isfinite(i->radio_height_ft) &&
        isfinite(i->pitch_rate_deg_s) && isfinite(i->roll_rate_deg_s) && isfinite(i->yaw_rate_deg_s) &&
        isfinite(i->alpha_deg) && isfinite(i->beta_deg) && isfinite(i->true_heading_deg) && isfinite(i->true_track_deg) &&
        isfinite(i->accel_x_m_s2) && isfinite(i->accel_y_m_s2) && isfinite(i->accel_z_m_s2) &&
        i->ias_knots>40 && i->tas_knots>40;
}
static int airborne_valid(const A380XGuidanceInputs *i) { return !i->paused && flight_data_valid(i); }
static int vls_valid(const A380XGuidanceInputs *i) { return isfinite(i->vls_knots) && i->vls_knots>0; }
static int vmax_valid(const A380XGuidanceInputs *i) { return isfinite(i->vmax_knots) && i->vmax_knots>0; }
/* FCOM DSC-22-FG-40-20-20 (user decision 2026-11-30, replacing the 2026-11-09 "no limits"): one AP
 * engages in flight for more than 5 s, pitch -11..22.5 deg, bank below 40 deg, speed VLS..VMAX. */
static int can_engage(const A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    return flight_data_valid(i) && s->airborne_seconds>=5 && i->pitch_deg>=-11 && i->pitch_deg<=22.5 &&
        fabs(i->roll_deg)<40 && (!vls_valid(i) || i->ias_knots>=i->vls_knots) &&
        (!vmax_valid(i) || i->ias_knots<=i->vmax_knots);
}
/* FCOM DSC-22-FG-40-30 / FG-30-20: pitch below -13 or above 25 deg, or bank above 45 deg. */
static int attitude_excessive(const A380XGuidanceInputs *i) {
    return i->pitch_deg<-13 || i->pitch_deg>25 || fabs(i->roll_deg)>45;
}
int a380x_guidance_engage_problems(const A380XGuidanceState *s,const A380XGuidanceInputs *i,char *out,size_t size) {
    int n=0; size_t len=0;
    if(!out || !size) return can_engage(s,i)?0:1;
    out[0]=0;
#define WHY(cond,...) do { if(cond) { int w; \
        if(n && len<size) { w=snprintf(out+len,size-len,"; "); if(w>0) len+=(size_t)w; } \
        if(len<size) { w=snprintf(out+len,size-len,__VA_ARGS__); if(w>0) len+=(size_t)w; } \
        len=len>=size?size-1:len; ++n; } } while(0)
    WHY(!i->powered,"FCU/guidance not powered");
    WHY(i->on_ground,"on the ground");
    WHY(!i->airdata_valid,"air data invalid (ADR: check ADIRS)");
    WHY(!i->attitude_valid,"attitude/heading/navigation invalid (IR: check ADIRS in NAV)");
    WHY(!(isfinite(i->ias_knots) && i->ias_knots>40),"no valid airspeed");
    WHY(!i->on_ground && s->airborne_seconds<5,"less than 5 s since liftoff");
    WHY(i->pitch_deg<-11 || i->pitch_deg>22.5,"pitch %.1f deg outside -11..22.5",i->pitch_deg);
    WHY(fabs(i->roll_deg)>=40,"bank %.0f deg (40 max)",fabs(i->roll_deg));
    WHY(vls_valid(i) && i->ias_knots<i->vls_knots,"speed below VLS");
    WHY(vmax_valid(i) && i->ias_knots>i->vmax_knots,"speed above VMAX");
    if(!n && !can_engage(s,i)) WHY(1,"a flight-data input is not available");
#undef WHY
    return n;
}
static double speed_ratio(const A380XGuidanceInputs *i) {
    return i->mach>0.05 && isfinite(i->mach)?clamp(i->ias_knots/i->mach,100,900):661.47;
}
static double current_heading(const A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    return s->trk_fpa_mode?(s->true_heading?i->true_track_deg:i->track_deg):
        (s->true_heading?i->true_heading_deg:i->heading_deg);
}
static int vs_mode(const A380XGuidanceState *s) { return s->vertical_mode==A380X_B1_VS || s->vertical_mode==A380X_B1_FPA; }
static int ils_loc_valid(const A380XIlsInputs *i) {
    return i->valid && i->loc_valid && isfinite(i->course_deg) && isfinite(i->loc_deviation_dots);
}
static int ils_gs_valid(const A380XIlsInputs *i) {
    return i->valid && i->gs_valid && isfinite(i->gs_deviation_dots) &&
        isfinite(i->gs_angle_deg) && i->gs_angle_deg>0 && i->gs_angle_deg<10;
}
static int loc_mode(const A380XGuidanceState *s) { return s->lateral_mode==A380X_C1_LOC || s->lateral_mode==A380X_C1_LOC_STAR; }
static int gs_mode(const A380XGuidanceState *s) { return s->vertical_mode==A380X_B1_GS || s->vertical_mode==A380X_B1_GS_STAR; }
static void reject_managed(A380XGuidanceState *s) { s->unavailable_seconds=5; s->managed_unavailable=1; }
/* V/S / FPA on the current vertical speed (flight path angle), the basic vertical mode. */
static void engage_vs_current(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    s->altitude_managed=0; s->vertical_guidance_selected=1; s->gs_armed=0;
    s->clb_armed=s->des_armed=0; s->alt_constraint=s->alt_cruise=0;
    s->selected_vs_fpm=round(i->vertical_speed_fpm/100)*100;
    s->selected_fpa_deg=atan2(i->vertical_speed_fpm,fmax(i->ground_speed_knots,30)*101.2686)/RAD;
    s->vertical_mode=s->trk_fpa_mode?A380X_B1_FPA:A380X_B1_VS;
    s->capture_seconds=0;
}
/* Vertical reversion to V/S / FPA: triple click, pitch bar flashes 10 s (FCOM DSC-22-FG-70-50-30). */
static void revert_vertical(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    engage_vs_current(s,i); s->reversion_seconds=REVERSION_S; s->mode_reversion=1;
}
static void engage_hdg_current(A380XGuidanceState *s,const A380XGuidanceInputs *i);
#define GUIDANCE_FAULT_HOLD_S 3.0
const char *a380x_guidance_drop_text(int reason) {
    switch(reason) {
    case A380X_DROP_TIME_STEP: return "invalid simulator time step";
    case A380X_DROP_FLIGHT_DATA: return "flight data lost";
    case A380X_DROP_GS_BELOW_100: return "G/S below 100 ft without LAND";
    case A380X_DROP_LAW_OUTPUT: return "FBW guidance law output not valid for 3 s";
    case A380X_DROP_NO_VERTICAL_MODE: return "no vertical mode";
    case A380X_DROP_NO_FD_AP: return "no FD/AP";
    case A380X_DROP_LAND_NO_RA: return "LAND without radio altimeter";
    case A380X_DROP_GROUND_GA: return "go-around/TOGA on the ground";
    case A380X_DROP_ATTITUDE: return "excessive pitch or bank (-13/25 deg, 45 deg)";
    case A380X_DROP_OVERSPEED: return "speed above VMO+15 kt / MMO+0.04";
    case A380X_DROP_RUNWAY_TRACK: return "track more than 7 deg off the runway (LOC/LAND, 700-200 ft) or 20 deg in ROLL OUT";
    default: return "unknown";
    }
}
static void disconnect(A380XGuidanceState *s,int warning) {
    if ((s->ap1 || s->ap2) && warning) s->disconnect_seconds=5;
    s->ap1=0; s->ap2=0; s->pitch_servo=0; s->roll_servo=0; s->pitch_integral=0;
}
/* HDG / TRACK on the current heading (track), the basic lateral mode. */
static void engage_hdg_current(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    s->heading_managed=0; s->selected_heading_deg=norm(current_heading(s,i));
    s->lateral_mode=s->trk_fpa_mode?A380X_C1_TRACK:A380X_C1_HDG;
}
static void cancel_approach(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    s->loc_armed=s->gs_armed=s->approach_selected=0;
    if (loc_mode(s)) engage_hdg_current(s,i);
    if (gs_mode(s)) revert_vertical(s,i);
    if (s->ap1 && s->ap2) s->ap2=0;
}
/* LOC pb (FCOM DSC-22-FG-70-90-10/20): with LOC and G/S armed, G/S disarms; LOC armed alone disarms;
 * LOC* / LOC engaged with G/S* / G/S: vertical reversion to V/S, LOC stays; LOC* / LOC without a
 * vertical approach mode: HDG / TRACK. Otherwise LOC arms (HDG / TRACK or NAV engaged, above 400 ft RA). */
static void loc_pushbutton(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    if (s->loc_armed && s->gs_armed) { s->gs_armed=0; s->approach_selected=0; return; }
    if (s->loc_armed) { s->loc_armed=0; return; }
    if (loc_mode(s)) {
        s->gs_armed=0; s->approach_selected=0;
        if (gs_mode(s)) revert_vertical(s,i);
        else engage_hdg_current(s,i);
        if (s->ap1 && s->ap2) s->ap2=0;
        return;
    }
    if (i->radio_height_valid && i->radio_height_ft<400) return;
    if (s->lateral_mode!=A380X_C1_HDG && s->lateral_mode!=A380X_C1_TRACK && s->lateral_mode!=A380X_C1_NAV) return;
    s->loc_armed=1; s->gs_armed=s->approach_selected=0; s->heading_managed=0;
}
/* APPR pb (FCOM DSC-22-FG-70-90-10/20, FG-80-20): armed approach modes disarm; LOC* / LOC engaged with
 * G/S armed or engaged reverts to HDG / TRACK and V/S / FPA (triple click). Otherwise LOC and G/S arm
 * (G/S not in SRS, RWY, RWY TRK or GA TRK; above 400 ft RA). */
static void appr_pushbutton(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    if (s->approach_selected) {
        if (loc_mode(s) && (s->gs_armed || gs_mode(s))) {
            s->loc_armed=s->gs_armed=s->approach_selected=0;
            engage_hdg_current(s,i); revert_vertical(s,i);
            if (s->ap1 && s->ap2) s->ap2=0;
        } else { s->loc_armed=s->gs_armed=s->approach_selected=0; if (s->ap1 && s->ap2) s->ap2=0; }
        return;
    }
    if (i->radio_height_valid && i->radio_height_ft<400) return;
    if (s->vertical_mode==A380X_B1_SRS || s->lateral_mode==A380X_C1_RWY || s->lateral_mode==A380X_C1_RWY_TRK ||
        s->lateral_mode==A380X_C1_GA_TRK) return;
    if (!loc_mode(s) && s->lateral_mode!=A380X_C1_HDG && s->lateral_mode!=A380X_C1_TRACK &&
        s->lateral_mode!=A380X_C1_NAV) return;
    s->approach_selected=1; s->loc_armed=!loc_mode(s); s->gs_armed=1; s->heading_managed=0;
}
/* FCOM DSC-22-FG-50-40: an involuntary A/THR disconnect (A/THR pb, A/THR inoperative) freezes the thrust
 * at its last value until the crew moves a thrust lever (THR LK). */
static void lock_thrust(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    int n;
    if (!s->athr_active) return;    /* only a thrust the A/THR was controlling is frozen */
    s->thrust_locked=1; s->thrust_lock_command=s->throttle_command;
    for (n=0;n<4;n++) s->thrust_lock_levers[n]=i->throttle_lever_ratio[n];
}
/* All APs and FDs off: every AP/FD mode disengages; out of the approach phase the speed becomes selected
 * at the current speed (FCOM DSC-22-FG-30-40, FG-60-20). */
static void guidance_all_off(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    s->vertical_mode=A380X_B1_NONE; s->vertical_guidance_selected=0; s->lateral_mode=A380X_C1_NONE;
    s->loc_armed=s->gs_armed=s->approach_selected=0;
    s->altitude_managed=s->heading_managed=0; s->alt_constraint=s->alt_cruise=0;
    s->nav_armed=s->clb_armed=s->des_armed=0;
    if (s->speed_managed && !i->on_ground && !(i->fms_phase_valid && i->fms_phase==5 /* APPROACH */)) {
        s->speed_managed=0; s->speed_dashes=0;
        s->selected_speed_knots=clamp(round(i->ias_knots),100,399);
        s->selected_mach=clamp(round(i->mach*100)/100,.01,.99);
    }
}
/* Managed (FMS-coupled) NAV / SRS / CLB / DES / ALT CST logic. */
#include "a380x_guidance_managed.inc"
#include "a380x_autoland.inc"

void a380x_guidance_external_capability(A380XGuidanceState *s,const A380XGuidanceInputs *i,double dt) {
    if (s && i) landing_capability(s,i,dt);
}

void a380x_guidance_init(A380XGuidanceState *s,const A380XGuidanceInputs *i) {
    memset(s,0,sizeof(*s));
    s->selected_speed_knots=250; s->selected_mach=.78; s->selected_altitude_ft=10000;
    s->selected_heading_deg=i?norm(i->heading_deg):0;
    s->held_altitude_ft=i?i->altitude_ft:0;
    s->selected_vs_fpm=i?round(i->vertical_speed_fpm/100)*100:0;
    s->fd1=s->fd2=1; s->vs_dashes=1;
    s->previous_powered=i && i->powered;
    s->all_levers_idle=i && lever_inputs_valid(i) && max_lever(i)<=i->idle_detent_ratio;
    /* Never latch runway altitude as a post-liftoff FD command: on the ground no AP/FD mode is engaged
     * (FCOM: NAV / CLB arm, SRS and RWY / RWY TRK engage at takeoff). */
    s->vertical_guidance_selected=i && airborne_valid(i);
    s->lateral_mode=s->vertical_guidance_selected?A380X_C1_HDG:A380X_C1_NONE;
    s->vertical_mode=s->vertical_guidance_selected?A380X_B1_ALT:A380X_B1_NONE;
    s->guidance_engaged_prev=1;
    s->throttle_command=i?clamp(i->throttle_ratio,0,1):0;
    s->fbw_laws=a380x_fbw_laws_create(); s->initialized=s->fbw_laws!=0;
}
void a380x_guidance_destroy(A380XGuidanceState *s) {
    a380x_fbw_laws_destroy(s->fbw_laws); s->fbw_laws=0; s->initialized=0;
}
void a380x_guidance_command(A380XGuidanceState *s,const A380XGuidanceInputs *i,A380XFcuCommand c,double a) {
    A380XB1Message previous_vertical;
    if (!s || !i || !s->initialized || !isfinite(a)) return;
    previous_vertical=s->vertical_mode;
    if (c==A380X_FCU_AP_DISCONNECT) {
        if (s->ap1 || s->ap2) disconnect(s,1);
        else { s->disconnect_seconds=0; s->disconnect_warning=0; }
        return;
    }
    /* Instinctive disconnect: voluntary, the thrust follows the levers at once (no thrust lock). */
    if (c==A380X_FCU_ATHR_DISCONNECT) { disconnect_athr(s,i); s->thrust_locked=0; return; }
    if (!i->powered) return;
    if (landing_command_filter(s,c)) return;
    switch(c) {
    case A380X_FCU_SPD_ROTATE:
        if (s->speed_dashes) {
            s->selected_speed_knots=round(s->speed_target_knots>0?s->speed_target_knots:i->ias_knots);
            s->selected_mach=round(s->selected_speed_knots/speed_ratio(i)*100)/100;
        }
        if(s->mach_mode) s->selected_mach=clamp(s->selected_mach+a*.01,.01,.99);
        else s->selected_speed_knots=clamp(s->selected_speed_knots+a,100,399);
        s->speed_preselect_seconds=45; s->speed_dashes=0; break;
    case A380X_FCU_SPD_PUSH:
        if(i->managed_speed_valid && isfinite(i->managed_speed_knots) && i->managed_speed_knots>=100) {
            s->speed_managed=1; s->speed_preselect_seconds=0; s->speed_dashes=1;
        } else reject_managed(s);
        break;
    case A380X_FCU_SPD_PULL:
        /* Pulled from dashes without a preselection: the current speed. */
        if (s->speed_dashes) {
            s->selected_speed_knots=clamp(round(i->ias_knots),100,399);
            s->selected_mach=clamp(round(i->mach*100)/100,.01,.99);
        }
        s->speed_managed=0; s->speed_dashes=0;
        /* SRS with the FCU altitude above: OP CLB (FCOM DSC-22-FG-70-20-30, FG-70-100-20; a reversion
         * from SRS TO, triple click). SRS GA only above 100 ft RA; at least 5 s airborne. */
        if (s->vertical_mode==A380X_B1_SRS && !i->on_ground && s->airborne_seconds>=5 &&
            s->selected_altitude_ft>i->altitude_ft &&
            !(s->land.go_around_active && i->radio_height_valid && i->radio_height_ft<100)) {
            if (!s->land.go_around_active) { s->reversion_seconds=REVERSION_S; s->mode_reversion=1; }
            s->vertical_mode=A380X_B1_OP_CLB; s->altitude_managed=0; s->clb_armed=0; s->capture_seconds=0;
        }
        break;
    case A380X_FCU_HDG_ROTATE:
        if(s->heading_dashes) s->selected_heading_deg=round(current_heading(s,i));
        s->selected_heading_deg=norm(s->selected_heading_deg+a); s->heading_preselect_seconds=45; s->heading_dashes=0; break;
    case A380X_FCU_HDG_PUSH: managed_hdg_push(s,i); break;
    case A380X_FCU_HDG_PULL:
        /* FCOM DSC-22-FG-70-30-20: HDG / TRACK engage in flight at least 5 s after liftoff, not in GA TRK
         * below 100 ft RA; before that the pull only disarms NAV (a preset). */
        if(i->on_ground || s->airborne_seconds<5 ||
           (s->lateral_mode==A380X_C1_GA_TRK && i->radio_height_valid && i->radio_height_ft<100)) break;
        if(nav_mode(s)) managed_vertical_without_nav(s,i);
        cancel_approach(s,i); s->heading_managed=0; s->heading_dashes=0;
        s->lateral_mode=s->trk_fpa_mode?A380X_C1_TRACK:A380X_C1_HDG; break;
    case A380X_FCU_ALT_ROTATE: {
        /* FCOM DSC-22-FG-70-50-30 reversions to V/S / FPA: CLB / OP CLB with the FCU altitude set below the
         * aircraft, DES / OP DES with it set above, ALT* with it set out of the capture zone. */
        A380XB1Message vm=s->vertical_mode;
        double fcu, capture=fmax(150,fabs(i->vertical_speed_fpm)/60*20);
        s->selected_altitude_ft=clamp(s->selected_altitude_ft+a*(s->altitude_increment_1000?1000:100),100,49000);
        fcu=s->selected_altitude_ft;
        if(i->on_ground) break;
        if(((vm==A380X_B1_CLB || vm==A380X_B1_OP_CLB) && fcu<i->altitude_ft) ||
           ((vm==A380X_B1_DES || vm==A380X_B1_OP_DES) && fcu>i->altitude_ft) ||
           (vm==A380X_B1_ALT_STAR && !s->alt_constraint && fabs(fcu-i->altitude_ft)>capture))
            revert_vertical(s,i);
        break;
    }
    case A380X_FCU_ALT_PUSH: managed_alt_push(s,i); break;
    case A380X_FCU_ALT_PULL:
        s->vertical_guidance_selected=1;
        s->altitude_managed=0; s->gs_armed=0; s->capture_seconds=0;
        if(fabs(s->selected_altitude_ft-i->altitude_ft)<40) {
            s->held_altitude_ft=s->selected_altitude_ft; s->vertical_mode=A380X_B1_ALT;
        } else s->vertical_mode=s->selected_altitude_ft>i->altitude_ft?A380X_B1_OP_CLB:A380X_B1_OP_DES;
        break;
    case A380X_FCU_VS_ROTATE:
        if(s->vs_dashes) {
            s->selected_vs_fpm=round(i->vertical_speed_fpm/100)*100;
            s->selected_fpa_deg=round(atan2(i->vertical_speed_fpm,fmax(i->ground_speed_knots,30)*101.2686)/RAD*10)/10;
        }
        if(s->trk_fpa_mode) s->selected_fpa_deg=clamp(s->selected_fpa_deg+a*.1,-9.9,9.9);
        else s->selected_vs_fpm=clamp(s->selected_vs_fpm+a*50,-6000,6000);
        s->vs_preselect_seconds=45; s->vs_dashes=0; break;
    case A380X_FCU_VS_PUSH: break; /* Retained port behavior; full manufacturer V/S pages unavailable. */
    case A380X_FCU_VS_PULL:
        s->vertical_guidance_selected=1;
        if(s->vs_dashes) {
            s->selected_vs_fpm=round(i->vertical_speed_fpm/100)*100;
            s->selected_fpa_deg=round(atan2(i->vertical_speed_fpm,fmax(i->ground_speed_knots,30)*101.2686)/RAD*10)/10;
        }
        s->altitude_managed=0; s->gs_armed=0; s->vs_dashes=0;
        s->vertical_mode=s->trk_fpa_mode?A380X_B1_FPA:A380X_B1_VS; break;
    case A380X_FCU_ALT_HOLD:
        s->vertical_guidance_selected=1;
        s->held_altitude_ft=i->altitude_ft; s->vertical_mode=A380X_B1_ALT;
        s->altitude_managed=0; s->gs_armed=0; s->selected_vs_fpm=0; s->selected_fpa_deg=0; break;
    case A380X_FCU_AP1: case A380X_FCU_AP2: {
        int *ap=c==A380X_FCU_AP1?&s->ap1:&s->ap2;
        if(*ap) { *ap=0; if(!s->ap1 && !s->ap2) s->disconnect_seconds=5; }
        else if(can_engage(s,i)) {
            int fd_before=s->fd1 || s->fd2, ap_before=s->ap1 || s->ap2;
            /* The second AP only with LOC and G/S armed or engaged, LAND or go-around (FCOM
             * DSC-22-FG-40-20-20); otherwise the press transfers to that AP. */
            if(!s->approach_selected && !s->land.land_active && !s->land.go_around_active) { s->ap1=0; s->ap2=0; }
            /* FDs off before: HDG / TRACK and V/S / FPA; FDs on: the FD modes (a missing one is the
             * basic mode). An altitude hold mode within 250 ft of its target re-acquires (ALT*). */
            if(!fd_before || s->lateral_mode==A380X_C1_NONE) engage_hdg_current(s,i);
            if(!fd_before || !s->vertical_guidance_selected || s->vertical_mode==A380X_B1_NONE) engage_vs_current(s,i);
            /* > 40 ft: inside it ALT is the captured mode (and the FBW ALT* law divides by the error). */
            else if(!ap_before && s->vertical_mode==A380X_B1_ALT && fabs(i->altitude_ft-s->held_altitude_ft)<250 &&
                    fabs(i->altitude_ft-s->held_altitude_ft)>40 &&
                    (s->altitude_managed || fabs(s->held_altitude_ft-s->selected_altitude_ft)<50)) {
                s->vertical_mode=A380X_B1_ALT_STAR; s->capture_seconds=0;
            }
            *ap=1; s->fd1=s->fd2=1; s->pitch_integral=0; s->guidance_engaged_prev=1;
        } else { s->ap_engagement_inhibited=1; s->reversion_seconds=5; }
        break;
    }
    case A380X_FCU_FD1: s->fd1=!s->fd1; break;
    case A380X_FCU_FD2: s->fd2=!s->fd2; break;
    case A380X_FCU_ATHR:
        /* FCOM DSC-22-FG-50-30/40: ineffective in LAND / FLARE; pressed with A/THR armed or active it
         * disconnects (involuntary: thrust lock); pressed with A/THR off it arms (levers above CL) or
         * activates (active range or idle), above 100 ft RA only. */
        if(s->land.land_active) break;
        if(s->athr_armed) { lock_thrust(s,i); disconnect_athr(s,i); if(s->thrust_locked) s->throttle_command=s->thrust_lock_command; break; }
        if(i->athr_inhibited) break;   /* FBW FADEC ATHR_disabled: the pushbutton cannot engage */
        if(i->on_ground || (i->radio_height_valid && i->radio_height_ft<100)) break;
        s->athr_armed=1; s->athr_active=0; s->thrust_locked=0;
        s->athr_integral=clamp(i->throttle_ratio,0,1)-.5;
        s->throttle_command=clamp(i->throttle_ratio,0,1); break;
    case A380X_FCU_LOC: loc_pushbutton(s,i); break;
    case A380X_FCU_APPR: appr_pushbutton(s,i); break;
    case A380X_FCU_SPD_MACH:
        if(!s->mach_mode) s->selected_mach=clamp(round(s->selected_speed_knots/speed_ratio(i)*100)/100,.01,.99);
        else s->selected_speed_knots=clamp(round(s->selected_mach*speed_ratio(i)),100,399);
        s->mach_mode=!s->mach_mode; break;
    case A380X_FCU_TRK_FPA:
        s->selected_heading_deg=norm(s->selected_heading_deg+(s->trk_fpa_mode?diff(i->heading_deg,i->track_deg):diff(i->track_deg,i->heading_deg)));
        if(s->trk_fpa_mode) s->selected_vs_fpm=round(tan(s->selected_fpa_deg*RAD)*fmax(i->ground_speed_knots,30)*101.2686/100)*100;
        else s->selected_fpa_deg=round(atan2(s->selected_vs_fpm,fmax(i->ground_speed_knots,30)*101.2686)/RAD*10)/10;
        s->trk_fpa_mode=!s->trk_fpa_mode;
        if(s->lateral_mode==A380X_C1_HDG || s->lateral_mode==A380X_C1_TRACK) s->lateral_mode=s->trk_fpa_mode?A380X_C1_TRACK:A380X_C1_HDG;
        if(vs_mode(s)) s->vertical_mode=s->trk_fpa_mode?A380X_B1_FPA:A380X_B1_VS;
        break;
    case A380X_FCU_ALT_INCREMENT: s->altitude_increment_1000=!s->altitude_increment_1000; break;
    case A380X_FCU_LS1: s->ls1=!s->ls1; break;
    case A380X_FCU_LS2: s->ls2=!s->ls2; break;
    case A380X_FCU_METRIC_ALT: s->metric_alt=!s->metric_alt; break;
    case A380X_FCU_TRUE_MAG:
        s->selected_heading_deg=norm(s->selected_heading_deg+(s->true_heading?-1:1)*diff(i->true_heading_deg,i->heading_deg));
        s->true_heading=!s->true_heading; break;
    default: break;
    }
    managed_after_command(s,c);
    if (s->vertical_mode!=previous_vertical) s->pitch_integral=0;
}

void a380x_guidance_update(A380XGuidanceState *s,const A380XGuidanceInputs *i,double dt) {
    double alt_error, target_vs, capture_distance;
    int valid, was_managed;
    A380XB1Message before_capture;
    const A380XIlsInputs *ils;
    if(!s || !i || !s->initialized) return;
    if(!isfinite(dt) || dt>1) {
        if(s->ap1 || s->ap2) s->drop_reason=A380X_DROP_TIME_STEP;
        disconnect(s,1); s->athr_active=0; s->guidance_valid=0; return;
    }
    /* Freeze display/mode state on pause; simulator adapter releases controls. */
    if(dt<=0 || i->paused) { s->pitch_servo=s->roll_servo=s->land.yaw_servo=0; return; }
    /* Substep slower frames so timers use elapsed simulation time and the
     * imported filters retain their maximum 100ms integration step. */
    if(dt>.1) {
        while(dt>1e-9) { double step=fmin(dt,.1); a380x_guidance_update(s,i,step); dt-=step; }
        return;
    }
    s->simulation_seconds+=dt;
    /* The single FCU FD control affects both channels; electrical power-up
     * restores the automatic ON selection after a previous crew selection OFF. */
    if(i->powered && !s->previous_powered) s->fd1=s->fd2=1;
    s->previous_powered=i->powered;
    /* At liftoff a speed target that is not managed becomes the speed at liftoff (FCOM DSC-22-FG-60-30). */
    /* simulation_seconds>dt: a real liftoff, not the first frame of a start in flight. */
    if(!i->on_ground && s->airborne_seconds<=0 && s->simulation_seconds>dt+1e-9 && !s->speed_managed &&
       isfinite(i->ias_knots) && i->ias_knots>40)
        s->selected_speed_knots=clamp(round(i->ias_knots),100,399);
    s->airborne_seconds=i->on_ground?0:s->airborne_seconds+dt;
    if(s->source_side!=(s->ap2 && !s->ap1?1:0)) {
        s->have_previous_ils=0; a380x_fbw_laws_reset(s->fbw_laws);
    }
    s->source_side=s->ap2 && !s->ap1?1:0; ils=&i->ils[s->source_side];
    valid=airborne_valid(i) || landing_ground_valid(s,i);
    s->ap_engagement_inhibited=!can_engage(s,i);
    s->speed_preselect_seconds=decay(s->speed_preselect_seconds,dt);
    s->heading_preselect_seconds=decay(s->heading_preselect_seconds,dt);
    s->vs_preselect_seconds=decay(s->vs_preselect_seconds,dt);
    s->unavailable_seconds=decay(s->unavailable_seconds,dt); s->managed_unavailable=s->unavailable_seconds>0;
    s->reversion_seconds=decay(s->reversion_seconds,dt); s->mode_reversion=s->reversion_seconds>0;
    s->disconnect_seconds=decay(s->disconnect_seconds,dt); s->disconnect_warning=s->disconnect_seconds>0;
    s->speed_dashes=s->speed_managed && s->speed_preselect_seconds<=0;
    s->heading_dashes=(s->heading_managed || loc_mode(s)) && s->heading_preselect_seconds<=0;
    s->vs_dashes=!vs_mode(s) && s->vs_preselect_seconds<=0;
    if(!valid) { if(s->ap1 || s->ap2) s->drop_reason=A380X_DROP_FLIGHT_DATA; disconnect(s,1); }
    /* FCOM DSC-22-FG-40-30 automatic disconnection: pitch below -13 or above 25 deg, bank above 45 deg,
     * above VMO+15 kt or MMO+0.04. The FD bars disappear at the same attitudes (FDs stay engaged).
     * shortcut: no alpha-prot input, so the alpha > alpha prot + 1 deg disconnect is not modelled. */
    s->fd_bars_hidden=airborne_valid(i) && attitude_excessive(i);
    if(valid && (s->ap1 || s->ap2) && !i->on_ground) {
        if(attitude_excessive(i)) { s->drop_reason=A380X_DROP_ATTITUDE; disconnect(s,1); }
        else if(i->ias_knots>A380_VMO_KT+15 || i->mach>A380_MMO+.04) { s->drop_reason=A380X_DROP_OVERSPEED; disconnect(s,1); }
    }
    /* FDs without an AP disengage below VLS-2 kt in DES / OP DES or above VMAX+4 kt in CLB / OP CLB; the
     * A/THR reverts to SPEED / MACH (FCOM DSC-22-FG-30-40, triple click). */
    if(valid && !s->ap1 && !s->ap2 && (s->fd1 || s->fd2) &&
       (((s->vertical_mode==A380X_B1_DES || s->vertical_mode==A380X_B1_OP_DES) && vls_valid(i) && i->ias_knots<i->vls_knots-2) ||
        ((s->vertical_mode==A380X_B1_CLB || s->vertical_mode==A380X_B1_OP_CLB) && vmax_valid(i) && i->ias_knots>i->vmax_knots+4))) {
        s->fd1=s->fd2=0; s->reversion_seconds=REVERSION_S; s->mode_reversion=1;
    }
    /* FD engagement with no AP in flight: HDG / TRACK and V/S / FPA. All APs and FDs off: the modes
     * disengage (LAND keeps its own ground logic). */
    {
        int engaged=s->fd1 || s->fd2 || s->ap1 || s->ap2;
        if(engaged && !s->guidance_engaged_prev && valid) { engage_hdg_current(s,i); engage_vs_current(s,i); }
        if(!engaged && s->guidance_engaged_prev && !s->land.land_active) guidance_all_off(s,i);
        s->guidance_engaged_prev=engaged;
    }
    if(!i->powered) { s->athr_armed=0; s->loc_armed=s->gs_armed=s->approach_selected=0; }
    if(valid && nav_mode(s) && !i->managed_route_valid) managed_nav_lost(s,i);
    managed_update(s,i,valid);
    /* RWY TRK (FCOM DSC-22-FG-70-20): after takeoff with no lateral mode (NAV not engaged) at 50 ft RA, the
     * track at engagement. shortcut: RWY (runway LOC on the takeoff roll) is not modelled, the lateral
     * FMA stays blank until RWY TRK or NAV; add it with the takeoff LOC guidance. */
    if(valid && s->lateral_mode==A380X_C1_NONE && (s->fd1 || s->fd2 || s->ap1 || s->ap2) &&
       (landing_ra_valid(i)?i->radio_height_ft>=50:s->airborne_seconds>10)) {
        s->lateral_mode=A380X_C1_RWY_TRK; s->rwy_track_deg=norm(i->track_deg);
    }
    if(s->speed_managed && !i->managed_speed_valid) { s->speed_managed=0; reject_managed(s); }
    if(s->heading_managed && !i->managed_route_valid) {
        s->heading_managed=0; s->selected_heading_deg=norm(current_heading(s,i));
        s->lateral_mode=s->trk_fpa_mode?A380X_C1_TRACK:A380X_C1_HDG; reject_managed(s); s->reversion_seconds=5;
    }
    if(s->altitude_managed && (!i->managed_vertical_valid || !i->managed_route_valid)) {
        revert_vertical(s,i); reject_managed(s);
    }
    s->speed_target_knots=s->speed_managed?i->managed_speed_knots:
        (s->mach_mode?s->selected_mach*speed_ratio(i):s->selected_speed_knots);
    s->speed_target_knots=clamp(s->speed_target_knots,100,399);
    managed_speed_adjust(s,i);
    /* The window remains the crew's selection; effective guidance observes
     * the FE limits shown on the PFD. Invalid/missing limits are not invented. */
    {
        /* FCOM DSC-22-FG-50-50 / FG-60-20: the speed target is limited to VLS .. VMAX-5 kt. */
        double lower=vls_valid(i)?fmax(100,i->vls_knots):100;
        double upper=vmax_valid(i)?fmin(399,i->vmax_knots-5):399;
        if(lower<=upper) s->speed_target_knots=clamp(s->speed_target_knots,lower,upper);
    }
    s->altitude_target_ft=s->vertical_mode==A380X_B1_ALT?s->held_altitude_ft:s->selected_altitude_ft;
    if(s->altitude_managed) s->altitude_target_ft=managed_altitude_target(s,i);
    if(valid && loc_mode(s) && !ils_loc_valid(ils) && !s->land.land_active) {
        cancel_approach(s,i); s->reversion_seconds=5;
    }
    if(valid && gs_mode(s) && !ils_gs_valid(ils) && !s->land.land_active) {
        s->gs_armed=0; s->approach_selected=0; revert_vertical(s,i);
        if(s->ap1 && s->ap2) s->ap2=0;
    }
    /* LOC* capture zone (FCOM DSC-22-FG-70-90-10): deviation below 2.3 dots, track within 115 deg of the
     * course and a single-turn capture possible, or below 1.3 dot within 15 deg; converging. Single turn:
     * the lateral offset is no more than the distance a 25 deg-bank turn onto the course needs,
     * R (1 - cos intercept). Port assumption: 1 LOC dot = 1 deg (X-Plane 2.5-dot full scale). The GPS
     * pre-capture beyond 2.3 dots is not modelled. */
    if(valid && s->loc_armed && ils_loc_valid(ils)) {
        double d=fabs(ils->loc_deviation_dots), te=fabs(diff(ils->course_deg,i->track_deg));
        double dist=ils->localizer_distance_valid && ils->localizer_distance_nm>0?ils->localizer_distance_nm:ils->distance_nm;
        double v=fmax(i->ground_speed_knots,60)*1.68781, radius=v*v/(32.174*tan(25*RAD));
        int converging=!s->have_previous_ils || d<=fabs(s->previous_loc_dots)+.001;
        int single_turn=isfinite(dist) && dist>0 ? tan(d*RAD)*dist*6076.12<=radius*(1-cos(fmin(te,90)*RAD)) : d<1;
        if(converging && ((d<2.3 && te<115 && single_turn) || (d<1.3 && te<15))) {
            s->loc_armed=0; s->lateral_mode=A380X_C1_LOC_STAR; s->loc_capture_seconds=0;
        }
    }
    /* LOC*: established after more than 10 s with the deviation below 0.2 dot (FG-70-90-20). */
    if(s->lateral_mode==A380X_C1_LOC_STAR) {
        s->loc_capture_seconds+=dt;
        if(s->loc_capture_seconds>10 && fabs(ils->loc_deviation_dots)<.2) s->lateral_mode=A380X_C1_LOC;
    }
    /* G/S* capture zone (FCOM DSC-22-FG-70-90-30), with LOC* or LOC engaged: near the beam (below 0.2 dot;
     * the FCOM threshold is 0.1..0.3 with the radio altitude), or below 2 dots, converging, with a single
     * pitch change: the vertical offset is within 10 s of the closure on the beam vertical speed. Port
     * assumption: 1 G/S dot = 0.35 deg. */
    if(valid && s->gs_armed && loc_mode(s) && ils_gs_valid(ils)) {
        double d=fabs(ils->gs_deviation_dots);
        double beam_vs=-tan(ils->gs_angle_deg*RAD)*fmax(i->ground_speed_knots,30)*101.2686;
        double closure=fabs(i->vertical_speed_fpm-beam_vs);
        int converging=s->have_previous_ils && d<fabs(s->previous_gs_dots)-1e-4;
        int single=isfinite(ils->distance_nm) && ils->distance_nm>0 ?
            tan(d*.35*RAD)*ils->distance_nm*6076.12<=closure/60*10 : d<.35;
        if(d<.2 || (d<2 && converging && single)) {
            s->vertical_guidance_selected=1;
            s->gs_armed=0; s->vertical_mode=A380X_B1_GS_STAR; s->capture_seconds=0; s->altitude_managed=0;
            s->clb_armed=s->des_armed=0; s->alt_constraint=s->alt_cruise=0;
        }
    }
    /* G/S*: established after more than 15 s below 0.3 dot; G/S needs LOC engaged (FG-70-90-40). */
    if(s->vertical_mode==A380X_B1_GS_STAR) {
        s->capture_seconds+=dt;
        if(s->capture_seconds>15 && fabs(ils->gs_deviation_dots)<.3 && s->lateral_mode==A380X_C1_LOC)
            s->vertical_mode=A380X_B1_GS;
    }
    landing_modes(s,i,dt,ils,valid);
    /* FCOM DSC-22-FG-40-30: track vs runway (ILS course) above 7 deg for 5 s in LOC / LAND between 700 and
     * 200 ft RA: the AP drops, the FDs come back in HDG + V/S (TRK + FPA) with a triple click. ROLL OUT more
     * than 20 deg off (ground speed above 20 kt): AP and FDs off. */
    if(valid && ils_loc_valid(ils) && landing_ra_valid(i)) {
        double te=fabs(diff(ils->course_deg,i->track_deg));
        int band=!i->on_ground && i->radio_height_ft<=700 && i->radio_height_ft>=200 &&
            (s->lateral_mode==A380X_C1_LOC || s->land.land_active);
        s->runway_track_error_seconds=band && te>7?s->runway_track_error_seconds+dt:0;
        if(s->runway_track_error_seconds>5) {
            if(s->ap1 || s->ap2) { s->drop_reason=A380X_DROP_RUNWAY_TRACK; disconnect(s,1); }
            landing_clear(&s->land); cancel_approach(s,i); engage_hdg_current(s,i); engage_vs_current(s,i);
            s->reversion_seconds=REVERSION_S; s->runway_track_error_seconds=0;
        }
        if(s->land.rollout_active && i->ground_speed_knots>20 && te>20) {
            if(s->ap1 || s->ap2) { s->drop_reason=A380X_DROP_RUNWAY_TRACK; disconnect(s,1); }
            s->fd1=s->fd2=0; landing_exit_on_ground(s,i);
        }
    } else s->runway_track_error_seconds=0;
    /* Without LAND engaged (e.g. no APPR, no RA, LOC/GS not in track) the AP still disconnects below 100 ft. */
    if(gs_mode(s) && !s->land.land_active && i->radio_height_ft<100 && (s->ap1 || s->ap2)) {
        s->drop_reason=A380X_DROP_GS_BELOW_100; disconnect(s,1);
    }
    s->previous_loc_dots=ils->loc_deviation_dots; s->previous_gs_dots=ils->gs_deviation_dots;
    s->have_previous_ils=ils->valid;
    target_vs=s->trk_fpa_mode?tan(s->selected_fpa_deg*RAD)*fmax(i->ground_speed_knots,30)*101.2686:s->selected_vs_fpm;
    if(s->altitude_managed || s->vertical_mode==A380X_B1_SRS) target_vs=managed_vs_target(s,i);
    if(s->vertical_mode==A380X_B1_OP_CLB) target_vs=2000;
    if(s->vertical_mode==A380X_B1_OP_DES) target_vs=-1500;
    if(s->vertical_mode==A380X_B1_SRS) target_vs=2000; /* GA: arms ALT* toward a higher FCU altitude */
    alt_error=s->altitude_target_ft-i->altitude_ft;
    before_capture=s->vertical_mode; was_managed=s->altitude_managed;
    s->altitude_armed=!gs_mode(s) && s->vertical_mode!=A380X_B1_ALT && s->vertical_mode!=A380X_B1_ALT_STAR &&
        alt_error*target_vs>0;
    capture_distance=fmax(150,fabs(i->vertical_speed_fpm)/60*20);
    if(valid && s->altitude_armed && !s->cst_capture_inhibit && fabs(alt_error)<=capture_distance) {
        s->vertical_mode=A380X_B1_ALT_STAR; s->capture_seconds=0; s->altitude_armed=0;
    }
    if(s->vertical_mode==A380X_B1_ALT_STAR) {
        target_vs=clamp(alt_error*3,-1500,1500);
        /* ALT* -> ALT: within 40 ft of the target for more than 1 s (FCOM DSC-22-FG-70-30). */
        s->capture_seconds=fabs(alt_error)<40?s->capture_seconds+dt:0;
        if(s->capture_seconds>1) {
            s->held_altitude_ft=s->altitude_target_ft; s->vertical_mode=A380X_B1_ALT; s->altitude_managed=0;
        }
    }
    if(s->vertical_mode==A380X_B1_ALT) target_vs=0;
    managed_after_capture(s,i,before_capture,was_managed);
    if(gs_mode(s)) target_vs=-tan((ils->gs_angle_deg>0?ils->gs_angle_deg:3)*RAD)*fmax(i->ground_speed_knots,30)*101.2686;
    s->vs_target_fpm=clamp(target_vs,-6000,6000);
    /* An engaged AP always has a vertical mode: with none (e.g. after a takeoff without SRS) it engages
     * V/S (FPA) at the current vertical speed, as at FCOM engagement. */
    if((s->ap1 || s->ap2) && valid && !s->vertical_guidance_selected) {
        engage_vs_current(s,i); s->vs_target_fpm=clamp(s->selected_vs_fpm,-6000,6000);
    }
    {
        int law_ok=0;
        s->guidance_valid=valid && s->vertical_guidance_selected && (s->fd1 || s->fd2 || s->ap1 || s->ap2) &&
            (law_ok=a380x_fbw_laws_step(s->fbw_laws,i,s,dt));
        if(!s->guidance_valid && (s->ap1 || s->ap2)) {
            int reason=!valid?A380X_DROP_FLIGHT_DATA:!s->vertical_guidance_selected?A380X_DROP_NO_VERTICAL_MODE:
                !law_ok?A380X_DROP_LAW_OUTPUT:A380X_DROP_NO_FD_AP;
            /* With valid flight data a guidance fault no longer drops the AP at once: it keeps the
             * aircraft (neutral orders; the FBW normal law holds the flight path) and the law restarts;
             * only a fault lasting GUIDANCE_FAULT_HOLD_S disconnects (AP OFF), with its reason. */
            s->guidance_fault_seconds+=dt;
            if(!valid || s->guidance_fault_seconds>=GUIDANCE_FAULT_HOLD_S) { s->drop_reason=reason; disconnect(s,1); }
            else s->drop_reason=reason;
        } else if(s->guidance_valid) s->guidance_fault_seconds=0;
    }
    if(!s->guidance_valid) {
        s->fd_pitch_error_deg=s->fd_roll_error_deg=0; s->pitch_servo=s->roll_servo=0;
        s->pitch_integral=0; a380x_fbw_laws_reset(s->fbw_laws);
    } else if(s->ap1 || s->ap2) {
        /* X-Plane actuator adapter, downstream of FBW attitude commands.
         * Anti-windup, bounded gains; these require in-simulator tuning. */
        double error=s->pitch_command_deg-i->pitch_deg;
        s->pitch_integral=clamp(s->pitch_integral+error*dt*.0005,-.35,.35);
        s->pitch_servo=clamp(error*.2-i->pitch_rate_deg_s*.2+s->pitch_integral,-1,1);
        s->roll_servo=clamp((s->roll_command_deg-i->roll_deg)*.035-i->roll_rate_deg_s*.025,-1,1);
    } else { s->pitch_servo=s->roll_servo=0; s->pitch_integral=0; }
    landing_actuators(s,i,dt);
    {
        int levers_valid=lever_inputs_valid(i), at_takeoff=takeoff_detent(i);
        /* IAS trend for the speed regulator (1 s lag) */
        if(isfinite(i->ias_knots) && isfinite(s->ias_prev) && s->ias_prev>0)
            s->ias_rate+=(clamp((i->ias_knots-s->ias_prev)/dt,-10,10)-s->ias_rate)*fmin(1,dt);
        s->ias_prev=isfinite(i->ias_knots)?i->ias_knots:0;
        /* A/THR consumes ADR speed data. An independent IR/heading/navigation
         * failure invalidates AP/FD guidance without invalidating this loop. */
        int athr_valid=i->powered && !i->paused && !i->on_ground && i->athr_speed_valid &&
            isfinite(i->ias_knots) && i->ias_knots>40 && isfinite(i->mach);
        int alpha_floor=i->alpha_floor_valid && i->alpha_floor_request;
        double lever=levers_valid?max_lever(i):0;
        int all_idle=levers_valid && lever<=i->idle_detent_ratio;
        int idle_entry=all_idle && !s->all_levers_idle;
        int inner_reverse=levers_valid && i->reverse_selected[1] && i->reverse_selected[2];
        if(!alpha_floor) s->alpha_floor_inhibited=0;
        if(i->athr_inhibited) s->athr_armed=s->athr_active=s->alpha_floor_latched=0;
        /* FCOM DSC-22-FG-50-40: A/THR preconditions lost in flight = involuntary disconnect, thrust lock. */
        if(s->athr_armed && i->powered && !i->paused && !i->on_ground && !i->athr_speed_valid) {
            lock_thrust(s,i); disconnect_athr(s,i);
        }
        /* THRUST LOCK holds the pre-disconnect thrust until a lever moves (or power loss / A/THR re-armed). */
        if(s->thrust_locked) {
            int n, moved=!levers_valid || !i->powered || s->athr_armed;
            for(n=0;n<4 && !moved;n++) moved=fabs(i->throttle_lever_ratio[n]-s->thrust_lock_levers[n])>i->detent_tolerance_ratio;
            if(moved) s->thrust_locked=0;
        }
        if(i->powered && i->on_ground && at_takeoff && !s->takeoff_detent_active && !i->athr_inhibited) {
            s->athr_armed=1;
            s->athr_integral=clamp(i->throttle_ratio,0,1)-.5;
        }
        s->takeoff_detent_active=at_takeoff;
        if(athr_valid && alpha_floor && !s->alpha_floor_inhibited && !i->athr_inhibited) {
            s->alpha_floor_latched=1; s->athr_armed=1;
        }
        /* Moving all handles to IDLE disconnects. An unchanged ground IDLE
         * position still permits manual arming before takeoff. A qualified
         * alpha-floor demand owns its handle-position override; instinctive
         * disconnect always has priority. */
        if(!i->powered || ((!alpha_floor || s->alpha_floor_inhibited) && (idle_entry || inner_reverse))) {
            s->athr_armed=s->alpha_floor_latched=0;
        }
        s->all_levers_idle=all_idle;
        s->athr_active=s->athr_armed && athr_valid && (s->alpha_floor_latched ||
            (levers_valid && !all_idle && !inner_reverse && athr_lever_range(i,lever)));
        s->thrust_mode=A380X_A1A2_NONE;
        if(s->athr_active) {
            double speed_error=s->speed_target_knots-i->ias_knots;
            if(s->alpha_floor_latched) {
                s->throttle_command=1;
                s->thrust_mode=alpha_floor?A380X_A1A2_A_FLOOR:A380X_A1A2_TOGA_LK;
            } else {
                /* Existing native actuator approximation: CL permits .88 normalized
                 * engine command, reduced proportionally below the CL pilot detent.
                 * This is not a FADEC/N1 thrust-limit computation. */
                double throttle, ceiling=clamp(lever/i->cl_detent_ratio*.88,0,.88);
                int lever_below_cl=ceiling<.879;
                if(i->athr_ceiling_valid && isfinite(i->athr_ceiling)) {
                    /* FADEC N1 of the lever (thrust-lever module); THR LVR below the CL detent. */
                    ceiling=clamp(i->athr_ceiling,0,1);
                    lever_below_cl=lever<i->cl_detent_ratio-i->detent_tolerance_ratio;
                }
                /* A/THR LIMITED (FCOM DSC-22-FG-50-30): all levers below CL, the thrust follows the levers. */
                if(lever_below_cl) {
                    throttle=ceiling; s->thrust_mode=A380X_A1A2_THR_LVR;
                } else if(s->guidance_valid && managed_thrust_kind(s)==1) {
                    throttle=ceiling; s->thrust_mode=A380X_A1A2_THR_CLB;
                    /* NADP (FCOM DSC-22-FMS-10-50-40): from THR RED to NOISE END the climb thrust is limited to the
                     * noise N1, then ramps to climb thrust at 0.2 %N1/s. shortcut: noise N1 as a fraction of a
                     * nominal 92 %N1 climb rating (no FADEC N1 target), until the FADEC N1 command is ported. */
                    if(i->noise_end_ft>0 && i->noise_n1_pct>0 && !i->on_ground && i->altitude_ft>=i->thr_red_alt_ft) {
                        double lim=clamp(i->noise_n1_pct/92.0,0.4,1.0);
                        if(!(s->noise_limit>0) || i->altitude_ft<i->noise_end_ft) s->noise_limit=lim;
                        else s->noise_limit=fmin(1.0,s->noise_limit+0.002/0.92*dt);
                        if(s->noise_limit<1.0) { throttle=ceiling*s->noise_limit; s->thrust_mode=A380X_A1A2_THR_NOISE; }
                    } else s->noise_limit=0;
                } else if(s->guidance_valid && managed_thrust_kind(s)==2) {
                    throttle=.04; s->thrust_mode=A380X_A1A2_THR_IDLE;
                } else {
                    /* Port speed regulator (needs in-sim tuning). Bumpless entry from THR CLB / THR IDLE:
                     * the integrator starts at the current engine command. */
                    double demand, trend=-.25*s->ias_rate;   /* speed-trend anticipation, kt/s */
                    if(!s->athr_speed_prev) s->athr_integral=clamp(s->throttle_command-.5-speed_error*.04-trend,-.48,.48);
                    demand=.5+s->athr_integral+speed_error*.04+trend;
                    if((demand<ceiling || speed_error<0) && (demand>0 || speed_error>0))
                        s->athr_integral=clamp(s->athr_integral+speed_error*.003*dt,-.48,.48);
                    throttle=demand;
                    s->thrust_mode=speed_is_mach(s,i)?A380X_A1A2_MACH:A380X_A1A2_SPEED;
                }
                s->athr_speed_prev=s->thrust_mode==A380X_A1A2_SPEED || s->thrust_mode==A380X_A1A2_MACH;
                s->throttle_command=fmin(ceiling,s->throttle_command+
                    clamp(clamp(throttle,0,ceiling)-s->throttle_command,-.12*dt,.12*dt));
            }
        } else {
            s->throttle_command=s->thrust_locked?s->thrust_lock_command:
                isfinite(i->throttle_ratio)?clamp(i->throttle_ratio,0,1):0;
            s->thrust_mode=manual_thrust_mode(i);
            s->athr_speed_prev=0;
        }
        landing_athr(s,i,dt);
        /* FMA line 3, column 1 (FCOM DSC-22-FG-50-30/40): THR LK; LVR CLB with A/THR LIMITED or, armed
         * above CL, at the thrust-reduction altitude; LVR ASYM with one lever at CL and another not. */
        {
            int n, at_cl=0;
            for(n=0;n<4 && levers_valid;n++) at_cl+=fabs(i->throttle_lever_ratio[n]-i->cl_detent_ratio)<=i->detent_tolerance_ratio;
            s->a3_message=s->thrust_locked?A380X_A3_THR_LK:
                s->athr_active && s->thrust_mode==A380X_A1A2_THR_LVR?A380X_A3_LVR_CLB:
                s->athr_armed && !s->athr_active && !i->on_ground && levers_valid && lever>i->cl_detent_ratio+i->detent_tolerance_ratio &&
                    i->thr_red_alt_ft>0 && i->altitude_ft>=i->thr_red_alt_ft?A380X_A3_LVR_CLB:
                (s->athr_armed || s->athr_active) && at_cl>0 && at_cl<4?A380X_A3_LVR_ASYM:A380X_A3_NONE;
        }
    }
    s->disconnect_warning=s->disconnect_seconds>0;
}
