# Spec Delta

## ADDED Requirements

### Requirement: Cloud-proxied console camera cells are unavailable
When the console is accessed through the cloud proxy, browser-direct camera media MUST NOT
be requested from the camera's LAN URLs. Camera cells in both the operator page and the
simple-user page SHALL render an unavailable-in-cloud state instead of trying to load
snapshot or live media. Local direct console access SHALL keep the existing browser-direct
camera behavior, and router-side snapshot fetching for e-mail attachments SHALL remain
unchanged.

#### Scenario: Operator console accessed through cloud
- **WHEN** an operator opens a console containing camera cells through the cloud proxy
- **THEN** the camera cells show an unavailable-in-cloud state and the browser does not request the camera's LAN snapshot or live URLs

#### Scenario: Simple-user page accessed through cloud
- **WHEN** a simple user opens an assigned console containing camera cells through the cloud proxy
- **THEN** those camera cells show the same unavailable-in-cloud state and no LAN camera media request is made

#### Scenario: Local console still loads camera media directly
- **WHEN** a signed-in user opens a camera cell on the router's own LAN console
- **THEN** the existing browser-direct snapshot/live media behavior is unchanged

#### Scenario: E-mail camera attachments still work
- **WHEN** an automation action sends an e-mail with a camera snapshot attachment while the router is cloud-connected
- **THEN** the router still fetches the snapshot and attaches it as before
