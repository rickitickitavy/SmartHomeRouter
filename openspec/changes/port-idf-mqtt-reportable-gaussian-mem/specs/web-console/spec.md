# Spec Delta: web-console

## MODIFIED Requirements

### Requirement: Reportable data editor
The device parameter dialog SHALL let the operator edit `reportableData` rows (cluster, attribute, type) for Zigbee and MQTT devices, with add/remove controls and a maximum of 16 rows. Save SHALL persist the list. Create MAY show rows prefilled from auto-fill; Cancel of an unsaved create SHALL NOT leave a stored device. After a successful save of an MQTT device with Zigbee protocol enabled, reopening Edit SHALL show the saved `reportableData` rows in the table (not an empty table when rows were saved).

#### Scenario: Edit and save
- **WHEN** the operator adds a temperature row and Saves
- **THEN** the stored device includes that reportable row after reload

#### Scenario: MQTT Zigbee-protocol reopen shows rows
- **WHEN** the operator saves an MQTT Zigbee-protocol device with two reported-data rows and later opens Edit for that device
- **THEN** the reportable-data table shows those two rows

### Requirement: History chart smooth defaults without EMA
On both the operator and simple-user history chart UIs, numeric smooth MUST use **Gaussian-weighted** window smoothing only (no flat average as the offered algorithm). EMA MUST NOT be offered or applied. When the history chart opens, Smooth MUST be unchecked by default and the samples field MUST default to **3**. The same defaults and EMA removal MUST ship on both pages.

Let `U` be the operator-entered samples value (`U ≥ 1`). The real window length MUST be `N = 2U + 1`. Weights MUST be a Gaussian with the center sample at the middle of the window (`x = 0`) and the first and last samples at `x = ±1/10` (σ = 1: `w = exp(-0.5 · x²)`). Each charted point MUST be the weight-normalized sum of available neighbors in that window (edge truncation renormalizes).

#### Scenario: Defaults on open
- **WHEN** a user opens history for a numeric binding on either page
- **THEN** Smooth is unchecked and the samples field shows 3

#### Scenario: No EMA control
- **WHEN** Smooth is enabled on the history chart
- **THEN** there is no Ema/EMA type option and smoothing uses the Gaussian window described above

#### Scenario: Window length from user samples
- **WHEN** Smooth is enabled and the samples field is 2
- **THEN** the smoother uses five underlying samples (`2·2+1`) with the center weight on the middle sample

#### Scenario: Edge weight at one tenth
- **WHEN** Smooth is enabled with samples `U`
- **THEN** the first and last weights of the full window correspond to `x = ±1/10`, not `±2/3`
