# Spec Delta: scenes

## ADDED Requirements

### Requirement: Concurrent plan and custom bake loads are reliable
When Place or the simple-user page opens a console with multiple Plan or Custom scene cells, each cell’s background image request to `/api/scenes/bake` SHALL succeed when that scene has a stored bake image. The host SHALL NOT return an intermittent 404 for an existing bake under parallel open. Plan and Custom bake responses SHALL be served from a buffered image read (file open, read into memory, then chunked HTTP), not a long-lived LittleFS file response for Plan. Camera scene cells SHALL keep their existing camera-snapshot path and are out of scope for this bake pacing rule.

#### Scenario: Several plan cells on tab open
- **WHEN** the operator or simple user opens a console that shows several Plan scene cells, each with a stored bake
- **THEN** each bake image loads successfully without a random 404 for those existing bakes

#### Scenario: Same bake URL works after a failed first attempt
- **WHEN** a bake image request fails once under contention and the bake file still exists
- **THEN** a subsequent request for the same scene id can return the image (including a single UI retry)
