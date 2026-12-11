//! a380x-wasm-tool: the FlyByWire A380X MSFS package (the compiled aircraft, not its source) into X-Plane.
//!
//!   a380x-wasm-tool probe <package> [--frames N] [--out report.json] [--only systems,fbw] [--cache DIR]
//!       Runs every WASM gauge panel.cfg declares (systems, fbw, Gauge_Fadec, Gauge_Extra_Backend, terronnd)
//!       outside X-Plane, against a parked A380 and one shared L:var store, and reports what each module
//!       did: gauge start-up, traps, unknown MSFS functions it called, A:vars, events, SimConnect use.
//!
//!   a380x-wasm-tool import <package> [--aircraft <X-Plane A380X>] [--plugins <dir>]   (also: drop the folder
//!       on the tool / the macOS droplet app) - see import.rs
//!   a380x-wasm-tool uninstall [--aircraft <folder>]
//!
//! The probe is the work list for the X-Plane plugin's simvar/event mapping (docs/WASM_HOST.md).

mod flytest;
mod import;
mod parked;
mod probe;

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let result = match args.get(1).map(String::as_str) {
        Some("probe") => probe::run(&args[2..]),
        Some("import") => import::run(&args[2..]),
        Some("uninstall") => import::uninstall(&args[2..]),
        Some("flytest") => flytest::run(&args[2..]),
        // A folder dropped on the tool (Windows Explorer, the macOS droplet): import it.
        Some(p) if std::path::Path::new(p).is_dir() => import::run(&args[1..]),
        _ => {
            eprintln!("usage: a380x-wasm-tool import <FlyByWire A380X package folder> [--aircraft <X-Plane A380X folder>]");
            eprintln!("       a380x-wasm-tool probe <package> [--frames N] [--out report.json] [--only a,b]");
            eprintln!("       a380x-wasm-tool uninstall [--aircraft <folder>]");
            std::process::exit(2);
        }
    };
    let failed = match &result {
        Err(e) => {
            eprintln!("a380x-wasm-tool: {e}");
            true
        }
        Ok(()) => false,
    };
    if args.len() == 2 && cfg!(windows) {
        // Started by a drop in Explorer: keep the console open to read the result.
        eprintln!("press Enter to close");
        let _ = std::io::stdin().read_line(&mut String::new());
    }
    if failed {
        std::process::exit(1);
    }
}

/// `--flag value`
pub fn arg(args: &[String], flag: &str) -> Option<String> {
    args.iter().position(|a| a == flag).and_then(|i| args.get(i + 1)).cloned()
}
