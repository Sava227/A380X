fn main() {
    if std::env::var("TARGET").unwrap_or_default().contains("apple") {
        // XPLM symbols are provided by X-Plane when it loads the plugin.
        println!("cargo:rustc-cdylib-link-arg=-Wl,-undefined,dynamic_lookup");
    }
    // Windows links XPLM_64.lib through xplm-sys.
    println!("cargo:rerun-if-changed=build.rs");
}
