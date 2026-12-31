// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-OANS v1 - OANS airport map look and controls (docs/ND_TERRAIN.md "OANS map"). Loaded after native-bridge.js,
// before the runtime reads the FlyByWire ND bundle (window.__a380NdSource), which it edits in place:
// - zoom 0.1 / 0.25 / 0.5 / 1 / 2.5 NM (the ring shows half the range: FBW's own [0.2, 0.5, 1, 2, 5])
// - runway / taxiway labels in ARC at every zoom, map drag only in PLAN
// - Project XWB 2.18.0 (MIT) colours from the A350 OANS and draw order: brown shoulder under all pavement, dark apron,
//   light taxiways and runways, white runway paint, buildings, then yellow lines (dashed lanes) and red holds
//   (feature layers from tools/nd_airport_preview.py)
// - pavement holes (grass islands) stay open, dashed strokes, per-style pixel cap in the close (0.1 NM) view
// Every anchor must occur exactly once; otherwise the bundle is left as it is and the reason is logged.
(() => {
  const source = window.__a380NdSource;
  if (typeof source !== 'string') return;
  // renderScale .25: this map is covered by oans-xwb-layer.js and only seen should that fail; at 1 its canvases take
  // some 300 MB for a middle-sized airport
  const layers = 'var LAYER_SPECIFICATIONS={'
    + '0:{renderScale:.25,zoomLevelVisibilities:[true,true,true,true,true],styleRules:['
    + '{forFeatureTypes:[15],styles:{doStroke:true,doFill:false,strokeStyle:"#833b21",lineWidth:9,maxPx:6}},'
    + '{forFeatureTypes:[21],styles:{doStroke:false,doFill:true,fillStyle:"#393943"}},'
    + '{forFeatureTypes:[14],styles:{doStroke:false,doFill:true,fillStyle:"#9c9eb5"}},'
    + '{forFeatureTypes:[0,1,33,9,8],styles:{doStroke:false,doFill:true,fillStyle:"#9c9eb5"}},'
    + '{forFeatureTypes:[3],styles:{doStroke:false,doFill:true,fillStyle:"#ffffff"}}]},'
    + '1:{renderScale:.25,zoomLevelVisibilities:[true,true,true,true,true],styleRules:['
    + '{forFeatureTypes:[27],forPolygonStructureTypes:[1],styles:{doStroke:false,doFill:true,fillStyle:"#00bece"}},'
    + '{forFeatureTypes:[27],forPolygonStructureTypes:[4],styles:{doStroke:false,doFill:true,fillStyle:"#008eff"}}]},'
    // never shown: only the runway advisory (updateRwyAheadAdvisory) reads this layer's runways
    + '2:{renderScale:.25,zoomLevelVisibilities:[false,false,false,false,false],styleRules:['
    + '{forFeatureTypes:[0,1,9,8],unionBy:"all",simplify:.1,styles:{doStroke:false,doFill:true,fillStyle:"#ffffff"}}]},'
    + '3:{renderScale:.25,zoomLevelVisibilities:[true,true,false,false,false],styleRules:['
    + '{forFeatureTypes:[17],styles:{doStroke:true,doFill:false,strokeStyle:"#dfd26c",lineWidth:1,maxPx:1.5,lineDash:[3,3]}},'
    + '{forFeatureTypes:[16,19,22],styles:{doStroke:true,doFill:false,strokeStyle:"#dfd26c",lineWidth:4}},'
    + '{forFeatureTypes:[18],styles:{doStroke:true,doFill:false,strokeStyle:"#e62828",lineWidth:2}}]},'
    + '4:{renderScale:.25,zoomLevelVisibilities:[true,true,true,true,true],styleRules:[]}};';
  const edits = [
    ['var a380EfisZoomRangeSettings=[.05,.1,.2,.5,1,2,5];', 'var a380EfisZoomRangeSettings=[.2,.5,1,2,5];'],
    ['{type:range>=2?"none":range>=1?"major":"null"}', '{type:range>=1?"major":"null"}'],
    ['if(adx>PAN_MIN_MOVEMENT||ady>PAN_MIN_MOVEMENT){this.isPanningArmed=false;this.isPanning=true}',
      'if(adx>PAN_MIN_MOVEMENT||ady>PAN_MIN_MOVEMENT){this.isPanningArmed=false;this.isPanning=this.efisNDModeSub.get()===4}'],
    // a drag outside PLAN neither pans nor opens the context menu
    ['if(!this.isPanning){this.isPanningArmed=false;', 'if(!this.isPanning&&this.isPanningArmed){this.isPanningArmed=false;'],
    ['function oansLayerVisible(layer,range){return layer===0?range<=.5:layer===2?range>=1:layer===3?range<=.2:true}',
      'function oansLayerVisible(layer,range){return layer===2?false:layer===3?range<=.5:true}'],
    ['context.lineWidth=Math.min(style.lineWidth??1,2.5/Math.hypot(matrix[0],matrix[1]));',
      'context.lineWidth=Math.min(style.lineWidth??1,(style.maxPx??2.5)/Math.hypot(matrix[0],matrix[1]));context.setLineDash(style.lineDash??[]);'],
    ['if(matchingRule.styles.fillStyle!==void 0){ctx.fillStyle=matchingRule.styles.fillStyle}',
      'if(matchingRule.styles.fillStyle!==void 0){ctx.fillStyle=matchingRule.styles.fillStyle}ctx.setLineDash(matchingRule.styles.lineDash??[]);'],
    ['for(const path of paths){if(doStroke){ctx.stroke(path)}if(doFill){ctx.fill(path)}}',
      '{const all=new Path2D;for(const path of paths)all.addPath(path);if(doStroke){ctx.stroke(all)}if(doFill){ctx.fill(all,"evenodd")}}'],
  ];
  const start = source.indexOf('var LAYER_SPECIFICATIONS={'), end = source.indexOf(';var ArcModeUnderlay2=', start);
  if (start < 0 || end < 0 || source.indexOf('var LAYER_SPECIFICATIONS={', start + 1) >= 0) {
    console.error('A380X OANS map: layer table anchor not found, map left unchanged'); return;
  }
  let result = source.slice(0, start) + layers + source.slice(end + 1);
  for (const [from, to] of edits) {
    const at = result.indexOf(from);
    if (at < 0 || result.indexOf(from, at + 1) >= 0) { console.error('A380X OANS map: anchor not unique: ' + from); return; }
    result = result.slice(0, at) + to + result.slice(at + from.length);
  }
  window.__a380NdSource = result;
})();
