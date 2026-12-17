# Spec Delta

## ADDED Requirements

### Requirement: Rebind pairing fallback can be cancelled from the device dialog
When a rebind returns pairing fallback and opens a pairing window, cancelling or dismissing the device edit dialog that initiated the rebind SHALL stop that pairing search on the affected router only (local slave for `router_id` 0, or the owning paired Extender for a non-zero id). The registered device record SHALL remain, and search/rebind state on other routers MUST NOT be changed.

#### Scenario: Cancel stops Extender rebind search
- **WHEN** the operator clicks Rebind for an Extender-owned device, the response is pairing fallback, and the operator then clicks Cancel on the device dialog
- **THEN** the owning Extender closes its pairing window and the registered device record remains

#### Scenario: Cancel stops local rebind search
- **WHEN** the operator clicks Rebind for a `router_id` 0 device, the response is pairing fallback, and the operator closes the device dialog
- **THEN** the local slave closes the pairing window opened by that rebind fallback

#### Scenario: Other routers untouched
- **WHEN** Cancel stops the rebind pairing fallback on one Extender
- **THEN** no `search_stop` or rebind change is sent to other paired Extenders or the local radio

#### Scenario: Cancel while rebind request is still running
- **WHEN** the operator closes the device dialog while the Rebind request is still in flight and the request later returns pairing fallback
- **THEN** the console immediately cancels that fallback search on the target router without reopening or leaving the search active

#### Scenario: No pairing fallback means no search change
- **WHEN** the operator clicks Rebind, the result is immediate success or failure, and the operator closes the device dialog
- **THEN** the console does not send a rebind-cancel/search-stop request

### Requirement: Host exposes targeted rebind-fallback cancel
The host SHALL expose an authenticated cancel path for a rebind pairing fallback identified by the device IEEE, allowed to the same users who may invoke rebind. It SHALL stop the pairing window on that device’s owning router only and SHALL be idempotent when no matching fallback is active.

#### Scenario: Cancel targets only owning router
- **WHEN** an authorized user cancels rebind fallback for a device whose `router_id` maps to a paired Extender
- **THEN** the host asks only that Extender to close its join window

#### Scenario: Idempotent cancel
- **WHEN** the cancel path is called for an IEEE whose rebind fallback is no longer active
- **THEN** the host reports no error and does not disturb unrelated search windows

#### Scenario: Unauthorized cancel rejected
- **WHEN** a signed-in user without edit-device permission calls the cancel path
- **THEN** the host rejects the request without stopping any search
