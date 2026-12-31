#!/usr/bin/env python3
"""Deterministic live-data patch of the reused native ECAM SD bundle (sd.html).

The SD renderer is FlyByWire's own React SD pages plus the xp-kit "SDv2" FSComponent pages,
compiled into one minified sd.html. Its SimVar shim (`Ol`) only knows ~25 X-Plane datarefs, so
nearly every FBW variable is "missing" and the pages draw amber XX. The JS build workspace no
longer exists, so this tool makes small, anchored source edits to the verified bundle instead
(docs/SD_PAGES.md, "Bundle patch"):

1. prelude: helpers that read `frame.vars[<exact FBW name>]` (or its upper-case form) and decode
   the FBW raw ARINC 429 encoding (float32 bits + SSM * 2^32, fbw-sdk Arinc429Word);
2. `Ol` (GetSimVarValue / useSimVar shim): the exact FBW name published by the native side wins,
   the existing X-Plane mappings stay as the fallback;
3. `I` (useArinc429Var shim): a directly published word is decoded with its real SSM; the old
   "defined == normal operation" path remains for the legacy mappings;
4. `lf` (SDv2 bus bridge): every `ev:<topic>` frame var is sent on the FSComponent bus, after the
   legacy events; the F/CTL info-valid subjects (FBW: always true, xp-kit: false = "X") follow
   `ev:fctlInfoValid`; the SDv2 ARINC subject shim decodes raw words;
5. the native CRUISE page shows FU, FU TOTAL, LDG ELEVN and cabin zone temperatures from the
   FBW variables (FBW CruisePage rounding);
6. the xp-kit placeholder footer (amber "XX / AMBER: SYSTEM DATA INCOMPLETE" / "FULL FWS NOT
   AVAILABLE", which made every page look inoperative) is replaced by FBW's SDv2 PermanentData
   area (TAT/SAT/ISA, G LOAD, UTC clock, GW/GWCG/FOB) at FBW's coordinates.

Version 2 adds one edit on top (marker SLIDES_MARKER, applied to a v1-patched or an original
bundle): FBW's DOOR page passes "LIGHT BEACON ON" to every CabinDoor as a TODO proxy for "slide
armed". Each door now prefers the native per-door state "L:A380X_SLIDE_ARMED:<interactive point>"
published from the EFB (docs/EFB_DEVELOPMENT.md); without it the FBW proxy stays in effect.

Version 3 (marker MAILBOX_MARKER, user sim check 2026-11-23: the lower quarter of every SD page was
empty) draws FBW's SDv2 AtcMailbox below the PermanentData area: the 13 % / auto / 18 % column
frame from y 768 with RECALL, CLOSE and PRINT buttons (FBW .mfd-button colours). As in FBW the
buttons do nothing; the yellow X in FBW screenshots is its mouse cursor, not part of the page.

Version 4 (marker ENGINE_MARKER, docs/ENGINE_BEHAVIOUR.md): FBW's ENGINE page shows one vibration three
times and a nacelle temperature that always is 240 C. Each engine now shows its own N2 and N3 vibration
and its own nacelle temperature ("L:A380X_ENGINE_..."); without them FBW's values stay.

Version 5 (marker SWITCHES_MARKER, docs/SWITCH_EFFECTS.md; version 4 is the ENGINE page's) fills constants of FBW's pages
that a switch or a failure of ours moves: the FUEL page's JETTISON ("L:A380X_FUEL_JETTISON"; FBW: false, TODO), the COND
page's cargo SMOKE texts, one in each hold ("L:A380X_CARGO_SMOKE_FWD", "_AFT", "_BULK"; FBW: two, always hidden, the second on
the wall between the aft and the bulk hold), the cabin air extract
valve of the CAB PRESS page (FBW's own variable, its COND page reads it already) and the avionics overboard valve of both
pages ("L:A380X_AVNCS_OVBD_VALVE_OPEN", partly open; FBW: always closed).
The CRUISE page's AIR part becomes FBW's: the same cabin as on CAB PRESS (it was X-Plane's), AUTO, the V/S gauge in MAN, the
temperatures of cockpit and holds and the fuselage.
It also makes FBW's class "hide" work: DeltaP.tsx writes it in lower case, which only a page without a doctype takes for
"Hide"; here an amber XX lay over the pressure on the CAB PRESS page all the time.

Every anchor must occur exactly once in a known input; the result is marked so that a second
run is a byte-identical no-op. Unknown bundles are rejected, never patched heuristically.
"""
import argparse
import hashlib
from pathlib import Path

MARKER = '/*A380X-SD-LIVE-DATA v1*/'
SLIDES_MARKER = '/*A380X-SD-SLIDES v1*/'
MAILBOX_MARKER = '/*A380X-SD-MAILBOX v1*/'
ENGINE_MARKER = '/*A380X-SD-ENGINE v1*/'
SWITCHES_MARKER = '/*A380X-SD-SWITCHES v1*/'
VERSION = 5
# sd.html as shipped by the verified seven-view xp-kit build (sd-source-manifest bundle a80da77a).
KNOWN_INPUT_SHA256 = {
    '369149262b09e84929be720859b808404cb1e30eea109f85ac62c81b233e578c',
}
SIGNATURE = 'window.__a380Sd={apply:hc}'

PRELUDE = MARKER + (
    'var __a380U=new Uint32Array(1),__a380F=new Float32Array(__a380U.buffer);'
    # Exact FBW name (or upper-case variant) published by the native side, finite numbers only.
    'function __a380Raw(f,n){let v=f&&f.vars;if(!v||typeof n!="string")return;let r=v[n];'
    'if(typeof r!="number"||!Number.isFinite(r)){r=v[n.toUpperCase()];'
    'if(typeof r!="number"||!Number.isFinite(r))return}return r}'
    # fbw-sdk Arinc429Word semantics: value = float32(low 32 bits), ssm = bits 32..33.
    'function __a380Word(r){r=typeof r=="number"&&Number.isFinite(r)?r:0;'
    '__a380U[0]=(r&4294967295)>>>0;let v=__a380F[0],s=Math.trunc(r/4294967296)&3,k=s===3||s===2;'
    'return{value:v,ssm:s,rawWord:r,isNormalOperation:()=>s===3,isFailureWarning:()=>s===0,'
    'isNoComputedData:()=>s===1,isFunctionalTest:()=>s===2,isInvalid:()=>!k,valueOr:d=>k?v:d,'
    'bitValue:b=>((v>>(b-1))&1)!==0,bitValueOr:(b,d)=>k?((v>>(b-1))&1)!==0:d}}'
    # CRUISE helpers (FBW CruisePage: FU rounded to 50 kg, LDG ELEV to 50 ft, zone min..max).
    'function __a380Fu(f,i){let v=__a380Raw(f,"L:A32NX_FUEL_USED:"+(i+1));'
    'return v===void 0?void 0:Math.round(v/50)*50}'
    'function __a380FuTot(f){let t=0;for(let i=0;i<4;i++){let v=__a380Fu(f,i);if(v===void 0)return;t+=v}return t}'
    'function __a380Ldg(f){for(let n of["L:A32NX_FM1_LANDING_ELEVATION","L:A32NX_FM2_LANDING_ELEVATION"]){'
    'let r=__a380Raw(f,n);if(r!==void 0){let w=__a380Word(r);if(w.isNormalOperation())return Math.round(w.value/50)*50}}}'
    'function __a380Zone(f,p,c){let a,b;for(let i=1;i<=c;i++){let v=__a380Raw(f,p+i+"_TEMP");'
    'if(v===void 0)return"XX TO XX";a=a===void 0?v:Math.min(a,v);b=b===void 0?v:Math.max(b,v)}'
    'return Math.round(a)+" TO "+Math.round(b)}'
)

# FBW SDv2 PermanentData (StatusArea.tsx), same coordinates and classes; replaces the xp-kit
# placeholder footer (amber "SYSTEM DATA INCOMPLETE" / "FULL FWS NOT AVAILABLE" banner).
PERMANENT_DATA = (
    'function __a380W(f,n){let r=__a380Raw(f,n);return __a380Word(r===void 0?0:r)}'
    'function __a380Pfx(v){return v>=0?"+":""}'
    'function __a380Perm(e){let h=m.createElement,T=(x,y,c,...k)=>h("text",{x,y,className:c},...k),'
    'ok=w=>w.isNormalOperation(),'
    't=__a380W(e,"L:A32NX_ADIRS_ADR_1_TOTAL_AIR_TEMPERATURE"),s=__a380W(e,"L:A32NX_ADIRS_ADR_1_STATIC_AIR_TEMPERATURE"),'
    'z=__a380W(e,"L:A32NX_ADIRS_ADR_1_ALTITUDE"),fl=__a380W(e,"L:A32NX_FCU_EFIS_L_DISCRETE_WORD_2"),'
    'fr=__a380W(e,"L:A32NX_FCU_EFIS_R_DISCRETE_WORD_2"),g=__a380W(e,"L:A32NX_ADIRS_IR_1_BODY_NORMAL_ACC"),'
    'fq=__a380W(e,"L:A32NX_FQMS_TOTAL_FUEL_ON_BOARD"),gw=__a380W(e,"L:A32NX_FQMS_GROSS_WEIGHT"),'
    'cg=__a380W(e,"L:A32NX_FQMS_CENTER_OF_GRAVITY_MAC"),'
    'isa=s.valueOr(0)+Math.min(36089,z.valueOr(0))/500-15,'
    'isaV=(fl.bitValueOr(11,!0)||fr.bitValueOr(11,!0))&&ok(z)&&ok(s),'
    'gV=ok(g)&&(g.value<.7||g.value>1.4),zt=xe(e,"sim/time/zulu_time_sec"),'
    'p=v=>String(v).padStart(2,"0"),hh=zt===void 0?0:Math.floor(zt/3600),mi=zt===void 0?0:Math.floor(zt%3600/60),'
    'ss=zt===void 0?0:Math.floor(zt-hh*3600-mi*60),'
    'wt=(w,c)=>ok(w)?(Math.round(w.value/100)*100).toFixed(0):c&&w.isNoComputedData()?"--\\xa0\\xa0":"XX\\xa0\\xa0",'
    'wc=(w,c)=>"F27 "+(ok(w)?"Green":c&&w.isNoComputedData()?"Cyan":"Amber")+" EndAlign",'
    'tc=w=>"F25 EndAlign "+(ok(w)?"Green":"Amber"),tt=w=>ok(w)?__a380Pfx(w.value)+w.value.toFixed(0):"XX";'
    'return h("svg",{viewBox:"0 0 768 1024",className:"sd-overlay"},'
    'h("path",{className:"SW4 White StrokeRound",d:"M 7,667 l 754,0"}),h("path",{className:"SW4 White",d:"M 0,765 l 768,0"}),'
    'h("path",{className:"SW4 White StrokeRound",d:"M 257,667 l 0,92"}),h("path",{className:"SW4 White StrokeRound",d:"M 512,667 l 0,92"}),'
    'T(34,696,"F26 White LS1","TAT"),T(158,696,tc(t),tt(t)),T(185,696,"F26 Cyan","\\xB0C"),'
    'T(34,725,"F26 White LS1","SAT"),T(158,725,tc(s),tt(s)),T(185,725,"F26 Cyan","\\xB0C"),'
    'isaV&&h("g",null,T(34,754,"F26 White LS1","ISA"),T(158,754,"F25 Green EndAlign",__a380Pfx(isa)+isa.toFixed(0)),'
    'T(185,754,"F26 Cyan","\\xB0C")),'
    'gV&&h("g",null,T(296,702,"F27 Amber","G LOAD"),T(410,702,"F27 Amber",__a380Pfx(g.value)+g.value.toFixed(1))),'
    'zt!==void 0&&h("g",null,T(296,730,"F29 Green LS-1",p(hh)+":"+p(mi)+":"),T(394,730,"F26 Green",p(ss)),'
    'T(434,729,"F22 Green","GPS")),'
    'T(529,696,"F25 White","GW"),T(529,724,"F25 White","GWCG"),T(529,752,"F25 White","FOB"),'
    'T(705,696,wc(gw,1),wt(gw,1)),'
    'T(705,724,wc(cg,1),ok(cg)?cg.value.toFixed(1):cg.isNoComputedData()?"--\\xa0\\xa0":"XX\\xa0\\xa0"),'
    'T(705,752,wc(fq,0),wt(fq,0)),T(711,696,"F22 Cyan","KG"),T(711,724,"F22 Cyan","%"),T(711,752,"F22 Cyan","KG"))}'
)
# The complete xp-kit footer element inside u2 (its "XX / AMBER" text made every page look inoperative).
FOOTER = (
    'm.createElement("svg",{viewBox:"0 0 768 1024",className:"sd-overlay"},m.createElement("rect",{x:"0",y:"820",'
    'width:"768",height:"204",fill:"black"}),m.createElement("path",{d:"M0 864H768 M0 946H768 M254 864V946 M510 864V946",'
    'className:"White SW2"}),m.createElement("text",{x:"15",y:"848",className:"F20 Amber"},e.page===15?"":e.page===14?'
    '"FULL FWS NOT AVAILABLE":"XX / AMBER: SYSTEM DATA INCOMPLETE"),m.createElement("text",{x:"14",y:"895",'
    'className:"F23 White"},"TAT"),m.createElement("text",{x:"232",y:"895",className:"F25 EndAlign Green"},ls(l),'
    '"\\xB0C"),m.createElement("text",{x:"14",y:"931",className:"F23 White"},"SAT"),m.createElement("text",{x:"232",'
    'y:"931",className:"F25 EndAlign Green"},ls(r),"\\xB0C"),m.createElement("text",{x:"272",y:"895",'
    'className:"F23 White"},"FOB"),m.createElement("text",{x:"493",y:"931",className:"F25 EndAlign Green"},ls(o),"KG"),'
    'm.createElement("text",{x:"527",y:"895",className:"F23 White"},"GW"),m.createElement("text",{x:"749",y:"931",'
    'className:"F25 EndAlign Green"},ls(i),"KG"),m.createElement("text",{x:"16",y:"984",className:"F20 Cyan"},a2[e.page],'
    '" \\xB7 AIRCRAFT LIVE INPUTS"))'
)

EVENT_BRIDGE = (
    'var __a380FctlValid=te(!1);'
    'function __a380Ev(f){let v=f&&f.vars;if(!v)return;let g=v["ev:fctlInfoValid"];'
    '__a380FctlValid.set(g===!0||g===1);for(let k in v){if(k.slice(0,3)!=="ev:")continue;let x=v[k];'
    'if(typeof x=="boolean"||typeof x=="number"&&Number.isFinite(x))T0.send(k.slice(3),x,!1,!0)}}'
)

# (anchor, replacement, expected count) - applied in order on the original bundle.
EDITS = (
    ('function xe(e,t,n){', PRELUDE + 'function xe(e,t,n){', 1),
    ('function Ol(e,t){let n=e.toUpperCase(),',
     'function Ol(e,t){let __d=__a380Raw(t,e);if(__d!==void 0)return __d;let n=e.toUpperCase(),', 1),
    ('function I(e){let t=Fl(),n=(0,de.useContext)(mr),s=Ol(e,t),r=s!==void 0;return r||n?.missing.add(e),{value:s??0,',
     'function I(e){let t=Fl(),n=(0,de.useContext)(mr),__w=__a380Raw(t,e);if(__w!==void 0)return __a380Word(__w);'
     'let s=Ol(e,t),r=s!==void 0;return r||n?.missing.add(e),{value:s??0,', 1),
    ('s=r?.handle(l=>n.set(f0(l)))', 's=r?.handle(l=>n.set(__a380Word(l)))', 1),
    ('this.infoAvailable=te(!1)', 'this.infoAvailable=__a380FctlValid', 4),
    ('this.positionInfoValid=te(!1)', 'this.positionInfoValid=__a380FctlValid', 1),
    ('this.deflectionInfoValid=te(!1)', 'this.deflectionInfoValid=__a380FctlValid', 4),
    ('var T0=new Mp(', EVENT_BRIDGE + 'var T0=new Mp(', 1),
    ('function lf(e){nf.set(e.page===11),',
     'function lf(e){__a380LfBase(e),__a380Ev(e)}function __a380LfBase(e){nf.set(e.page===11),', 1),
    ('m.createElement("text",{x:n,y:"227",className:"F29 EndAlign Amber"},"XX")',
     'm.createElement("text",{x:n,y:"227",className:"F29 EndAlign "+(__a380Fu(e,s)===void 0?"Amber":"Green")},'
     'ls(__a380Fu(e,s)))', 1),
    ('m.createElement("text",{x:"383",y:"270",className:"F29 Amber MiddleAlign"},"XX")',
     'm.createElement("text",{x:"383",y:"270",className:(__a380FuTot(e)===void 0?"F29 Amber":"F29 Green")+'
     '" MiddleAlign"},ls(__a380FuTot(e)))', 1),
    ('m.createElement("text",{x:"653",y:"359",className:"F29 Amber EndAlign"},"XX")',
     'm.createElement("text",{x:"653",y:"359",className:(__a380Ldg(e)===void 0?"F29 Amber":"F29 Green")+'
     '" EndAlign"},ls(__a380Ldg(e)))', 1),
    ('m.createElement("text",{x:"175",y:"500",className:"F25 Amber"},"XX TO XX")',
     'm.createElement("text",{x:"175",y:"500",className:__a380Zone(e,"L:A32NX_COND_UPPER_DECK_",7)==="XX TO XX"'
     '?"F25 Amber":"F25 Green"},__a380Zone(e,"L:A32NX_COND_UPPER_DECK_",7))', 1),
    ('m.createElement("text",{x:"175",y:"575",className:"F25 Amber"},"XX TO XX")',
     'm.createElement("text",{x:"175",y:"575",className:__a380Zone(e,"L:A32NX_COND_MAIN_DECK_",8)==="XX TO XX"'
     '?"F25 Amber":"F25 Green"},__a380Zone(e,"L:A32NX_COND_MAIN_DECK_",8))', 1),
    (FOOTER, '__a380Perm(e)', 1),
    ('function u2(){', PERMANENT_DATA + 'function u2(){', 1),
)
# Version 2: per-door escape-slide state for the DOOR page (CabinDoor `IL`). `d` is the bundle's
# useSimVar shim, `Fl` its frame hook and `Ol` the patched name lookup (exact FBW / native names).
SLIDES_EDITS = (
    ('let[a]=d(`INTERACTIVE POINT OPEN:${s}`,"percent",1e3),u=a>20,E=!u&&o,',
     SLIDES_MARKER + 'let[a]=d(`INTERACTIVE POINT OPEN:${s}`,"percent",1e3),__sv=Ol(`L:A380X_SLIDE_ARMED:${s}`,Fl()),'
     'u=a>20,E=!u&&(__sv===void 0?o:__sv!==0),', 1),
)
SLIDES_ANCHORS = (SLIDES_MARKER, '__sv=Ol(`L:A380X_SLIDE_ARMED:${s}`,Fl())', 'E=!u&&(__sv===void 0?o:__sv!==0)')
# Version 3: FBW SDv2 AtcMailbox (AtcMailbox.tsx + style.scss), inside the PermanentData overlay.
MAILBOX = (
    'function __a380Mail(h){' + MAILBOX_MARKER + 'let B=(x,y,w,l,r)=>h("g",null,h("rect",{x,y,width:w,height:50,'
    'fill:"#272525",stroke:"#c4c6cf",strokeWidth:2}),h("text",{x:r?x+w-12:x+w/2,y:y+33,className:"F22 White",'
    'textAnchor:r?"end":"middle"},l));return h("g",null,'
    'h("path",{className:"SW2 White",d:"M 100,768 l 0,256 M 630,768 l 0,256 M 100,996 l 530,0 M 365,996 l 0,28"}),'
    'B(1,973,98,"RECALL",0),B(631,769,136,"CLOSE",1),B(631,973,136,"PRINT",1))}'
)
MAILBOX_EDITS = (
    ('function __a380Perm(e){', MAILBOX + 'function __a380Perm(e){', 1),
    ('T(711,752,"F22 Cyan","KG"))}', 'T(711,752,"F22 Cyan","KG"),__a380Mail(h))}', 1),
)
MAILBOX_ANCHORS = (MAILBOX_MARKER, 'function __a380Mail(h){', '__a380Mail(h))}')
# Version 4: the engine column (EngineColumn) of the ENGINE page. `N` is its vibration, `L` and `T` the N2 and N3 lines.
ENGINE_EDITS = (
    ('[N]=d(`TURB ENG VIBRATION:${n}`,"number",100),L=N,T=N,',
     ENGINE_MARKER + '[N]=d(`TURB ENG VIBRATION:${n}`,"number",100),__ef=Fl(),L=Ol(`L:A380X_ENGINE_VIB_N2:${n}`,__ef)??N,'
     'T=Ol(`L:A380X_ENGINE_VIB_N3:${n}`,__ef)??N,', 1),
    ('(Rc,{x:e,y:t+536,engine:n,active:c,value:240})',
     '(Rc,{x:e,y:t+536,engine:n,active:c,value:Ol(`L:A380X_ENGINE_NACELLE_TEMP:${n}`,__ef)??240})', 1),
)
ENGINE_ANCHORS = (ENGINE_MARKER, 'L=Ol(`L:A380X_ENGINE_VIB_N2:${n}`,__ef)??N', 'T=Ol(`L:A380X_ENGINE_VIB_N3:${n}`,__ef)??N',
                  'value:Ol(`L:A380X_ENGINE_NACELLE_TEMP:${n}`,__ef)??240}')
# Version 5: constants of the FUEL page (Fuel.tsx isJettisonActive) and of the COND page (CondCargo.tsx).
# The AIR part of the native CRUISE page: its cabin came straight from X-Plane, so it showed another one than CAB PRESS as
# soon as a CABIN PRESS switch was used or FBW's systems ran, and neither the cockpit nor the cargo temperature was there.
CRUISE_AIR_OLD = (
    'm.createElement("text",{x:"15",y:"332",className:"F29 White TextUnderline"},"AIR"),'
    'm.createElement("text",{x:"470",y:"355",className:"F26 White MiddleAlign"},"LDG ELEVN"),'
    'm.createElement("text",{x:"653",y:"359",className:(__a380Ldg(e)===void 0?"F29 Amber":"F29 Green")+" EndAlign"},'
    'ls(__a380Ldg(e))),'
    'm.createElement("text",{x:"658",y:"359",className:"F22 Cyan"},"FT"),'
    'm.createElement("text",{x:"225",y:"419",className:"F26 White MiddleAlign"},"DELTA P"),'
    'm.createElement("text",{x:"344",y:"419",className:"F29 Green EndAlign"},'
    'ls(t("pressurization/indicators/pressure_diffential_psi"),1)),'
    'm.createElement("text",{x:"350",y:"419",className:"F22 Cyan"},"PSI"),'
    'm.createElement("text",{x:"505",y:"450",className:"F26 White"},"CAB V/S"),'
    'm.createElement("text",{x:"650",y:"483",className:"F29 Green EndAlign"},ls(t("pressurization/indicators/cabin_vvi_fpm"))),'
    'm.createElement("text",{x:"655",y:"483",className:"F22 Cyan"},"FT/MIN"),'
    'm.createElement("text",{x:"505",y:"535",className:"F26 White"},"CAB ALT"),'
    'm.createElement("text",{x:"650",y:"569",className:"F29 Green EndAlign"},ls(t("pressurization/indicators/cabin_altitude_ft"))),'
    'm.createElement("text",{x:"655",y:"569",className:"F22 Cyan"},"FT"),'
    'm.createElement("path",{d:"M40 520L80 460H385V600H95L40 555Z M110 460V600 M110 530H385",className:"White NoFill SW2"}),'
    'm.createElement("text",{x:"175",y:"500",className:__a380Zone(e,"L:A32NX_COND_UPPER_DECK_",'
    '7)==="XX TO XX"?"F25 Amber":"F25 Green"},__a380Zone(e,"L:A32NX_COND_UPPER_DECK_",7)),'
    'm.createElement("text",{x:"175",y:"575",className:__a380Zone(e,"L:A32NX_COND_MAIN_DECK_",'
    '8)==="XX TO XX"?"F25 Amber":"F25 Green"},__a380Zone(e,"L:A32NX_COND_MAIN_DECK_",8)),'
    'm.createElement("text",{x:"48",y:"490",className:"F22 Cyan"},"\\xB0C")'
)
# FBW's CruisePressure.tsx, CruiseCond.tsx and A380Cruise.tsx, same coordinates and classes: `X` and `_` are the bundle's gauge
# parts. FBW lets the needle of the V/S gauge stop at +2.25 also when the cabin descends faster than that; here at -2.25.
CRUISE_AIR = (
    'function __a380Air(e){let h=m.createElement,T=(x,y,c,...k)=>h("text",{x,y,className:c},...k),'
    'P=(d,c)=>h("path",{d,className:c||"White SW4 NoFill LineRound"}),R=n=>__a380Raw(e,n),'
    'aa=R("L:A32NX_OVHD_PRESS_MAN_ALTITUDE_PB_IS_AUTO")!==0,av=R("L:A32NX_OVHD_PRESS_MAN_VS_CTL_PB_IS_AUTO")!==0,mn=!aa||!av,'
    'b=[1,2,3,4].find(i=>__a380W(e,"L:A32NX_COND_CPIOM_B"+i+"_CPCS_DISCRETE_WORD").isNormalOperation())||0,'
    'C=w=>{let v=__a380W(e,"L:A32NX_PRESS_CABIN_"+w+"_B"+b);return v.isNormalOperation()?v.value:R("L:A32NX_PRESS_MAN_CABIN_"+w)},'
    'ft=C("ALTITUDE"),vs=C("VS"),dp=C("DELTA_PRESSURE"),ld=__a380Ldg(e),r5=v=>Math.round(v/50)*50||0,'
    'N=(x,y,v,f,c)=>T(x,y,"F29 EndAlign "+(v===void 0?"Amber":c||"Green"),v===void 0?"XX":f(v)),'
    'dg=v=>String(Math.round(v)||0),d1=dp===void 0?0:((Math.round(dp*10)/10)||0).toFixed(1).split("."),'
    'z=(y,p,c)=>{let[a,o]=__a380Zone(e,p,c).split(" TO "),g="F29 EndAlign "+(a==="XX"?"Amber":"Green");'
    'return h("g",null,T(210,y,g,a),T(239,y,"F24 White LS2","TO"),T(340,y,g,o))},'
    'G=(v,a,o,i)=>h(_,{key:i?"i":v,value:v,x:555,y:465,min:-2,max:2,radius:50,startAngle:180,endAngle:0,'
    'className:i?"GaugeIndicator":"GaugeText",indicator:!!i,showValue:a!==void 0,textNudgeX:a,textNudgeY:o});'
    'return h("g",null,T(18,330,"F29 White TextUnderline","AIR"),'
    # the fuselage
    'h("g",{transform:"translate(0,-4)"},'
    'P("M325.04,565.99l0.98,42.94h64.27c3.35,0,6.05-2.74,6-6.09l-1.81-123.07c-0.05-3.28-2.72-5.91-6-5.91H123.91 v133.75"),'
    'P("M65.11,608.93H191.61V568.14M123.91,522.06H394.39M123.91,566.65H394.39M123.91,473.85c-21.31-1-38.87,7.37-51.53,18.82"),'
    'P("M65.11,608.93c-15.76-2.46-30.88-10.29-45.08-25.76c-7.68-8.03-10.07-15.85-2.34-26.13c1.62-2.15,3.41-4.16,5.45-5.93'
    'c6.8-5.92,16.95-14.76,27.28-23.76"),'
    'P("M76.81,488.95v9.88h-9.22C70.17,493.52,73.22,490.12,76.81,488.95zM53.58,520.52V531.26H46.61z","White Fill"),'
    'P("M71.89,492.21c-8.54,10.04-16.3,22.2-23.45,35.98","White SW2 NoFill LineRound")),'
    # temperatures
    'T(19,506,"F22 Cyan","\\xB0C"),N(109,528,R("L:A32NX_COND_CKPT_TEMP"),dg),z(506,"L:A32NX_COND_UPPER_DECK_",7),'
    'z(552,"L:A32NX_COND_MAIN_DECK_",8),N(178,595,R("L:A32NX_COND_CARGO_FWD_TEMP"),dg),N(378,595,R("L:A32NX_COND_CARGO_BULK_TEMP"),dg),'
    # cabin pressure
    '!mn&&ld!==void 0&&h("g",null,T(470,355,"F26 White MiddleAlign LS1","LDG ELEVN"),T(653,359,"F29 Green EndAlign",ld),'
    'T(658,359,"F22 Cyan","FT")),'
    'T(175,425,"F26 White LS1","DELTA P"),d1?h("g",null,T(332,425,"F29 Green EndAlign",d1[0]),T(348,425,"F29 Green EndAlign","."),'
    'T(350,425,"F29 Green",d1[1])):T(360,425,"F29 Amber EndAlign","XX"),T(374,425,"F22 Cyan","PSI"),'
    'av&&T(522,450,"F24 Green LS1","AUTO"),T(606,450,"F24 White LS2","CAB V/S"),'
    'N(660,484,vs,v=>mn?r5(v):Math.abs(r5(v))),T(664,484,"F22 Cyan","FT/MIN"),'
    'aa&&T(520,585,"F24 Green LS1","AUTO"),T(605,585,"F24 White LS2","CAB ALT"),'
    'N(652,616,ft,v=>Math.max(0,r5(v)),ft>9550&&(ld||0)<9550?"Red":"Green"),T(661,616,"F22 Cyan","FT"),'
    '!mn&&Math.abs(vs)>=25&&h("g",{transform:vs<0?"translate(130,870) scale(1,-1)":"translate(130,77)"},'
    'P("M433,405 h7 L446,395","Green SW2 NoFill"),'
    'h("polygon",{points:"452,388 447,396 457,396",transform:"rotate(38,452,388)",className:"Green SW2 NoFill"})),'
    'mn&&vs!==void 0&&h(X,{x:555,y:465,radius:50,startAngle:160,endAngle:20,visible:!0,className:"GaugeComponent Gauge"},'
    'G(2,-5,25),G(1),G(0,10,10),G(-1),G(-2,-5,-10),G(Math.max(-2.25,Math.min(2.25,vs/1e3)),void 0,void 0,1)))}'
)
_SMOKE = 'es.default.createElement("text",{x:%d,y:380,className:`Red F22 MiddleAlign ${%s?"Show":"Hide"}`},"SMOKE")'
SWITCHES_EDITS = (
    ('ai=fx>=.1,gs=!1,', 'ai=fx>=.1,gs=' + SWITCHES_MARKER + 'Ol("L:A380X_FUEL_JETTISON",Fl())===1,', 1),
    ('let u=a.bitValueOr(22,!0);return es.default', 'let u=a.bitValueOr(22,!0),__sf=Fl();return es.default', 1),
    ('I("L:A32NX_COND_CPIOM_B4_CPCS_DISCRETE_WORD"),r;return', 'I("L:A32NX_COND_CPIOM_B4_CPCS_DISCRETE_WORD"),__pf=Fl(),r;return', 1),
    ('{x:656,y:456,value:4,min:0,max:4,radius:42}',
     '{x:656,y:456,value:Ol("L:A32NX_VENT_OVERPRESSURE_RELIEF_VALVE_IS_OPEN",__pf)?2.2:4,min:0,max:4,radius:42}', 1),
    ('{x:72,y:552,value:0,min:0,max:4,radius:42}', '{x:72,y:552,value:Ol("L:A380X_AVNCS_OVBD_VALVE_OPEN",__pf)?1:0,min:0,max:4,radius:42}', 1),
    ('d("L:A32NX_OVHD_COND_RAM_AIR_PB_IS_ON","bool",100);return m.', 'd("L:A32NX_OVHD_COND_RAM_AIR_PB_IS_ON","bool",100),__cf=Fl();return m.', 1),
    ('{x:96,y:457,value:0,min:0,max:3,radius:42}', '{x:96,y:457,value:Ol("L:A380X_AVNCS_OVBD_VALVE_OPEN",__cf)?.75:0,min:0,max:3,radius:42}', 1),
    (CRUISE_AIR_OLD, '__a380Air(e)', 1),
    ('function m2({frame:e}){', CRUISE_AIR + 'function m2({frame:e}){', 1),
    ('\n.Hide {\n  display: none !important;\n}', '\n.Hide, .hide {\n  display: none !important;\n}', 1),
    (_SMOKE % (340, '!1'), _SMOKE % (335, 'Ol("L:A380X_CARGO_SMOKE_FWD",__sf)===1'), 1),
    (_SMOKE % (640, '!1'), _SMOKE % (531, 'Ol("L:A380X_CARGO_SMOKE_AFT",__sf)===1') + ',' + _SMOKE % (675, 'Ol("L:A380X_CARGO_SMOKE_BULK",__sf)===1'), 1),
)
SWITCHES_ANCHORS = (SWITCHES_MARKER, 'Ol("L:A380X_FUEL_JETTISON",Fl())===1', '__sf=Fl();return es.default',
                    'Ol("L:A380X_CARGO_SMOKE_FWD",__sf)===1', 'Ol("L:A380X_CARGO_SMOKE_AFT",__sf)===1',
                    'Ol("L:A380X_CARGO_SMOKE_BULK",__sf)===1', '\n.Hide, .hide {\n',
                    'Ol("L:A32NX_VENT_OVERPRESSURE_RELIEF_VALVE_IS_OPEN",__pf)?2.2:4', 'Ol("L:A380X_AVNCS_OVBD_VALVE_OPEN",__pf)?1:0',
                    'Ol("L:A380X_AVNCS_OVBD_VALVE_OPEN",__cf)?.75:0', 'function __a380Air(e){', '__a380Air(e))}')
# The later versions, each an edit of its own on a v1-patched text: name, marker, edits, what the result must contain.
STEPS = (('slides', SLIDES_MARKER, SLIDES_EDITS, SLIDES_ANCHORS), ('mailbox', MAILBOX_MARKER, MAILBOX_EDITS, MAILBOX_ANCHORS),
         ('engine', ENGINE_MARKER, ENGINE_EDITS, ENGINE_ANCHORS),
         ('switches', SWITCHES_MARKER, SWITCHES_EDITS, SWITCHES_ANCHORS))

# Strings the patched bundle must contain (anchor check usable without any JS engine).
PATCHED_ANCHORS = (
    MARKER, 'function __a380Raw(f,n){', 'function __a380Word(r){', 'let __d=__a380Raw(t,e);',
    '__w=__a380Raw(t,e);if(__w!==void 0)return __a380Word(__w);', 'function __a380Ev(f){',
    'function lf(e){__a380LfBase(e),__a380Ev(e)}', 'n.set(__a380Word(l))', 'var __a380FctlValid=te(!1);',
    'this.deflectionInfoValid=__a380FctlValid', 'ls(__a380FuTot(e))', 'function __a380Perm(e){',
    '__a380Perm(e))}var mf=',
    SIGNATURE, 'globalThis.SimVar={GetSimVarValue:e=>Ol(e,Gu)',
)


# Placeholder texts of the xp-kit footer that must be gone after patching.
FORBIDDEN = ('SYSTEM DATA INCOMPLETE', 'FULL FWS NOT AVAILABLE', 'AIRCRAFT LIVE INPUTS')


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def is_native_sd_bundle(data):
    """Only the aircraft-local native SD renderer is ever patched."""
    return SIGNATURE.encode() in data


def is_patched(data):
    return MARKER.encode() in data


def _patch_steps(text):
    """The later versions on a v1-patched text; a step that is already in it stays as it is."""
    for name, marker, edits, anchors in STEPS:
        if marker in text:
            missing = [anchor for anchor in anchors if anchor not in text]
            if missing or text.count(marker) != 1:
                raise ValueError('Partially patched SD %s (missing %s)' % (name, missing[0][:40] if missing else 'marker'))
            continue
        for anchor, _, count in edits:
            if text.count(anchor) != count:
                raise ValueError('SD %s anchor count %d != %d: %s' % (name, text.count(anchor), count, anchor[:60]))
        for anchor, replacement, _ in edits:
            text = text.replace(anchor, replacement)
        if any(anchor not in text for anchor in anchors) or text.count(marker) != 1:
            raise ValueError('Patched SD %s failed its anchor check' % name)
    return text


def patch_bundle(data):
    """Return the patched bytes of a known sd.html; a fully patched input is returned unchanged."""
    if not is_native_sd_bundle(data):
        raise ValueError('Not the native ECAM SD renderer bundle')
    if is_patched(data):
        text = data.decode('utf-8')
        missing = [anchor for anchor in PATCHED_ANCHORS if anchor not in text]
        if missing:
            raise ValueError('Partially patched SD bundle (missing %s)' % missing[0][:40])
        patched = _patch_steps(text).encode('utf-8')
        return data if patched == data else patched
    if sha256(data) not in KNOWN_INPUT_SHA256:
        raise ValueError('Unknown SD bundle %s; refusing to patch' % sha256(data))
    text = data.decode('utf-8')
    for anchor, _, count in EDITS:
        if text.count(anchor) != count:
            raise ValueError('SD bundle anchor count %d != %d: %s' % (text.count(anchor), count, anchor[:60]))
    for anchor, replacement, count in EDITS:
        text = text.replace(anchor, replacement)
    if '</script' in text[text.find(MARKER):text.find(MARKER) + len(PRELUDE)]:
        raise ValueError('Patch would terminate the inline script')
    missing = [anchor for anchor in PATCHED_ANCHORS if anchor not in text]
    if missing or text.count(MARKER) != 1 or any(word in text for word in FORBIDDEN):
        raise ValueError('Patched SD bundle failed its anchor check')
    return _patch_steps(text).encode('utf-8')


def patch_file(path):
    """Patch sd.html in place. Returns a manifest record, or None for a non-SD fixture."""
    path = Path(path)
    data = path.read_bytes()
    if not is_native_sd_bundle(data):
        return None
    patched = patch_bundle(data)
    if patched != data:
        path.write_bytes(patched)
    return {'tool': 'tools/patch_xp_kit_sd.py', 'version': VERSION, 'marker': MARKER,
            'input_sha256': sha256(data), 'output_sha256': sha256(patched),
            'doc': 'docs/SD_PAGES.md'}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('sd_html', type=Path)
    parser.add_argument('--check', action='store_true', help='Verify the anchors of an already patched bundle')
    args = parser.parse_args()
    data = args.sd_html.read_bytes()
    if args.check:
        text = data.decode('utf-8')
        missing = [anchor for anchor in (*PATCHED_ANCHORS, *(a for step in STEPS for a in step[3])) if anchor not in text]
        if missing:
            parser.error('missing anchors: %s' % missing)
        print('patched SD bundle anchors OK', sha256(data))
        return
    record = patch_file(args.sd_html)
    print(record)


if __name__ == '__main__':
    main()
