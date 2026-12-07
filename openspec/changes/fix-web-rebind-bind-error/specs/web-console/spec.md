## ADDED Requirements

### Requirement: STA web rebind must bind port 80 successfully
When the host runs the STA web-console rebind path after Wi-Fi change (disconnect/lost IP then GOT_IP, or the existing armed rebind path), the AsyncWebServer listen on port 80 MUST succeed so `http://<sta-ip>/` answers. If the first `begin()` fails because the address is still in use, the host MUST retry after releasing/settling. The host MUST NOT log or treat rebind as successful when listen bind failed.

#### Scenario: Rebind after STA GOT_IP leaves console reachable
- **WHEN** STA disconnects, rebind is armed, then STA gets an IP and rebind runs
- **THEN** the web console answers on port 80 at that STA IP (no persistent bind failure leaving HTTP dead)

#### Scenario: Bind failure is not reported as success
- **WHEN** `server.begin()` fails with address-in-use during rebind
- **THEN** the host retries and, if still failing, logs failure — it MUST NOT claim “Web console rebound” as success
