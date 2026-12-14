# Sensors Lab — design note

Sensors Lab is the on-watch debugging app for the sensors the watch really has.
It is a compact list (one row per sensor present) and one detail page per
sensor with live values, units, availability, a few researched extras and,
where it makes sense, an action (compass *Calibrate*, barometer sea-level
reference). Recording to CSV is kept as a small secondary action.

## Why it "would not launch"

The old page compiled and loaded without QML errors. It was dead because in
production `SensorsLabManager` had no sensor backend unless the app was started
with `--simulate-sensors`. Every sensor was reported unavailable and
`startStream()` returned false, so there was nothing to open. It also never
stopped its streams on display-off, drew a duplicated title, a full-width
RECORD button and alpha-faded text, and was not in the default glance list.

Fixes: a production backend is always wired (`PowerdSensorLabBackend`); a
sensor that is missing simply does not appear; an unreachable sensor service
shows a reason and a Retry action instead of a blank page.

## Layout of the code

| Piece | File | Role |
|---|---|---|
| Catalogue and maths | `src/sensors/sensorlabmodel.{h,cpp}` | sensor ids, titles, channels, g-force, tilt, altitude, `AccelUnitDetector`, `StepCadence`, `CompassCalibration` |
| Backend contract | `src/sensors/sensorlabbackend.{h,cpp}` | abstract backend, `NullSensorLabBackend` |
| Production backend | `src/sensors/powerdsensorlabbackend.{h,cpp}` | powerd sensor lease + SensorFW D-Bus getters, all async |
| Simulated backend | `src/sensors/simulatedsensorlabbackend.{h,cpp}` | dev (`--simulate-sensors`) and tests |
| Manager | `src/domain/sensorslabmanager.{h,cpp}` | QML singleton `SensorsLab`, snapshot publishing, recording |
| UI | `src/qml/SensorsLabPage.qml`, `src/qml/components/SensorsLab*.qml` | list, generic detail, calibration panel |

The UI is generic: one `SensorsLabDetail` renders any sensor from the snapshot
JSON. Adding a sensor is a catalogue entry plus a conversion, not a new page.

## Data contract (schema 1)

Everything a sensor page shows is a plain JSON record, so it can later be
synced to MicroCore or replayed in tests without any device.

Catalogue (`catalogJson()`, `sensors` property): `[{id, title, summary}]`, only
sensors the backend reports as present.

Snapshot (`snapshotJson()`, `snapshot` property):

```json
{
  "schema": 1, "id": "compass", "title": "Compass",
  "state": "live", "stateText": "Live", "available": true, "updatedMs": 1234,
  "hero": {"text": "137", "unit": "°", "caption": "SE · Medium accuracy"},
  "values": [{"key": "heading", "label": "Heading", "value": "137", "unit": "°", "text": "137 °"}],
  "extras": [{"key": "...", "label": "...", "value": "...", "unit": "...", "text": "..."}],
  "actions": [{"id": "calibrate", "label": "Calibrate"}],
  "notes": ["..."],
  "recording": {"active": false, "samples": 0, "duration": 0},
  "calibration": {"state": "collecting", "progress": 0.5, "sectors": [0,1,1,0,0,0,0,1],
                  "sectorsCovered": 3, "sectorsNeeded": 6, "guidance": "...",
                  "level": 1, "levelText": "Low"}
}
```

`calibration` is present only for the compass. States are `idle`, `waiting`,
`live`, `permission`, `error`, `offline`, `unavailable`. Nothing in the record
is device specific.

## Backend contract and generic boards

A backend answers: which sensors exist (`refresh()`, `presenceKnown()`,
`presenceChanged`), start/stop a stream for one sensor id, and delivers
`reading(id, timestampMs, values)` plus `streamState(id, state, message)`.
The manager never knows how. A TicWatch or Fossil board supplies its own
backend (or the same powerd one, which asks powerd what the board has).
A sensor that the board lacks is never listed. Beluga has accelerometer,
ambient light, barometer, compass, gyroscope, heart rate and step count, plus
battery health; it has no magnetometer or proximity sensor, so those catalogue
entries only appear on boards that report them.

The production backend uses the one mechanism that already exists:

1. `org.bolideos.powerd` `AcquireSensorLease(name, minIntervalMs, "sensors-lab", ttl)`
   so powerd keeps SensorFW active (SensorFW is idle without a lease).
2. Poll the SensorFW getters on `com.nokia.SensorService`
   (`/SensorManager/<id>`: `xyz`, `value`, `heartRate`, `steps`, `pressure`,
   `lux`) with async calls and a 2 s timeout. Struct layouts were checked
   against the image sysroot headers.
3. Renew the lease every 15 s (TTL 30 s); release on stop; re-acquire if powerd
   says the lease is gone; mark streams offline if powerd leaves the bus.
   Battery temperature, voltage and current come from `GetBatteryHealth` with
   no lease.

Powerd has no raw-reading API, which is why the lab reads SensorFW itself.
A `GetSensorReading(sensorName) -> JSON` call in powerd would remove that
second hop (todo, powerd is outside this change).

## Battery and launch rules (P0)

- Sampling runs only while a sensor page is open, the route is active and the
  display is on. Leaving, locking or turning the screen off stops the stream,
  releases the lease, ends any recording and cancels calibration.
- No timers or polling otherwise; no wakelocks. Backend timers only exist
  while a stream runs (tests assert `timersActive()` is false when idle).
- The list renders from static catalogue info; streams start about 60 ms after
  the first frame, off the page-load path. All D-Bus calls are async.
- Host first frame of the list: about 50 ms (logic path only; see
  "Not verifiable on the host").
- Snapshot publishing to QML is throttled to 5 Hz.

## UI rules applied

Opaque text and icons only (no alpha fades); no disabled or greyed controls
(an unavailable sensor says why and offers Retry); real line heights with
wrap/elide instead of overlap; label/value rows stack on a second line when
they do not fit; touch targets scale with `UiScale`; left-edge swipe leaves the
whole lab, the in-page back bar returns to the list. Tested at the standard,
large and extra-large text sizes.

## Researched extras

Status: **done** = implemented and unit/QML tested on the host; **todo** = not
implemented.

| Sensor | Extra | Status | Source |
|---|---|---|---|
| Accelerometer | g-force (magnitude / 9.80665), pitch and roll, face up/down/on side, peak g since open | done | [Android motion sensors](https://developer.android.com/develop/sensors-and-location/sensors/sensors_motion), [SensorEvent](https://developer.android.com/reference/android/hardware/SensorEvent) |
| Accelerometer | unit auto-detect (mG vs m/s²) so one page works with any SensorFW build | done | SensorFW getter returns milli-g; [Sailfish sensorfw](https://github.com/sailfishos/sensorfw) |
| Accelerometer | step cadence from the step counter (see Step counter) | done | [Android step counter](https://source.android.com/docs/core/interaction/sensors/sensor-types) |
| Gyroscope | total rotation rate (°/s) and peak | done | [Android motion sensors](https://developer.android.com/develop/sensors-and-location/sensors/sensors_motion) |
| Gyroscope | drift / bias while still | todo | Android sensor-types, "uncalibrated gyroscope" |
| Compass | heading, 8-point cardinal, accuracy level (Unreliable/Low/Medium/High) | done | [Android SensorManager accuracy](https://developer.android.com/reference/android/hardware/SensorManager), [QCompass](https://doc.qt.io/qt-5/qcompass.html) |
| Compass | **Calibrate**: figure-8 guidance, 8 direction sectors, completes only when ≥6 sectors are covered *and* the sensor reports Medium/High accuracy | done | [Android position sensors](https://developer.android.com/develop/sensors-and-location/sensors/sensors_position), [Android sensor-types](https://source.android.com/docs/core/interaction/sensors/sensor-types) |
| Compass | declination / true north (`declinationValue`, World Magnetic Model) | todo | [Magnetic declination](https://en.wikipedia.org/wiki/Magnetic_declination), [NOAA WMM](https://www.ncei.noaa.gov/products/world-magnetic-model) |
| Compass | persist or reset calibration (SensorFW has no API for it) | todo | — |
| Magnetometer (boards that have one) | field strength in µT with a Weak (<20) / Normal (≤70) / Interference check (Earth's field is about 25–65 µT) | done | [Android position sensors](https://developer.android.com/develop/sensors-and-location/sensors/sensors_position) |
| Barometer | pressure (hPa) | done | [QPressureSensor](https://doc.qt.io/qt-5/qpressuresensor.html) |
| Barometer | altitude from the International Standard Atmosphere formula `44330·(1-(p/p0)^(1/5.255))` with an adjustable sea-level reference (default 1013.25 hPa, ±1 hPa buttons, reset) | done | [SensorManager.getAltitude](https://developer.android.com/reference/android/hardware/SensorManager), [Pressure altitude](https://en.wikipedia.org/wiki/Pressure_altitude), [ISA](https://en.wikipedia.org/wiki/International_Standard_Atmosphere) |
| Barometer | set the reference from a known altitude | done (manager API, `setSeaLevelFromAltitude`) | same |
| Barometer | persist the reference; pressure trend over hours; GPS-altitude reference | todo (trend needs background sampling, which the battery rules forbid) | [Android environment sensors](https://developer.android.com/develop/sensors-and-location/sensors/sensors_environment) |
| Heart rate | BPM, signal status (No contact / Unreliable / Low / Medium / High), measuring state, last valid reading age | done | SensorFW `HrmSensor`; [Android sensor-types](https://source.android.com/docs/core/interaction/sensors/sensor-types) |
| Heart rate | HR zones, resting HR | todo | needs the user profile; out of lab scope |
| Heart rate | HRV, SpO2, skin temperature | not offered: Beluga has no such hardware | `HRV_STRESS_RESPIRATION_RESEARCH.md` |
| Step counter | steps since open, cadence (steps/min, 60 s window, needs ≥5 s) | done | [Android step counter](https://source.android.com/docs/core/interaction/sensors/sensor-types) |
| Step counter | stride length / distance | todo | needs height from the profile |
| Ambient light | lux and Dark / Dim / Indoor / Bright or overcast / Daylight | done | [Android environment sensors](https://developer.android.com/develop/sensors-and-location/sensors/sensors_environment) |
| Proximity (boards that have one) | near / far | done | [Android position sensors](https://developer.android.com/develop/sensors-and-location/sensors/sensors_position) |
| Battery | temperature (°C), voltage (V), current (mA), derived power | done | powerd `GetBatteryHealth` |

Other todo: a powerd `GetSensorReading` call; translating snapshot strings
(they are English in C++ today); a Sensors Lab entry in the glance defaults
(see below).

## Reaching the page

Routes `sensors-lab` and `sensors-lab-detail` are in
`configs/navigation/default_layout.json`. The page is not in the shell's
default glance list: `bolide-shell/src/qml/GlanceCatalog.js` `defaultList`
lacks `"sensors-lab"`. That file belongs to bolide-shell and was not changed
here; add the id to the list to make it reachable from a fresh install.

## Tests

| Suite | What it proves |
|---|---|
| `test_sensorslab` (48) | maths, unit detection, cadence, calibration state machine, catalogue, manager gating (display/route/sensor), snapshot JSON, recording and CSV export, sea-level actions |
| `test_sensorslab_powerd` (13) | the production backend against a fake `org.bolideos.powerd` + `com.nokia.SensorService` on a private D-Bus: lease acquire/renew/release, denial, stop during acquire, powerd disappearing/reappearing, conversions, timers idle |
| `test_sensorslab_qml` | offscreen 320x360 load of the real QML with no warnings, list shows only present sensors and starts nothing, tap opens a page and back returns, every sensor page at three text sizes (layout rules: opaque text, nothing disabled, no overlap or clipping), route leave / screen off stops sampling, calibrate flow, sea-level actions, permission denied, recording, unreachable service, empty list |

## Not verifiable on the host

- Real SensorFW getters and the powerd lease on the watch (host tests use a
  fake bus; struct layouts come from the image sysroot headers).
- Accelerometer unit auto-detect, gyro (mdps) and pressure (Pa) conversions and
  the compass level meaning on the real driver.
- Tap-to-first-frame time on the watch (host figure is the logic path only).
- The full AsteroidApp target (`fitnessruntime.cpp` wiring was only
  syntax-checked on the host).
- Sampling power cost: expected to be zero while idle by construction, but not
  measured.
