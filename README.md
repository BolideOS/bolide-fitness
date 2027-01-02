# bolide-fitness

Workout and health UI for BolideOS. This process is a client of
`bolide-powerd`; it does not own physical sensors, GPS, workout timers, or
authoritative health/workout persistence.

## Embedding

`bolide-fitness` provides one embeddable `BolideFitness::FitnessRuntime`.
The standalone launcher module creates that runtime, while shell consumers
load the canonical `Item` root at `qrc:/qml/FitnessView.qml`. The resource,
runtime QML singletons, and all fitness managers are linked into the
versioned `libbolide-fitness.so.1` shared library.

```cmake
find_package(BolideFitness 1 CONFIG REQUIRED)

target_link_libraries(bolide-shell
    PRIVATE BolideFitness::FitnessRuntime)
```

The installed public header is available as either
`<bolide-fitness/fitnessruntime.h>` or `<fitnessruntime.h>` through the
target's public include directories. A pkg-config consumer can use:

```sh
pkg-config --cflags --libs bolide-fitness
```

That contract exposes Qt Core/QML/Quick/DBus/XML, AsteroidApp, MLite, and
SQLite as transitive requirements and supplies a `-lbolide-fitness` link.
The installed CMake package also defines
`BolideFitness_QML_ENTRY_URL` and
`BolideFitness_STANDALONE_QML_ENTRY_URL`, plus
`BolideFitness_GLANCE_QML_ENTRY_URL` for the reusable compact information
card at `qrc:/qml/components/FitnessGlanceCard.qml`.

Initialize the runtime before loading QML, attach the host `QQuickWindow`,
and keep the runtime alive for as long as the fitness root is alive:

```cpp
#include <bolide-fitness/fitnessruntime.h>

BolideFitness::FitnessRuntime runtime(
    BolideFitness::FitnessRuntime::Options::fromEnvironment());
if (!runtime.initialize())
    return 1;

view->setSource(BolideFitness::FitnessRuntime::qmlEntryUrl());
runtime.attachWindow(view);
```

When `BOLIDE_FITNESS_DATA_DIR` is absent, the runtime always uses the
canonical GenericDataLocation subdirectory `bolide-fitness`; embedding it
does not retarget pending imports or legacy-history reads to the host
application's data directory.

The runtime installs the locale-specific `bolide-fitness` translator for
standalone and embedded consumers, then falls back to the packaged British
English catalog. `BOLIDE_FITNESS_TRANSLATION_DIR` can override the default
`/usr/share/translations` directory for installed-package and UI tests.

`main.qml` remains the standalone `Application` wrapper. It is deliberately
thin and only hosts `FitnessView`; embedding code must use the `FitnessView`
URL directly. The `/usr/lib/bolide-fitness.so` invoker module contains only
that standalone bootstrap and links the reusable versioned library.

## Wellness check

`WellnessPage.qml` takes one quiet minute: `WellnessCheck` reads the pulse
once a second and the accelerometer ten times a second through powerd's sensor
leases, and both stop when the minute is over, the page closes or the screen
goes dark. Nothing runs at any other time. The minute starts at the first real
pulse. The screen is held on with a powerd display lease, released 15 s after
the check so the result can be read, or at once when the page is left.

- Pulse: the middle value of the minute, its lowest and highest reading, and
  how it compares with the person's own earlier checks of the last 30 days
  (from the fourth day on). It is never compared with other people.
- Breathing: the stomach tilts a resting watch hand with each breath; an
  autocorrelation finds the rhythm. Without a clear one it says "Not clear"
  rather than guess.
- Beside it: last night's sleep, readiness and the resting pulse, when known.

The newest check of each day is kept as a `daily_metric` named
`wellness_check`. There is no blood oxygen, ECG, stress or beat-to-beat
reading: the sensors the system offers cannot give them.

## Glance cards

The runtime seeds value-backed, pinnable cards before the Fitness page is
opened and publishes them through `org.bolide.fitness.Glances`. Stable IDs and
detail-page IDs are:

- `recent-activity` -> `workouts`
- `training-readiness` -> `readiness` (the shell glance opens its own Readiness
  detail from the record's "Bolide Readiness v1" score; the Fitness `readiness`
  page still shows the older `ReadinessScore`, see `READINESS_RESEARCH.md` §4)
- `training-status` -> `trends`
- `sleep` -> `sleep-overview`
- `activity` -> `steps-history`
- `heart-rate` -> `heart-rate-history`
- `steps` -> `steps-history`
- `hrv-status`, `stress`, `respiration`, `calories`, and `floors-climbed`
  -> `body-metrics`
- `distance` and `altitude` -> `workouts`
- `body-battery` -> `readiness`
- `recovery-time` and `endurance` -> `trends`
- `wellness` -> `wellness-check` (today's result, else "Check now")
- `sensors-lab` -> `sensors-lab-detail`
- `health` -> `health` (last workout and last night's sleep)

Each map includes `id`, `pageId`, `route`, `title`, `value`, `unit`, `label`,
`available`, `progress`, `visualization`, optional `scale`/`barSegments`, `detailUrl`,
`cardUrl`, `pinnable`, and `sortOrder`. The shell's compact glance layouts
(`bolide-shell/README.md`) also read these additive fields, each present only
for the glances that need it: `goal` (steps, calories, floors-climbed),
`metric` + `hasBaseline` (the raw number a scale glance positions its notch
with: heart rate as a percentage of the maximum, readiness, stress, VO2 max,
HRV as a ratio to its 30-day baseline), `score` + `durationMinutes` (sleep),
`valueLeft` + `valueRight` (recent-activity: distance and duration), and
`items` (health). `barSegments` entries gain a `stage` key and, when the
summary carries a `stage_timeline`, follow the night in time order. The goals
and the default maximum heart rate are named constants in
`src/domain/glancemodel.h`; no new sampling, timers or background work is
involved. A host renders
`qrc:/qml/components/FitnessGlanceCard.qml` and calls
`FitnessRuntime.requestGlance(pageId)` from the card tap to enter the
canonical detail route. Production cards use authoritative cached/runtime
values or an explicit unavailable state; no simulation is enabled by the
runtime default.

`FitnessView.openGlance(pageId, returnToHost)` also returns whether a route was
accepted. The optional host flag makes its Back action emit
`glanceBackRequested()` while leaving Fitness at level 2; the legacy one-argument
call keeps normal `FitnessView` Back behavior.

The embedded glance cards refresh through powerd's read-only
`GetHealthSummary` only when the glance panel becomes visible. A 30-second
in-memory cache coalesces repeated swipes; no sensor lease, wake timer or
continuous UI timer is created. Steps are the sum of persisted quality-zero
hardware-counter deltas for the current local day, HR is the latest genuine
persisted sample, activity is the persisted ten-minute step window plus
powerd's reported classification state, and sleep phases come only from the
latest accepted `sleep_session` record. Loading, empty, unavailable and invalid
authority replies remain explicit.

## Read-only health history

The heart-rate and step cards open `heart-rate-history` and `steps-history`
respectively. Both route to the same `HealthHistoryPage.qml` and select `hr` or
`steps` from the screen record. Only the visible, displayed route acquires a
history demand; adjacent preloaded screens do not mutate the shared selection or
start a read.

Heart-rate history shows the latest 100 persisted readings. Step history shows
the last 24 hours as 10-minute buckets from `GetHealthDataAggregated` (the raw
step rows are 1-5 step deltas, so the latest 100 cover only minutes), plus the
latest counter-reset and miss markers.

History is loaded read-only from powerd through bounded asynchronous
`GetHealthLatest` calls. The page can request at most 100 `hr` or `steps` rows
plus their bounded miss markers, and step counter-reset markers; successful
snapshots are cached for 30 seconds. Heart-rate misses are events rather than
invented readings, gaps remain visible, and every step value is a hardware
counter delta. The UI labels misses, counter resets, and gaps and explicitly
states that no sensor is started.
History charts reserve room for scaled axis labels and keep data marks inside
the plot, including step bars at the first and last timestamps.
Adjacent pages are visible only while navigating so their text cannot
overlap the active history page after a direct jump from a glance.

Sleep history can show saved records, but the normal Fitness runtime has no
overnight recording backend yet. The Sleep detail states that limitation
instead of offering a Start action that cannot acquire sensors.

## Adaptive watch UI

Every canonical Fitness page and reusable glance imports
`org.bolide.fitnessui 1.0`, a Fitness-local `UiScale` wrapper registered by
`FitnessRuntime` (`qml/FitnessUiScale.qml`). It layers the shell's readable
2x/2.25x/2.5x text tiers and a 1.5x control multiplier on top of the shared
`org.bolide.ui 1.0` singleton, which still owns the user's tier and font
family; text above 20 px tapers toward 1.25x so large workout and score
figures stay on screen. `AdaptiveLabel` applies `UiScale.textPx()` and the
selected font family and only shrinks when a single word is wider than the
label, while interactive targets use `UiScale.controlPx()` so
the standard, large and extra-large control policies never shrink below their
44/52/60 px minimums. This process consumes the shared shell-owned
`/org/bolideos/settings/text-size`, `control-size`, and `font-family` values;
Fitness does not duplicate preference controls.

At larger text/control combinations, pinned workouts and metric grids stack,
selectors wrap, and fixed-height route elements grow from their measured
content. Long pages remain scrollable, while workout start/settings and active
data controls reserve space for the final action. The installed runtime
consumer exercises the 19 glance routes, all workout picker/pin/start/settings
routes, six detail pages, four active data screens, pause/resume, back
navigation, no-data states and mixed/maximum settings at 320x360. It audits
visible text clipping, minimum touch targets and long-label reflow.
The Readiness, Heart Rate History and Step History pages opened from shell
glances use an 18 px minimum base size for supporting text. History tabs
wrap within the page width and grow with their labels.

## Workout ownership

`WorkoutManager` assumes this D-Bus contract:

- Service: `org.bolideos.powerd`
- Object: `/org/bolideos/powerd`
- Interface: `org.bolideos.powerd.ProfileManager`
- Methods: `StartWorkout(string type) -> bool`, `PauseWorkout() -> bool`,
  `ResumeWorkout() -> bool`, `StopWorkout() -> bool`,
  `GetWorkoutState() -> string json`, `GetWorkoutProfiles() -> string json`,
  `SetWorkoutProfile(string type, string profileId) -> bool`, and
  `GetProfiles() -> string json`
- Workout imports: `ImportWorkout(string envelopeJson) -> string replyJson`
- Authoritative reads: `GetRecentWorkouts(int limit) -> string jsonArray`
  `GetWorkout(string sessionId) -> string replyJson`, and paged
  `GetWorkoutSamples(string sessionId, int offset, int limit) -> string`
  for complete imported-workout verification/export.
- Signals: `WorkoutStateChanged(string json)` and
  `ActiveProfileChanged(string id, string name)`

Before start, fitness reads the exact workout mapping and calls
`SetWorkoutProfile(type, profileId)` followed by `StartWorkout(type)`. The
workout identifier is never normalized: `hike` remains `hike`. A rejected
profile or start leaves the UI inactive.

The state JSON may contain:

```json
{
  "active": true,
  "paused": false,
  "session_id": "powerd-session-id",
  "workout_type": "hike",
  "profile_id": "low_power",
  "elapsed_seconds": 60,
  "source": "powerd",
  "persistence_authoritative": true,
  "metrics": {
    "heart_rate": 120,
    "distance_m": 90.0,
    "elevation_gain_m": 2.5,
    "altitude_m": 100.0,
    "calories": 8,
    "steps": 120,
    "current_pace": 375.0,
    "speed_mps": 2.67,
    "latitude": 48.8566,
    "longitude": 2.3522
  },
  "hr_history": [
    { "timestamp": 1770000000000, "bpm": 120 }
  ],
  "recent_workouts": []
}
```

State is queried once on launch and every five seconds only while the app
window and display are active. `WorkoutStateChanged` subscriptions are also
disabled while hidden, and visible signal updates are decimated to the same
cadence. Closing the fitness process never calls pause or stop.
Closing and reopening the embedded Workouts view performs a fresh state read:
the same powerd `session_id`, workout type and metrics return without an extra
`StartWorkout` or `StopWorkout`. If powerd is unavailable, polling and
mutations remain disabled and any retained active values are explicitly
labeled last-known until D-Bus reconnects and state is read back.

Definitive `bool=false` replies are treated as rejection. Any D-Bus timeout,
transport error, or malformed reply is treated as ambiguous: further mutations
are suppressed and fitness queries `GetWorkoutState` (and the profile map for
policy changes) before it exposes a retry path. The expected state remains
the source of truth. Pause/resume/stop reconcile against the same
server-generated `session_id`; the current boolean contract deliberately has
no caller operation ID, so it is not retried automatically.

## Cold-start profiling

The production `main.cpp` exposes an opt-in phase trace without changing the
installed runtime defaults:

- `BOLIDE_FITNESS_STARTUP_TRACE=1` logs `FitnessStartup` phases in milliseconds.
- `BOLIDE_FITNESS_STARTUP_SERIAL_MODE=1` restores the previous pre-window
  initialization order for an exact A/B comparison.
- `BOLIDE_FITNESS_STARTUP_EXIT_AFTER_FIRST_FRAME=1` exits after the rendered
  first frame for bounded measurement.
- `BOLIDE_FITNESS_STARTUP_EXIT_AFTER_DEFERRED=1` verifies post-frame
  initialization completed before exiting.

Only config/workout reconstruction stays on the critical path. Profile caches,
health history, analytics, models, companion/Gadgetbridge services and the
legacy audit are initialized after `frameSwapped`; the audit is additionally
idle-delayed by 15 seconds. An embedded runtime accepts that frame only while
the actual Fitness view is visible: a compositor frame from Home or the glance
list cannot start the deferred queue. The glance health authority uses bounded
direct D-Bus messages, without blocking interface introspection. Week/SensorFW
ownership and workout recovery still come from powerd, not local inference.

Gadgetbridge intentionally remains uninitialized through the first-frame
deferred queue. BLE signal subscriptions are installed only in the same
existing 15-second idle path as the legacy audit, after Workouts and the rest
of the Fitness view have already painted. Initialization never introspects
the remote BLE service; later writes use a direct bounded D-Bus message. The
30-minute auto-sync timer remains stopped until an actual BLE
`ConnectionChanged(true)` event, so an initialized but disconnected warm
Fitness runtime does not add an idle wake.

Imported `sleep_session` and `daily_metric` history is paged into the
30-second health cache with bounded asynchronous D-Bus calls. The deferred
`health_data` task starts that prefetch and hydrates sleep, readiness and body
metrics only after both cache requests finish (successfully or with an
explicit failure). Health-model cache reads never issue synchronous D-Bus
calls: unavailable, timed-out or malformed authority replies leave the
read-only legacy fallback intact.

To build the exact production entry point as an uninstalled ARM benchmark
executable, configure with `BUILD_STARTUP_BENCHMARK=ON`; the installed
`bolide-fitness.so` is unchanged. `BOLIDE_FITNESS_CONFIG_DIR`,
`BOLIDE_FITNESS_MODEL_DIR`, and `BOLIDE_FITNESS_DATA_DIR` allow the same
executable to use a synthetic read-only source fixture. No browser is involved.

The legacy `fitness.db` is opened through SQLite read-only mode. It is only a
migration source and explicitly labeled legacy cache for old history, health,
profile and settings reads. All create/update/delete APIs return failure without
issuing SQL writes; the source is never renamed or migrated in place.

Companion `PushWorkout(workout, samples)` returns a `QVariantMap` with an
explicit `status` (`accepted`, `retryable`, or `failure`), `authoritative`,
`retryable`, and queue/session identifiers. It never returns a local workout ID
as success. A bounded 100-entry, 256 KiB-per-item JSON spool in
`pending-workout-imports-v1/` keeps the exact payload and an SHA-256 idempotency
key. It is not a database or production read store. Pending and failed entries
remain readable under negative `record_id` values
and are included in legacy/pending history, GPS reads, FIT/TCX/GPX export, and
Gadgetbridge sync; they never enter the authoritative `workouts` table.

The queue replays to `ImportWorkout` on startup, explicit sync, and service
availability. It is acknowledged only when the reply contains:

```json
{
  "accepted": true,
  "persistence_authoritative": true,
  "session_id": "powerd-session-id"
}
```

Ambiguous replies retain the row and replay with the same key. After an
authoritative ACK, the outbox entry is removed because powerd's workout store is
the sole production source; subsequent history, detail, sample, completion and
export reads use `GetRecentWorkouts`/`GetWorkout`. Queue-cap exhaustion is
returned as retryable so the sender retains its copy.

`GetRecentWorkouts` returns authoritative state summaries (server cap 500).
`GetWorkout` returns `{found, workout, samples, truncated, max_results}`.
`samples` contains `heart_rate`, `steps`, and `raw`; each group uses
`{ts,value,quality,source,source_ts,metadata}`, is globally capped at 1,000
rows, and is returned oldest-to-newest. The companion session-read API preserves
powerd `found/error/retryable/truncated/max_results`; it does not turn
not-found, unavailable, invalid state, or truncated data into success. Export
rejects truncated authority data instead of emitting a partial file.

The companion merges only explicitly labeled legacy `fitness.db` migration rows
or still-pending imports with this authority view. Gadgetbridge's production
workout path uses powerd history/detail only; negative pending queue IDs remain
available for lossless offline companion handoff.

Workout completion/notification delivery is not owned by the fitness process.
Powerd (or the cross-repository alarm/sync owner) must provide it independently
of the UI lifetime.

## Legacy unified-storage migration

Startup audits the read-only legacy source and writes only a non-authoritative
JSON report under `legacy-migration-v1/`. The audit records source and sidecar
byte hashes, SQLite schema DDL fingerprint, `user_version`, per-kind row counts,
per-row stable source IDs/SHA-256 payload hashes, kind checksums, and
`source_stable`/`rows_complete`/missing-table state. Prepared migration batches
return in memory with `migration_version`, `kind`, cursor, source checksum,
rows, and batch checksum; reports persist only summaries, not copied health data.
If `fitness.db` is absent from the Fitness data directory, the reader checks
the historical `bolide-fitness/fitness.db` subdirectory. It opens that source
in place; it does not move the database, its WAL, or old migration metadata.

Supported legacy preparation kinds are `workout`, `sleep_session`,
`daily_metric`, `user_profile`, and optional historical `sync_import`. A workout
batch includes its samples, GPS rows and computed metrics. The original source
is hashed before/after preparation and remains open and readable.

Workouts use `ImportWorkout` schema version 2 with one exact manifest plus
ordered append chunks. The canonical payload is
`{workout,workout_metrics,samples}`; `total_payload_sha256` hashes that compact
QJson object, while each `chunk_sha256` hashes its compact sample array.
`manifest_sha256` covers the compact manifest with that field omitted. Every
operation preserves `source_id`, `source_hash`, and `legacy_source_id`.

Each chunk is bounded below the existing 256 KiB D-Bus import limit. The
manifest remains non-authoritative. Append ACKs are accepted for the expected
operation/index/hash/count and become authoritative only for `committed`.
Ambiguous replies replay the identical manifest/chunk bytes idempotently.

After commit, fitness calls `GetWorkout(sessionId)` and explicitly inspects
`truncated`, then pages `GetWorkoutSamples(sessionId, offset, limit<=500)`
until `truncated=false`. It requires exact identity, metadata,
`workout_metrics`, chunk/sample counts, page cursors, original sample order and
the recomputed total payload hash before advancing the workout cursor. A
missing/partial/mismatched/truncated page or readback never removes or advances
the source row.

The remaining health kinds use these additive powerd methods on
`org.bolideos.powerd.ProfileManager`:

- `ImportLegacyHealthBatch(string batchJson) -> string replyJson`
- `GetImportedHealthRecord(string destinationId) -> string replyJson`
- `GetImportedHealthRecords(string kind, int offset, int limit) -> string`

Each batch has `migration_version=1`, one supported kind, a cursor and limit no
greater than 100, stable source path/file hashes, rows, `row_count`, state,
`contract_available=true`, and `batch_sha256`. Each row is
`{kind,source_id,source_hash,payload}` where `source_hash` is SHA-256 over the
compact QJson payload object. The batch hash is SHA-256 over the compact QJson
object with only `batch_sha256` removed.

Migration never advances a kind cursor from an `accepted` reply alone. Fitness
validates the full ACK (batch/source hashes, source IDs, copied/skipped/failed
counts, cursor and destinations), then reads every returned destination with
`GetImportedHealthRecord` and checks its kind, source/payload hashes, payload,
destination and persisted status. Only then is the cursor checkpoint committed.
Ambiguous transport/readback failures retry the identical row/source/batch
hashes. The source database and all its sidecars remain untouched.

## Live health authority

Live `sleep_session`, `daily_metric`, `user_profile`, and `sync_import` records
use the same generic powerd endpoint. Completed sleep analysis, body/daily
metrics, readiness (when its explicit authoritative policy is enabled),
companion profile changes, daily history pushes, and real-time companion sync
all enqueue through `HealthRecordManager`; no source code calls the legacy
database write API.

`pending-health-records-v1/` is a separate atomic JSON spool, bounded to 100
entries and 256 KiB per exact batch. It is not a production read store and is
not a SQLite database. A spool entry is removed only after authoritative
destination readback. Queue-full entries remain retryable, permanent payload
conflicts are explicit failures, and an unavailable/ambiguous authority keeps
the exact batch for restart or explicit sync replay.

Production health reads query `GetImportedHealthRecords` and page through its
bounded (500-row) contract. Powerd records are labeled `source=powerd` and
`authoritative=true`. A read-only `fitness.db` record is used only as a
fallback/cache, is labeled `fitness_legacy_cache`, and never overrides an
authoritative record with the same date/metric or sleep identity. Companion,
trend/readiness, sleep/body, profile and Gadgetbridge read paths all use this
rule.

## Explicit simulation

Physical SensorFW, IIO, GPS, and direct sensor polling are not available from
fitness. Missing IIO on a physical Beluga is reported as unavailable; it never
enables simulation.

Simulation must be requested explicitly:

```sh
bolide-fitness --simulate-sensors
# or
BOLIDE_FITNESS_SIMULATE=1 bolide-fitness
```

Simulated mode is labeled in the UI and never claims authoritative
persistence. The generic health manager rejects simulated enqueue requests
before the spool, and `ReadinessScore` defaults to read-only with recompute
disabled, so derived simulated sleep/body data cannot write `readiness_score`.
It is intended for emulator/UI work, not physical-device acceptance.

## Focused tests

With a configured build directory:

```sh
cmake --build <build> \
  --target test_datapipeline test_workoutmanager test_companion
ctest --test-dir <build> \
  --output-on-failure -R 'test_(datapipeline|workoutmanager|companion)'
```

The tests cover rejected/offline starts, side-effect-then-reply-loss
reconciliation, duplicate suppression, stable-session late completion,
unavailable import replay/ACK, idempotent queue/no-drop, queue bounds, all
authoritative detail failure classes, 500-history/1,000-sample bounds and
truncation, reopen reconstruction, pause/resume, display gating, exact `hike`
handling, authoritative and pending export/Gadgetbridge reads, simulated
readiness no-persistence, explicit simulation, all four generic health kinds,
exact row/batch hashes, per-destination readback, duplicate/ambiguous retry,
spool reopen/capacity, legacy migration cursor gating, live companion/profile/
daily/sync production, >256 KiB multi-chunk workouts, >1,000-sample
`truncated` detail plus complete paged readback, stable legacy-source
deduplication, metadata/workout-metric round trips, and the absence of
duplicate direct database writes.

The installed-package consumer under `tests/runtime-consumer` is a separate
CMake project. It links `BolideFitness::FitnessRuntime` with
`--no-undefined`, verifies the canonical data path, registers and retains all
QML singletons, checks the embedded resources, and constructs both
`FitnessView` and the standalone `main.qml` root. It verifies both direct
history widget routes and host-return Back semantics, then audits the actual
loaded history pages and HR/step chart fixtures at 320x360 under standard,
extra-large, and mixed text/control profiles.

The `test_workoutmanager` entry point runs in `dbus-run-session` when that tool
is available. Its real-transport reopen regression registers the production
`org.bolideos.powerd.ProfileManager` contract on D-Bus, checks initial state
reconstruction and hidden/reopened metric refresh, verifies unregister and
re-register recovery, and fails on any implicit `StartWorkout` or
`StopWorkout`.
