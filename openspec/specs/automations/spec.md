# automations Specification

## Purpose

Host-side automations that watch selected devices for status value changes and/or an optional TIMER countdown, evaluate nested condition trees, and run device commands or automation control actions when those conditions are true.

## Requirements

### Requirement: Automations persist on the host
The host MUST persist automations in its store. Each automation MUST have a unique `name`, an optional `title` (MAY be empty; not required for new edits), an optional `group` string, an `active` flag, a condition-enable flag, a `debug` flag, a TIMER complex attribute (persisted fields), a listening-devices list, a root condition (MAY be empty when TIMER `use` is true or when condition enable is false), and an ordered actions list. After reboot the same definitions MUST load. The slave MUST NOT store or evaluate automations. Runtime TIMER fields `counting` and `timeLeft` MUST NOT be persisted as settings. An omitted or empty `group` MUST be treated as ungrouped (UI label **Not in group**).

#### Scenario: Survives host reboot
- **WHEN** an automation is saved with a group and the host reboots
- **THEN** that automation’s name, group, active, condition-enable, debug, TIMER persisted fields, listeners, condition, and actions are still present

#### Scenario: Empty group is ungrouped
- **WHEN** an automation is saved with an empty `group`
- **THEN** the host stores it as ungrouped and list/filter UIs place it under **Not in group**

#### Scenario: Timer runtime not persisted
- **WHEN** an automation is counting down and the host reboots
- **THEN** `counting` and `timeLeft` are not restored from settings (countdown is not running until started again)

### Requirement: TIMER attribute
Each automation MUST expose TIMER with: `use`, `counting`, `timeLeft` (seconds), `autoRestart`, `startOnBoot`, and `defaultTime`. `use`, `autoRestart`, `startOnBoot`, and `defaultTime` are settings. `counting` and `timeLeft` are runtime-only. When `use` is true, countdown reaching zero MUST be a trigger that evaluates conditions. When `active` changes from false to true and `use` is true and `autoRestart` is true and `defaultTime` is set, the host MUST load `defaultTime` into `timeLeft` and start countdown (`counting` true). When `active` changes from false to true and `use` is true and `startOnBoot` is true and `defaultTime` is set, the host MUST likewise start countdown from `defaultTime` (even if `autoRestart` is false). After a countdown finishes and evaluation is attempted, if `autoRestart` is true and `defaultTime` is set, the host MUST reload `defaultTime` and start countdown again. When `use` and `startOnBoot` are true, the host MUST still start eligible timers once ~20 seconds after boot as today.

#### Scenario: Timer expiry triggers evaluation
- **WHEN** an active automation has TIMER `use` true, is counting, and `timeLeft` reaches zero
- **THEN** the host evaluates that automation’s conditions

#### Scenario: Active edge starts timer via startOnBoot
- **WHEN** an automation with TIMER `use` true, `startOnBoot` true, `autoRestart` false, and `defaultTime` 40 becomes active
- **THEN** countdown starts with 40 seconds remaining

#### Scenario: Active edge starts timer via autoRestart
- **WHEN** an automation with TIMER `use` true, `autoRestart` true, and `defaultTime` 60 becomes active
- **THEN** countdown starts with 60 seconds remaining

#### Scenario: Auto restart after finish
- **WHEN** countdown finishes for an automation with `autoRestart` true and `defaultTime` 30
- **THEN** after evaluation is attempted the countdown starts again with 30 seconds

### Requirement: Time change minute trigger
Each automation MUST persist a boolean Time change trigger (default false when omitted). When true and the automation is active, the host SHALL evaluate that automation once per local wall-clock minute at second 00 (host local time after Hardware UTC offset / NTP). That evaluation SHALL run actions when the condition tree is enabled and true (or when condition enable is false, treat condition as true), without requiring a device listen event. Min-trigger-interval, when set, still applies. Wall clock MUST be sane before a minute tick is honored.

#### Scenario: Fires at minute boundary
- **WHEN** an active automation has Time change true, condition enable true, a true time-of-day condition, and local time advances from 08:00:59 to 08:01:00
- **THEN** the host evaluates that automation on that minute tick and runs its actions

#### Scenario: Inactive skips tick
- **WHEN** an automation has Time change true but `active` is false
- **THEN** the host does not run its actions on the minute tick

#### Scenario: No sane clock skips tick
- **WHEN** host wall clock is not sane and Time change is true
- **THEN** the host does not treat that moment as a schedule tick

### Requirement: Time-of-day condition comparisons
A condition comparison MAY target Current time **time of day**. The compare value MUST be `HH:MM` (24-hour, local). Allowed compare ops are GREATER, EQUAL, and LESS. Evaluation MUST use host local time of day at minute resolution (seconds ignored / treated as 00). Legacy stored values `HH:MM:SS` MUST load by truncating to `HH:MM`.

#### Scenario: Equal at scheduled minute
- **WHEN** local time is 07:30 and a comparison is Current time time-of-day EQUAL `07:30`
- **THEN** that comparison is true

#### Scenario: Greater after threshold
- **WHEN** local time is 18:05 and a comparison is Current time time-of-day GREATER `18:00`
- **THEN** that comparison is true

#### Scenario: Legacy seconds truncated
- **WHEN** an older automation loads a Current time value `08:15:30`
- **THEN** the host treats it as `08:15` for persistence and comparison

### Requirement: Day-of-week condition comparisons
A condition comparison MAY target Current time **day of week**. The compare value MUST be an integer 1–7 where Monday=1 and Sunday=7. Allowed compare ops are GREATER, EQUAL, and LESS using that numeric order. Evaluation MUST use host local calendar day.

#### Scenario: Equal Monday
- **WHEN** local weekday is Monday and a comparison is day-of-week EQUAL `1`
- **THEN** that comparison is true

#### Scenario: Sunday is 7
- **WHEN** local weekday is Sunday and a comparison is day-of-week EQUAL `7`
- **THEN** that comparison is true

#### Scenario: Greater midweek
- **WHEN** local weekday is Wednesday (3) and a comparison is day-of-week GREATER `1`
- **THEN** that comparison is true

### Requirement: Schedule automation save validation
When Time change is true, the host MUST require condition enable true, at least one complete time-of-day or day-of-week comparison in the condition tree, and at least one action. Listening devices MAY be empty. The host MUST reject saves that violate this. When Time change is false, existing TIMER / listen / condition validation rules remain unchanged.

#### Scenario: Time change with time condition and action saves
- **WHEN** the operator saves an automation with Time change true, condition enable true, one time-of-day EQUAL condition, one action, and no listeners
- **THEN** the host accepts the save

#### Scenario: Time change without time condition rejected
- **WHEN** the operator saves an automation with Time change true, condition enable true, only a device status comparison, and actions present
- **THEN** the host rejects the save

#### Scenario: Time change without action rejected
- **WHEN** the operator saves an automation with Time change true and a valid time-of-day condition but no actions
- **THEN** the host rejects the save

### Requirement: Timer-only and non-timer validation
When TIMER `use` is false and Time change is false, the automation MUST have at least one listening device and, when condition enable is true, at least one condition; the host MUST reject saves that violate this. When TIMER `use` is true, or when condition enable is false, the automation MAY have no conditions; an empty or disabled condition MUST evaluate as true so the automation can run when triggered. When TIMER `use` is true, the automation MAY have no listening devices. When Time change is true, schedule automation save validation applies instead of the listen-required non-timer rule.

#### Scenario: Timer-only automation
- **WHEN** an active automation has TIMER `use` true, no listeners, no conditions, and the countdown finishes
- **THEN** the host treats conditions as true and runs its actions

#### Scenario: Non-timer requires listen and condition
- **WHEN** the operator saves an automation with TIMER `use` false, Time change false, condition enable true, and empty listeners
- **THEN** the host rejects the save

#### Scenario: Condition disabled without tree
- **WHEN** the operator saves an automation with condition enable false and an empty condition tree
- **THEN** the host accepts the save if other validation rules pass

#### Scenario: Time change uses schedule validation
- **WHEN** the operator saves with Time change true, TIMER `use` false, no listeners, a complete time-of-day condition, condition enable true, and one action
- **THEN** the host accepts the save under schedule validation

### Requirement: Optional condition enable flag
Each automation MUST persist a boolean that enables the condition tree (default true for existing automations that omit the field). When that flag is false, the host MUST NOT require a condition tree on save and MUST treat the automation’s condition as true whenever a trigger would evaluate it. When the flag is true, existing validation for non-empty conditions still applies together with TIMER rules.

#### Scenario: Disabled condition on timer finish
- **WHEN** an active automation has condition enable false, TIMER `use` true, and the countdown finishes
- **THEN** the host runs its actions without requiring a condition tree

#### Scenario: Omitted flag defaults true
- **WHEN** an older automation JSON without the condition-enable field loads
- **THEN** the host treats condition enable as true

### Requirement: Debug logs trigger and condition values
Each automation MUST persist a `debug` boolean (default false when omitted). When `debug` is true and the host evaluates that automation for a listening trigger or TIMER finish, it MUST emit log lines that include the values used for listener/trigger matching and for each comparison involved in condition evaluation (or note that condition enable is false). Those lines MUST appear in the same firmware log path operators read from System → Log.

#### Scenario: Debug on condition compare
- **WHEN** Debug is true, a listening device changes, and a comparison reads a live status value
- **THEN** the log includes that automation’s name and the compared live value (and compare target) for that evaluation

#### Scenario: Debug off stays quiet
- **WHEN** Debug is false and a listening device changes for that automation
- **THEN** the host does not emit those per-value debug lines for that evaluation

### Requirement: Listen entry event type Change or Any value

Each listening entry MUST persist an event type of `change` or `any`. The UI MUST present these as **Change** and **Any value**. When the field is omitted on load, the host MUST treat it as `change`. New listen rows MUST default to `change`.

#### Scenario: Default change

- **WHEN** an older automation JSON has a listener without `eventType`
- **THEN** the host treats that listener as `change`

#### Scenario: Persist any

- **WHEN** the operator saves a listener with Event type **Any value**
- **THEN** export/reload still has `eventType` `any` for that listener

### Requirement: Event type gates same-value status triggers

For a listening entry with event type `change`, the host MUST NOT start status-path evaluation for that listener when the bound status value is equal to the previously stored value for that scope. For event type `any`, the host MUST still allow evaluation for that listener on a matching status report even when the value is unchanged (including discrete ON/OFF, LEAK/DRY, covering move). TIMER expiry and current-time polling are unchanged by this field.

#### Scenario: Change ignores same DRY

- **WHEN** a listener has event type `change`, param status, and the IAS Zone device re-reports DRY equal to the previous status
- **THEN** that automation is not evaluated for that report via that listener

#### Scenario: Any value accepts same DRY

- **WHEN** a listener has event type `any`, param status, and the IAS Zone device re-reports DRY equal to the previous status
- **THEN** the host still evaluates that automation for that report

### Requirement: Listening devices gate status-change evaluation

Each listening entry MUST identify a registered device and MAY specify a cluster, a known parameter, and/or an attribute id. The host MUST evaluate an active automation on a status-change trigger only when a listening device’s relevant status matches the bound scope (parameter/attr when set, else cluster when set, else any status for that device) **and** that listener’s event type allows the report (`change` requires a value change; `any` allows same-value re-reports). The previous blanket exception that always re-notified discrete statuses for every listener is replaced by per-listener event type. If a listener has a cluster (and no tighter attr/param), only changes for that cluster MUST trigger that automation via the status path. TIMER expiry MUST still evaluate when `use` is true even if no listener matched.

#### Scenario: Same value ignored under Change

- **WHEN** a listening device reports a status equal to its current status and the matching listener event type is `change`
- **THEN** no automation condition check runs for that report via that listener

#### Scenario: Discrete same value under Any value

- **WHEN** a listening IAS Zone device re-reports DRY equal to the previous status and the matching listener event type is `any`
- **THEN** the host still evaluates that automation

#### Scenario: Cluster filter

- **WHEN** a listener specifies cluster X and the device changes status for cluster Y
- **THEN** that automation is not evaluated for that change via the status path

#### Scenario: Any status when unbound

- **WHEN** a listener has no cluster and no param/attrId and any status value for that device changes (event type `change`)
- **THEN** the host evaluates that active automation’s condition

### Requirement: Condition trees use comparisons and containers
A condition MUST be a comparison or a container. Every condition MUST have a NOT flag. A container MUST have concatenation type AND, OR, or XOR and an ordered list of child conditions (comparisons or containers). A comparison MUST identify device, channel when the device is multichannel, optional cluster, optional known parameter or attrId, compare type (EQUAL, GREATER, LESS, CONTAINS, STARTS, ENDS), and compare value. When comparison uses a known parameter, the host MUST resolve that parameter’s interpreted status. When comparison is CUSTOM, GREATER/LESS MUST compare numeric VAL; EQUAL MAY compare interpreted status text (for example DRY) or numeric VAL when both sides parse as numbers. When comparison omits typed parameter and cluster, the host MUST use the device’s default main status.

#### Scenario: Nested AND
- **WHEN** a container AND has two child comparisons both true
- **THEN** the container is true

#### Scenario: NOT inverts
- **WHEN** a comparison would be true and NOT is set
- **THEN** the condition is false

#### Scenario: Default main status
- **WHEN** a comparison omits cluster/param and the device’s default main status matches EQUAL to the compare value
- **THEN** the comparison is true

### Requirement: Typed listen bindings
Each listening entry MUST identify a registered device, a channel when multi-channel, and either a known parameter key or a custom cluster plus attribute id. When a known parameter or custom attrId is set, the host MUST evaluate that automation on a status-change trigger only when that specific parameter/attribute event changes for the bound device (and channel). A change to a different attribute on the same device MUST NOT trigger that listener. Omitted typed fields on older JSON MUST keep prior cluster-only (or any-status) matching for compatibility.

#### Scenario: Specific attribute listen
- **WHEN** a listener is bound to window-covering Position and only Move Status changes
- **THEN** that automation is not evaluated for that change via the status path

#### Scenario: Custom attrId listen
- **WHEN** a listener uses CUSTOM cluster `0x0006` and attrId `0x0000` and that OnOff attribute reports a new value
- **THEN** the host evaluates that active automation’s condition

#### Scenario: Legacy listener without param
- **WHEN** an older automation JSON has a listener with ieee and optional cluster but no param/attrId
- **THEN** the host keeps the previous cluster-or-any matching behavior for that listener

### Requirement: Typed condition comparisons and custom VAL
A comparison MUST identify device, channel when multichannel, and either a known parameter or CUSTOM cluster plus attrId, plus compare type and compare value. Known-parameter comparisons MUST use the host’s interpreted status text for that parameter. CUSTOM GREATER/LESS MUST parse numeric VAL; CUSTOM EQUAL MUST accept a non-empty compare value and MAY compare interpreted status text or numeric VAL.

#### Scenario: Custom VAL greater
- **WHEN** a CUSTOM comparison has GREATER and value `100` and the live attribute VAL is `150`
- **THEN** that comparison evaluates true

#### Scenario: Custom EQUAL to interpreted status
- **WHEN** a CUSTOM comparison has EQUAL and value `DRY` and the live status is DRY
- **THEN** that comparison evaluates true

#### Scenario: Known Status equal
- **WHEN** a known On/Off Status comparison has EQUAL and value `ON` and the live status is ON
- **THEN** that comparison evaluates true

### Requirement: Typed device actions including custom command
A device-target action MUST identify device, channel when multichannel, and either a known parameter/command binding (with any required value such as light level or position) or CUSTOM with cluster, command id, and value. Known bindings MUST execute through the existing device-command path with the mapped payload. CUSTOM MUST send the specified cluster command and value to that device/channel. Automation-target actions are unchanged.

#### Scenario: Custom cluster command runs
- **WHEN** actions run a CUSTOM device action with cluster, command, and value
- **THEN** the host issues that command to the bound device channel

#### Scenario: Known On/Off action
- **WHEN** actions run a known On/Off Status action with ON
- **THEN** the host sends the same On command path as a console On payload for that device

### Requirement: True condition runs actions

When a status-change or TIMER-finish trigger finds an active automation’s root condition true, the host MUST enqueue its actions in order on the action/command FIFO (see capability `action-command-queue`) rather than applying them inline on the trigger path. When the status-path evaluation was started because a matching listener with event type `any` accepted the report, the host MUST enqueue actions even if the condition was already true on the previous evaluation (subject to `minTriggerIntervalSec`). When evaluation was started only under event type `change` (a real value change), existing condition evaluation applies; current-time condition polling MAY continue to require a false→true edge. Inactive automations MUST NOT enqueue. A false condition MUST NOT enqueue actions. FIFO drain later applies each action (device, automation-control, or e-mail) with the existing semantics for that action type.

#### Scenario: Actions fire in order

- **WHEN** a listening change makes the condition true and the automation has two actions
- **THEN** the host enqueues the first action then the second, and the main-loop drain applies them in that FIFO order

#### Scenario: Any value re-report runs while condition stays true

- **WHEN** a listener with event type `any` matches a status report, the root condition evaluates true, and the previous evaluation also left the condition true
- **THEN** the host still enqueues the automation’s actions (subject to `minTriggerIntervalSec`)

#### Scenario: Inactive skipped

- **WHEN** a listening device status changes for an inactive automation whose condition would be true
- **THEN** no actions are enqueued for that automation

### Requirement: Automation-target actions
An action that targets an automation MUST support `ENABLE` and `DISABLE`. When the target automation has TIMER `use` true, that action MUST also support `STOP TIMER`, `START TIMER`, and `RESTART TIMER`. `START TIMER` MAY include a countdown time in seconds; when the target has no `defaultTime`, that optional time MUST be usable to start the countdown. Timer ops against a target with TIMER `use` false MUST NOT be accepted.

#### Scenario: Enable another automation
- **WHEN** an action with op ENABLE targets automation B and A’s condition is true
- **THEN** automation B becomes active

#### Scenario: Start timer with explicit time
- **WHEN** automation B uses a timer with no defaultTime and an action START TIMER supplies 45 seconds
- **THEN** B’s countdown starts with 45 seconds remaining

#### Scenario: Timer op rejected without timer use
- **WHEN** an action START TIMER targets an automation whose TIMER `use` is false
- **THEN** the host rejects that action on save or skips it as invalid at run time without applying a countdown

### Requirement: Last activation is runtime only
The host MUST track last-activation date and time in RAM for display. Last activation MUST NOT be part of persisted settings. After reboot with no activation yet, the UI MUST show that no last activation is known.

#### Scenario: Cleared after reboot
- **WHEN** an automation activated before reboot and the host reboots
- **THEN** last activation is unknown until the next successful activation

#### Scenario: Set on run
- **WHEN** actions run because a condition became true after a listening change or timer finish
- **THEN** last activation shows that run’s date and time

### Requirement: List import and export
The Automations list MUST support Export all and Import all as JSON of the persisted automation definitions (no last-activation or TIMER runtime telemetry). Import all MUST **merge** into the stored set from a valid file: each imported automation whose `name` already exists MUST replace that automation; each imported automation whose `name` is new MUST be added; automations already on the host whose `name` does **not** appear in the import file MUST remain unchanged. Import all MUST NOT clear the store before applying the file. Export all behavior is unchanged.

#### Scenario: Export all then import all
- **WHEN** the operator exports all automations and later imports that file
- **THEN** the host automations match the file definitions for those names

#### Scenario: Import upserts by name
- **WHEN** Import all includes an automation whose `name` already exists
- **THEN** that automation is replaced by the imported definition

#### Scenario: Import keeps locals not in file
- **WHEN** the host has automations `A` and `B`, and Import all contains only `A` (updated)
- **THEN** `A` is updated from the file and `B` remains on the host

### Requirement: Automation groups for list filtering
The host MUST expose each automation’s `group` in list/summary JSON. Distinct non-empty group strings MUST be available so the UI can build a group list. Automations with empty `group` MUST appear only under the ungrouped bucket (**Not in group**), not under named groups.

#### Scenario: List includes group
- **WHEN** the operator requests the automations list and an automation has `group` `Lights`
- **THEN** that row’s JSON includes `"group":"Lights"`

#### Scenario: Ungrouped bucket
- **WHEN** an automation has empty `group`
- **THEN** it is not reported under any named group value and the UI treats it as **Not in group**

### Requirement: Device actions offer registered custom commands
When an automation device-target action selects a registered device, the command dropdown MUST include that device’s saved custom commands in addition to existing known bindings and ZCL CUSTOM. Selecting a custom command MUST identify that command by name on the action. Existing ZCL CUSTOM (cluster/command id/value) behavior MUST remain unchanged.

#### Scenario: Custom command listed
- **WHEN** device A has custom command `reboot` and the operator opens a device action for A
- **THEN** the command dropdown includes `reboot`

#### Scenario: Other device commands not listed
- **WHEN** device A has custom command `reboot` and the operator opens a device action for device B that has no custom commands
- **THEN** the command dropdown for B does not include `reboot`

### Requirement: Custom command action requires parameter value when needed
When the selected custom command requires a parameter, the automation action editor MUST show a value control typed for that parameter (`int`, `bool` ON/OFF, `float` with two decimals, or `string`). The value MUST be non-empty and valid for the type before the automation can be saved. When the command has no parameter, the editor MUST NOT require a value field for that custom command.

#### Scenario: Missing bool value rejected
- **WHEN** the operator selects a custom command that requires bool and leaves the value empty
- **THEN** the host rejects the automation save

#### Scenario: Filled int value accepted
- **WHEN** the operator selects a custom command that requires int, enters `25`, and saves
- **THEN** the automation stores that action with the custom command name and value `25`

### Requirement: Running a custom command action executes device format
When actions run a device-target action bound to a registered custom command, the host MUST execute that command using the MQTT or Zigbee custom-command format for that device’s transport (plain MQTT text, or Zigbee / MQTT-Zigbee-protocol ZCL cluster command), with the runtime parameter value only when `hasParam` is true (Zigbee-path bodies MUST omit `val` when `hasParam` is false). For Zigbee-path commands the body `ep` MUST come from the command’s stored `ep`; the action channel MAY overwrite `ep` only when the device is multichannel. Automation MUST NOT reshape custom-command cluster/command/const fields.

#### Scenario: MQTT custom action fires
- **WHEN** actions run a custom command `level=40` on an MQTT device
- **THEN** the host publishes `level=40` on that device’s command topic

#### Scenario: Zigbee custom action uses stored ep on single-channel
- **WHEN** actions run a no-parameter custom command on a single-channel Zigbee device with stored `ep` `2`
- **THEN** the host issues that ZCL cluster command with `ep=2` regardless of the action channel field

#### Scenario: Zigbee custom action channel overwrites ep on multichannel
- **WHEN** actions run a custom command on a multichannel Zigbee device with stored `ep` `1` and action channel `4`
- **THEN** the host issues that ZCL cluster command with `ep=4`

### Requirement: Operator-initiated Run from console widget
The host MUST accept an authenticated request that enqueues a named automation’s action list once on the action/command FIFO without requiring that automation’s condition to be true, subject to the existing nested-action depth limit. The HTTP handler MUST NOT apply those actions inline. Place and simple-user console pages MUST be able to invoke this when a widget automation binding control mode is Run.

#### Scenario: Run executes actions once
- **WHEN** an authenticated operator requests Run for automation B from a console widget
- **THEN** the host enqueues B’s actions once without requiring B’s condition to be true, and FIFO drain later applies them

### Requirement: Operator-initiated timer ops from console widget
When a console widget automation binding control mode is a timer op, the host MUST apply the same TIMER rules as automation-target timer actions: `START TIMER`, `STOP TIMER`, and `RESTART TIMER` only when the named automation has TIMER `use` true; otherwise the host MUST reject or no-op without changing countdown state.

#### Scenario: Start timer from widget
- **WHEN** automation B has TIMER `use` true and the operator activates Start timer on a widget bound to B
- **THEN** B’s countdown starts per existing START TIMER rules

### Requirement: Disabled automation rejects Run and timer start
When an automation is inactive (disabled), the host MUST NOT run its action list for an operator-initiated Run, and MUST NOT start or restart its timer. A countdown that was already stopped on disable MUST stay stopped.

#### Scenario: Run ignored when disabled
- **WHEN** automation B is inactive and an authenticated operator requests Run for B
- **THEN** the host does not run B’s actions

#### Scenario: Start timer ignored when disabled
- **WHEN** automation B is inactive, has TIMER `use` true, and the operator requests Start timer for B
- **THEN** B’s countdown does not start

### Requirement: Email action type
An automation action MUST support target type `e-mail` in addition to device and automation targets. An email action MUST persist receivers (semicolon-separated address list), theme (subject), message (body text), an ordered parameter list of at most eight entries, and optional camera snapshot attach fields (enabled flag, camera id, channel). Each parameter MUST persist device identity, attribute binding (known parameter or equivalent status binding used to read live value), and title. Email-action fields MUST round-trip through save, list, import, export, and reboot.

#### Scenario: Persist email action
- **WHEN** the operator saves an automation whose action is `e-mail` with receivers, theme, message, and two parameters
- **THEN** reload and export still contain that email action with the same receivers, theme, message, and both parameters

#### Scenario: Max eight parameters
- **WHEN** the operator attempts to save an email action with more than eight parameters
- **THEN** the host rejects the save or truncates to eight according to validation (save MUST NOT store more than eight)

#### Scenario: Persist optional camera attach
- **WHEN** the operator saves an e-mail action with camera attach on channel 1
- **THEN** reload still has attach enabled for that camera and channel 1

### Requirement: Email action optional camera snapshot
An email action MAY attach zero or more camera snapshots (same Add/row/remove pattern as email device parameters, at most eight). Each attach MUST persist camera id and channel (1 or 2). At run time the host MUST fetch each channel’s snapshot HTTP URL into a PSRAM-only buffer and pass all successful JPEGs to outbound email as attachments. When the attach list is empty, behavior MUST match today’s text-only email action. Fetch or allocate failure for one camera MUST log a warning and MUST NOT block other attaches or the text body when SMTP is configured.

#### Scenario: Persist multiple attaches
- **WHEN** the operator saves an e-mail action with two camera snapshot rows
- **THEN** reload and export still contain both attach rows

#### Scenario: Run attaches snapshot
- **WHEN** an email action with attach enabled runs, the account is configured, and the snapshot fetch into PSRAM succeeds
- **THEN** the outbound send includes a JPEG attachment from that channel

#### Scenario: Fetch failure still sends text
- **WHEN** snapshot fetch fails and the account is configured
- **THEN** the log shows a warning and the text email still starts without an image attachment

### Requirement: Email action body includes live parameter lines
When an email action runs, the host MUST build the outbound body as the stored message text followed by one line per configured parameter in order. Each line MUST be `title: <live value>` where `<live value>` is the current interpreted status for that parameter’s device and attribute. The device name MUST NOT be printed on the line. Missing device or unread attribute MUST still emit the line with an empty value after the colon (or a single space), without aborting other parameters.

#### Scenario: Two parameter lines
- **WHEN** an email action has message `Alert` and parameters title `Leak` and `Battery` with live values `LEAK` and `80`
- **THEN** the outbound body contains `Alert` and then lines `Leak: LEAK` and `Battery: 80`

#### Scenario: Missing live value still emits title line
- **WHEN** a parameter’s device is missing at send time and its title is `Temp`
- **THEN** the body still includes a `Temp:` line and later parameters are still processed

### Requirement: Automation actions use PSRAM for their config
While an automation is loaded in memory, every action (device, automation-control, and `e-mail`) — the action node and all of its owned strings / email parameter structures — MUST be allocated from PSRAM (SPIRAM). Listening entries and condition trees MUST remain on internal heap. If PSRAM is unavailable at allocation time, the host MUST fail that action parse/load with an out-of-memory style error rather than silently placing that action config on internal heap.

#### Scenario: Device action config not on internal heap
- **WHEN** an automation with a device action loads successfully on a host with PSRAM
- **THEN** that action’s node and its ieee/payload (and related action strings) reside in PSRAM while listeners and conditions for that automation remain on internal heap

#### Scenario: Email action config not on internal heap
- **WHEN** an automation with an email action loads successfully on a host with PSRAM
- **THEN** that action’s node, receivers, theme, message, and parameter title/device/attribute strings reside in PSRAM

#### Scenario: No PSRAM rejects action load
- **WHEN** PSRAM cannot satisfy an action allocation during parse
- **THEN** that automation load/save for the action fails without keeping those action fields on internal RAM

### Requirement: Unconfigured email skips action with warning
When an email action runs and the outbound email account is not configured, the host MUST NOT start SMTP send for that action, MUST log a warning on the firmware log path, and MUST continue with any following actions in the same automation.

#### Scenario: Skip when not configured
- **WHEN** an automation’s first action is email and the account is not configured, and a second device action follows
- **THEN** the log shows a warning, no SMTP send starts for the email action, and the second action still runs

#### Scenario: Configured email proceeds
- **WHEN** an email action runs and the account is configured
- **THEN** the host starts an async outbound send using receivers, theme, and the built body

### Requirement: Reported data param keys on listen and condition
A listen entry or condition comparison MAY use a Reported data param key of the form `reportable:<cluster>/<attribute>` (same ids the console offers for that device’s `reportableData` rows). The host MUST accept such keys on save when the rest of the automation is valid. The host MUST NOT reject the save solely because the param is Reported data rather than a catalog key such as `sensorValue` or `status`.

#### Scenario: Condition with reported data saves
- **WHEN** the operator saves an automation with TIMER `use` false, a listening device, condition enable true, and a comparison whose param is a valid Reported data key for a registered device with a non-empty compare value
- **THEN** the host accepts the save

#### Scenario: Listener with reported data saves
- **WHEN** the operator saves an automation whose listening entry param is a valid Reported data key for that device
- **THEN** the host accepts the save

#### Scenario: Sensor value still saves
- **WHEN** the operator saves the same automation shape using param `sensorValue` instead of Reported data
- **THEN** the host still accepts the save

### Requirement: Reported data triggers status-path evaluation
When a listening entry uses a Reported data param key, the host MUST evaluate that automation on the status path only when a live report for that device (and channel when set) matches the bound cluster/attribute scope for that key, subject to the listener’s event type (`change` vs `any`) the same way as other typed listeners.

#### Scenario: Matching reported attribute triggers
- **WHEN** an active automation listens on Reported data for cluster/attribute pair X/Y and that device reports a new converted value for X/Y
- **THEN** the host evaluates that automation’s condition

#### Scenario: Different reported attribute does not trigger
- **WHEN** an active automation listens on Reported data for cluster/attribute pair X/Y and the device reports only a different reportable pair
- **THEN** that automation is not evaluated for that report via that listener

### Requirement: Reported data is comparable in conditions
When a condition comparison uses a Reported data param key, the host MUST resolve the live comparable text from that device’s current reportable value for the bound cluster/attribute (and channel when set) and MUST apply the comparison op against the stored compare value the same way as for other typed numeric or text status values (EQUAL / GREATER / LESS / string ops as already supported).

#### Scenario: Reported numeric greater
- **WHEN** a Reported data comparison uses GREATER with value `20` and the live converted reportable value is `21.5`
- **THEN** that comparison evaluates true

#### Scenario: Reported equal text or number
- **WHEN** a Reported data comparison uses EQUAL with a compare value that matches the live converted reportable text
- **THEN** that comparison evaluates true

#### Scenario: Unresolved reported value is false
- **WHEN** a Reported data comparison has no live reportable value yet for that cluster/attribute
- **THEN** that comparison evaluates false (unless NOT inverts it)

### Requirement: History-seeded live values do not trigger status path
When the host copies a last history sample into the runtime live-value cache after boot, that update SHALL NOT start status-path automation evaluation and SHALL NOT enqueue automation actions. Only a later real status report (or TIMER expiry / other existing non-seed triggers) MAY evaluate automations under existing listener and event-type rules.

#### Scenario: Seed alone does not enqueue
- **WHEN** boot seeds a listening device’s attribute from history and an active automation would match that attribute on a real change
- **THEN** the host does not enqueue that automation’s actions solely because of the seed

#### Scenario: Real report after seed still can trigger
- **WHEN** the same attribute receives a real status report after a history seed and a matching listener’s event type allows it
- **THEN** the host evaluates that automation under existing rules
