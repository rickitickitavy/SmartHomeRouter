# Specialized widget inventory — post-Atlas program

| Widget family | Actual locations | Capability/contract | Outcome |
|---|---|---|---|
| Binary actuator / light | Place, simple dashboard, Devices | ON/OFF; brightness where a level cluster/state exists | **Rebuilt** as `.domain-power` + optional brightness slider |
| Cover / curtain / blind | Place, simple dashboard | OPEN/CLOSE/STOP; `moveto=0..100` verified in `DeviceTopicMap::parseZclCommandBody` | **Rebuilt** as state + percent + Open/Stop/Close + position slider |
| Read-only sensor | Place, simple dashboard | reportable/measurement state and unit | **Rebuilt** compact reading; no switch |
| Lock / security state | Place, simple dashboard | LOCKED/UNLOCKED observed; no lock command contract found | **Refined** read-only explicit state; no invented command |
| Room card / group on-off | Place, simple dashboard | widget title, group toggle | **Refined** room summary, "All lights", content-aware grid |
| Arc / linear gauge | legacy console renderer/editor | configurable gauge, ranges | **Replaced** with compact linear meter; no rendered arcs |
| Legacy console rows / icons | fallback for custom clicks, automation, composite | arbitrary bindings | **Preserved as fallback**; common capabilities use domain control |
| Composite/widget grid | console editor, dashboards | custom cell layout, camera cells | **Preserved** (not rebuilt this batch) |
| Automation rule row | Automation list | triggers/conditions/actions/lastRun/runCount | **Rebuilt** readable sentence + toggle |
| Automation editor trigger/condition/action controls | editor | device/time/timer/condition/actions | **Refined** semantic sections and labels; logic preserved |
| Device editor advanced tables | device parameters | IEEE, user data, reportable data, custom commands, MQTT, history | **Restructured** into Advanced disclosure; values still round-trip through existing save |
| User permission checkboxes | user editor | 9 flags | **Rebuilt** grouped task permissions |
| Status cards / counters | Status | status JSON counters | **Restructured** summary + diagnostics disclosure |
| Device register table | Devices | name/type/path/status/battery/RSSI | **Restructured** search/filter, human labels, offline semantics |
| Camera register | Cameras | active/name/type/URL/status | **Refined** summary, top actions, human status |
| Scene register / 3D canvas | Scenes | scene rows + spatial editor | **Preserved/partially refined**; canvas pending |
| Console register/editor | Consoles | console config/list | **Preserved/partially refined** |
| Scene zones/pins/geometry color pickers | Scene editor | canvas editing | **Preserved**; no change to geometry logic |
| History chart | Device history overlay | time range/smoothing/live series | **Preserved** as meaningful trend visualization |
| Command/pending state | new domain controls | HTTP success/failure | **Added** Sent/Command failed feedback; no false success |
| Language switcher | login/topbar/simple toolbar | local preference | **Added** |
| Command palette | operator shell | navigation/device search | **Added** |
