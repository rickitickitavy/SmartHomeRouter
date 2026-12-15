# Spec Delta

## ADDED Requirements

### Requirement: Simple-user console tabs use 80% larger labels
On the simple-user control page, every tab label in the top console tab strip (assigned-console tabs and the account/Status tab) MUST render 80% larger than the current 12px Atlas tab font size, i.e. 21.6px (`1.35rem`). Tab labels MUST remain single-line and the tab strip MUST stay usable via horizontal scroll without clipping. Operator console tabs MUST keep their existing font size.

#### Scenario: Simple-user console tabs are larger
- **WHEN** a simple user opens the control page with assigned active consoles
- **THEN** every console tab label and the account/Status tab label render at 21.6px, 80% above the former 12px size

#### Scenario: Operator tab size is unchanged
- **WHEN** an operator opens the operator console
- **THEN** operator tabs keep the existing 12px Atlas tab font size
