//! panel.cfg parsing: which WASM gauges run, at what size, on which texture.

use crate::module::GaugeSpec;

#[derive(Clone, Debug)]
pub struct PanelGauge {
    /// "VCockpit02"
    pub section: String,
    /// Model texture the gauge renders onto, e.g. "$EFIS_LEFT".
    pub texture: String,
    /// WASM file name, e.g. "inibuilds-A350.wasm"; empty for HTML gauges.
    pub wasm_module: String,
    /// For HTML/JS gauges, the html path (e.g. the EFB).
    pub html: String,
    pub gauge: GaugeSpec,
}

pub fn parse(text: &str) -> Vec<PanelGauge> {
    let mut out = Vec::new();
    let mut section = String::new();
    let mut texture = String::new();
    for raw in text.lines() {
        let line = raw.split(';').next().unwrap_or("").trim();
        if line.is_empty() {
            continue;
        }
        if line.starts_with('[') {
            section = line.trim_matches(['[', ']']).to_string();
            texture.clear();
            continue;
        }
        let Some((key, value)) = line.split_once('=') else { continue };
        let (key, value) = (key.trim().to_ascii_lowercase(), value.trim());
        if key == "texture" {
            texture = value.to_string();
        } else if key.starts_with("htmlgauge") {
            // url,x,y,w,h[,params...]
            let mut parts = value.split(',').map(str::trim);
            let url = parts.next().unwrap_or("");
            let _x = parts.next();
            let _y = parts.next();
            let w = parts.next().and_then(|v| v.parse().ok()).unwrap_or(0);
            let h = parts.next().and_then(|v| v.parse().ok()).unwrap_or(0);
            let params = parts.collect::<Vec<_>>().join(",");
            let query = url.split_once('?').map(|(_, q)| q).unwrap_or("");
            let arg = |k: &str| query.split('&').find_map(|kv| kv.strip_prefix(k)?.strip_prefix('=')).unwrap_or("").to_string();
            let (wasm_module, name) = (arg("wasm_module"), arg("wasm_gauge"));
            out.push(PanelGauge {
                section: section.clone(),
                texture: texture.clone(),
                html: if wasm_module.is_empty() { url.to_string() } else { String::new() },
                wasm_module,
                gauge: GaugeSpec { name, width: w, height: h, params },
            });
        }
    }
    out
}

#[cfg(test)]
mod tests {
    #[test]
    fn parses_wasm_and_html_gauges() {
        let cfg = "[VCockpit02]\nsize_mm=1644, 1024\ntexture=$EFIS_LEFT\nhtmlgauge00=WasmInstrument/WasmInstrument.html?wasm_module=inibuilds-A350.wasm&wasm_gauge=EFIS,0,0,1644,1024,L\n;htmlgauge01=x.html,0,0,1,1\n[VCockpit08]\ntexture=$EFB_LEFT\nhtmlgauge00=ini-efb-a350/ini-efb-a350-cpt.html?[airline], 0,0,2355,1467\n";
        let g = super::parse(cfg);
        assert_eq!(g.len(), 2);
        assert_eq!(g[0].wasm_module, "inibuilds-A350.wasm");
        assert_eq!(g[0].gauge.name, "EFIS");
        assert_eq!((g[0].gauge.width, g[0].gauge.height), (1644, 1024));
        assert_eq!(g[0].gauge.params, "L");
        assert_eq!(g[0].texture, "$EFIS_LEFT");
        assert!(g[1].wasm_module.is_empty());
        assert_eq!(g[1].html, "ini-efb-a350/ini-efb-a350-cpt.html?[airline]");
    }
}
