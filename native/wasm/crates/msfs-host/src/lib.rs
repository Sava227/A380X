//! Host for Microsoft Flight Simulator 2024 WASM gauge modules.
//!
//! The iniBuilds A350 ships its systems and display logic as a single
//! `inibuilds-A350.wasm` that imports ~84 MSFS functions (`env.*`) plus
//! WASI preview1. This crate instantiates such a module with wasmtime and
//! supplies those imports. Everything simulator-specific is behind the
//! [`SimBackend`] and [`RenderBackend`] traits, so the same host runs under
//! the offline `wasm-probe` tool and inside the X-Plane plugin.

mod imports;
pub mod behaviors;
pub mod fuel;
pub mod module;
pub mod panel;
pub mod raster;
pub mod render;
pub mod rpn;
pub mod simconnect;
pub mod simstore;
pub mod state;
pub mod units;
pub mod wasi;
pub mod world;

pub use module::{GaugeHandle, GaugeSpec, LoadOptions, MsfsModule, NetPolicy, compile, engine, panel_service};
#[cfg(windows)]
pub use module::unload_handlers;
pub use raster::{Image, Rasterizer, ThreadedRaster};
pub use render::{Composite, NullRender, Paint, Path as NvgPath, RenderBackend, Scissor};
pub use state::{Clocked, HostState, NamedVars, NullSim, SimBackend, Stats};
pub use wasmtime;
pub use simstore::SimStore;
pub use world::{CommBusMessage, World, WorldEvent};
