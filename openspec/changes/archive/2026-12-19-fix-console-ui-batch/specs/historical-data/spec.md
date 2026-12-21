# Spec Delta

## ADDED Requirements

### Requirement: History query returns boundary context samples
The history query API SHALL accept optional `before` and `after` integer query parameters (default 0, clamped to 0–64). It SHALL return up to `before` immediate stored samples strictly earlier than `from` and up to `after` immediate stored samples strictly later than `to`, in ascending time order together with the in-range samples for the same series. The returned total MUST NOT exceed `maxPoints`, context samples count toward that bound, and no sample is duplicated or fabricated.

#### Scenario: One context sample each side
- **WHEN** a signed-in user requests history with `before=1` and `after=1` and the store has samples on both sides of the requested range
- **THEN** the response includes the nearest sample strictly before `from`, the in-range samples, and the nearest sample strictly after `to`, ordered by time

#### Scenario: Smooth window context count
- **WHEN** a request asks for `before=4` and `after=4` and at least four stored samples exist on each side
- **THEN** the response includes exactly the four immediate samples before `from` and the four immediate samples after `to`

#### Scenario: Context respects point cap
- **WHEN** the range samples plus context samples exceed `maxPoints`
- **THEN** the response contains at most `maxPoints` points in ascending time order, including the requested boundary context within that cap

#### Scenario: Absent context or old clients
- **WHEN** the request omits `before`/`after`, or the store has no samples on one side of the range
- **THEN** no context is invented on the missing side and the remaining samples are returned as before

## MODIFIED Requirements

### Requirement: History query API for charts
The host SHALL expose an authenticated history query API that returns samples for one series over a time range, suitable for chart rendering, with a bounded maximum point count of **256** (downsample or truncate as needed; default and clamp MUST NOT exceed 256). Numeric series SHALL be chartable as a step-held line; binary/state series SHALL be chartable as colored state bands. It SHALL also return optional bounded before/after context samples within the same 256-point cap.

#### Scenario: Range query returns points
- **WHEN** a signed-in user requests history for an enabled series over the last day and samples exist
- **THEN** the API returns a time-ordered list of samples within the requested range up to the point bound

#### Scenario: Client may request up to 256 points
- **WHEN** the client passes `maxPoints=256`
- **THEN** the host returns at most 256 samples for that query

#### Scenario: Over-limit maxPoints is clamped
- **WHEN** the client passes `maxPoints` greater than 256
- **THEN** the host still returns at most 256 samples
