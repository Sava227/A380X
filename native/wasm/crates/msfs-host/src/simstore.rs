//! MSFS simulator state that X-Plane has no dataref for, shared by every module of an aircraft.
//!
//! In MSFS a module that writes an aircraft variable (SimConnect_SetDataOnSimObject, `(>A:...)`) reads the new
//! value back, and so do the other modules: FlyByWire's fbw.wasm writes GENERAL ENG THROTTLE LEVER POSITION and
//! the FADEC reads it; the FADEC burns fuel by writing FUELSYSTEM TANK QUANTITY. A backend keeps those writes
//! here (base units, by upper-case name and index) and answers reads it doesn't map from here; emulated systems
//! (the fuel network) live here too. `SimStore` is a handle: clones share one store.

use std::collections::HashMap;
use std::sync::{Arc, Mutex, MutexGuard};

#[derive(Clone, Default)]
pub struct SimStore {
    inner: Arc<Mutex<HashMap<(String, u32), f64>>>,
}

impl SimStore {
    fn lock(&self) -> MutexGuard<'_, HashMap<(String, u32), f64>> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }

    fn key(name: &str, index: u32) -> (String, u32) {
        (name.trim().to_ascii_uppercase(), index)
    }

    pub fn get(&self, name: &str, index: u32) -> Option<f64> {
        self.lock().get(&Self::key(name, index)).copied()
    }

    pub fn set(&self, name: &str, index: u32, value: f64) {
        if value.is_finite() {
            self.lock().insert(Self::key(name, index), value);
        }
    }

    pub fn remove(&self, name: &str, index: u32) {
        self.lock().remove(&Self::key(name, index));
    }

    pub fn len(&self) -> usize {
        self.lock().len()
    }

    pub fn is_empty(&self) -> bool {
        self.lock().is_empty()
    }

    /// Every entry, sorted (diagnostics).
    pub fn snapshot(&self) -> Vec<((String, u32), f64)> {
        let mut v: Vec<_> = self.lock().iter().map(|(k, v)| (k.clone(), *v)).collect();
        v.sort_by(|a, b| a.0.cmp(&b.0));
        v
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn shared_and_case_insensitive() {
        let a = SimStore::default();
        let b = a.clone();
        a.set("Fuelsystem Tank Quantity", 12, 0.5);
        assert_eq!(b.get("FUELSYSTEM TANK QUANTITY", 12), Some(0.5));
        assert_eq!(b.get("FUELSYSTEM TANK QUANTITY", 13), None);
        b.set("X", 0, f64::NAN);
        assert_eq!(a.get("X", 0), None);
    }
}
