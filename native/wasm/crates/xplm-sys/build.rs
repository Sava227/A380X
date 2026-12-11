fn main() {
    // macOS: XPLM symbols resolve inside X-Plane at plugin load (-undefined dynamic_lookup, set by the plugin).
    // Windows: link the SDK import library; XPLANE_SDK is the SDK folder holding Libraries/Win/XPLM_64.lib.
    if std::env::var("TARGET").unwrap_or_default().contains("windows") {
        let sdk = std::env::var("XPLANE_SDK").expect("set XPLANE_SDK to the X-Plane SDK folder (Libraries/Win/XPLM_64.lib)");
        println!("cargo:rustc-link-search=native={sdk}/Libraries/Win");
        println!("cargo:rustc-link-lib=dylib=XPLM_64");
    }
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-env-changed=XPLANE_SDK");
}
