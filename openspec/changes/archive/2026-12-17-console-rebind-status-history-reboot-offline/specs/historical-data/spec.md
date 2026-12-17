# Spec Delta

## ADDED Requirements

### Requirement: History retention supports up to 60 days
The host SHALL accept a **Max History store days** value from **1** through **60** (factory default **7**). Values below 1 SHALL clamp to 1 and values above 60 SHALL clamp to 60. The age sweep SHALL purge pages older than the configured value, including values up to 60 days, without truncating the retention window at the former 20-day maximum.

#### Scenario: 60 days accepted
- **WHEN** the operator saves Max History store days as 60
- **THEN** the stored and reported value is 60

#### Scenario: Above 60 clamps
- **WHEN** a save or restore supplies Max History store days 61 or greater
- **THEN** the host stores 60 instead of rejecting or keeping the old value

#### Scenario: Below 1 clamps
- **WHEN** a save or restore supplies Max History store days 0 or less
- **THEN** the host stores 1

#### Scenario: Sweep uses full 60-day window
- **WHEN** Max History store days is 60, the wall clock is trustworthy, and a page’s lastDate is 45 days old
- **THEN** the age sweep does not purge that page

#### Scenario: Page older than 60 days purged
- **WHEN** Max History store days is 60 and a page’s lastDate is more than 60 days old
- **THEN** the age sweep purges that page
