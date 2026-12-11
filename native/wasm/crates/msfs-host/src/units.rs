//! MSFS unit strings ("feet per minute", "Percent over 100", "inHg", ...).
//!
//! Backends supply every simvar in one base unit per dimension (SI, plus
//! ratio 0..1 for percent/position) and the host converts to whatever unit
//! the module asked for: `value_in_unit = (base - offset) / scale`.

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Dim {
    /// bool, number, enum, mask, string ids: passed through unchanged
    Raw,
    Length,       // m
    Speed,        // m/s
    Accel,        // m/s²
    Angle,        // rad
    AngularRate,  // rad/s
    Mass,         // kg
    Temperature,  // K
    Pressure,     // Pa
    Ratio,        // 0..1
    Frequency,    // Hz
    Time,         // s
    Volume,       // m³
    Current,      // A
    Voltage,      // V
    Force,        // N
    Rpm,          // rev/min
    VolumeRate,   // m³/s
    MassRate,     // kg/s
}

#[derive(Clone, Copy, Debug)]
pub struct Unit {
    pub dim: Dim,
    pub scale: f64,
    pub offset: f64,
}

const fn u(dim: Dim, scale: f64) -> Unit {
    Unit { dim, scale, offset: 0.0 }
}

pub fn parse(unit: &str) -> Unit {
    let s = unit.trim().to_ascii_lowercase();
    let s = s.as_str();
    use Dim::*;
    match s {
        "" | "bool" | "boolean" | "number" | "numbers" | "enum" | "mask" | "flags" | "bco16" | "bcd16" | "bco32" | "frequency bcd16" | "frequency bcd32" | "string" | "gforce" | "g force" | "mach" | "machs" => u(Raw, 1.0),
        "meter" | "meters" | "metre" | "metres" | "m" => u(Length, 1.0),
        "feet" | "foot" | "ft" => u(Length, 0.3048),
        "kilometer" | "kilometers" | "km" => u(Length, 1000.0),
        "nautical mile" | "nautical miles" | "nmile" | "nmiles" | "nm" => u(Length, 1852.0),
        "mile" | "miles" => u(Length, 1609.344),
        "inch" | "inches" | "in" => u(Length, 0.0254),
        "centimeter" | "centimeters" | "cm" => u(Length, 0.01),
        "millimeter" | "millimeters" | "mm" | "millimeters of water" => u(Length, 0.001),
        "knot" | "knots" | "kts" | "kt" => u(Speed, 1852.0 / 3600.0),
        "meter per second" | "meters per second" | "m/s" => u(Speed, 1.0),
        "feet per second" | "foot per second" | "ft/s" => u(Speed, 0.3048),
        "feet per minute" | "foot per minute" | "feet/minute" | "ft/min" | "fpm" => u(Speed, 0.3048 / 60.0),
        "meters per minute" | "meter per minute" => u(Speed, 1.0 / 60.0),
        "kilometers per hour" | "kph" | "km/h" => u(Speed, 1.0 / 3.6),
        "miles per hour" | "mph" => u(Speed, 0.44704),
        "feet per second squared" | "foot per second squared" => u(Accel, 0.3048),
        "meter per second squared" | "meters per second squared" => u(Accel, 1.0),
        "radian" | "radians" | "rad" => u(Angle, 1.0),
        "degree" | "degrees" | "deg" | "degree latitude" | "degrees latitude" | "degree longitude" | "degrees longitude" => u(Angle, std::f64::consts::PI / 180.0),
        "radian per second" | "radians per second" => u(AngularRate, 1.0),
        "degree per second" | "degrees per second" => u(AngularRate, std::f64::consts::PI / 180.0),
        "kilogram" | "kilograms" | "kg" | "kgs" => u(Mass, 1.0),
        "pound" | "pounds" | "lbs" | "lb" => u(Mass, 0.453_592_37),
        "slug" | "slugs" => u(Mass, 14.593_903),
        "celsius" | "degree celsius" | "c" => Unit { dim: Temperature, scale: 1.0, offset: 273.15 },
        "kelvin" | "k" => u(Temperature, 1.0),
        "fahrenheit" | "farenheit" | "f" => Unit { dim: Temperature, scale: 5.0 / 9.0, offset: 255.372_222 },
        "rankine" => u(Temperature, 5.0 / 9.0),
        "pascal" | "pascals" | "pa" => u(Pressure, 1.0),
        "hectopascal" | "hectopascals" | "hpa" | "millibar" | "millibars" | "mbar" | "mbars" => u(Pressure, 100.0),
        "inches of mercury" | "inch of mercury" | "inhg" | "in hg" => u(Pressure, 3386.389),
        "psi" | "pound per square inch" | "pounds per square inch" => u(Pressure, 6894.757),
        "kilopascal" | "kpa" => u(Pressure, 1000.0),
        "percent" | "percentage" => u(Ratio, 0.01),
        "percent over 100" | "position" | "part" => u(Ratio, 1.0),
        "position 16k" | "position 32k" => u(Ratio, 1.0 / 16384.0),
        "position 128" => u(Ratio, 1.0 / 128.0),
        "hz" | "hertz" => u(Frequency, 1.0),
        "khz" | "kilohertz" => u(Frequency, 1e3),
        "mhz" | "megahertz" => u(Frequency, 1e6),
        "second" | "seconds" | "sec" | "s" => u(Time, 1.0),
        "minute" | "minutes" => u(Time, 60.0),
        "hour" | "hours" => u(Time, 3600.0),
        "gallon" | "gallons" | "gal" => u(Volume, 0.003_785_411_784),
        "liter" | "liters" | "litre" | "litres" => u(Volume, 0.001),
        "ampere" | "amperes" | "amp" | "amps" => u(Current, 1.0),
        "volt" | "volts" => u(Voltage, 1.0),
        "newton" | "newtons" => u(Force, 1.0),
        "pound force" | "pounds force" | "lbf" => u(Force, 4.448_222),
        "rpm" | "rpms" | "revolutions per minute" => u(Rpm, 1.0),
        "gallon per hour" | "gallons per hour" | "gph" => u(VolumeRate, 0.003_785_411_784 / 3600.0),
        "gallon per second" | "gallons per second" => u(VolumeRate, 0.003_785_411_784),
        "liter per hour" | "liters per hour" => u(VolumeRate, 0.001 / 3600.0),
        "cubic meter per second" | "cubic meters per second" => u(VolumeRate, 1.0),
        "pound per hour" | "pounds per hour" | "lbs per hour" | "pph" => u(MassRate, 0.453_592_37 / 3600.0),
        "kilogram per hour" | "kilograms per hour" | "kg per hour" => u(MassRate, 1.0 / 3600.0),
        "kilogram per second" | "kilograms per second" => u(MassRate, 1.0),
        _ => u(Raw, 1.0),
    }
}

/// Base value → value in `unit`.
pub fn from_base(base: f64, unit: &str) -> f64 {
    let u = parse(unit);
    (base - u.offset) / u.scale
}

/// Value in `unit` → base value.
pub fn to_base(value: f64, unit: &str) -> f64 {
    let u = parse(unit);
    value * u.scale + u.offset
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn conversions() {
        assert!((from_base(0.3048, "Feet") - 1.0).abs() < 1e-9);
        assert!((from_base(288.15, "Celsius") - 15.0).abs() < 1e-9);
        assert!((from_base(101_325.0, "inches of mercury") - 29.921).abs() < 1e-3);
        assert!((from_base(0.5, "Percent") - 50.0).abs() < 1e-9);
        assert!((from_base(0.5, "Percent over 100") - 0.5).abs() < 1e-9);
        assert!((from_base(1.0, "Bool") - 1.0).abs() < 1e-9);
        assert!((to_base(1000.0, "feet per minute") - 5.08).abs() < 1e-9);
        assert!((from_base(100.0, "pounds") - 220.462).abs() < 1e-3);
        assert!((from_base(to_base(3600.0, "gallons per hour"), "gallons per second") - 1.0).abs() < 1e-9);
    }
}
