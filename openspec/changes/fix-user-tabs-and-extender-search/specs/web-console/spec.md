# Spec Delta

## ADDED Requirements

### Requirement: Delete and Remove actions use danger styling
Every visible-text **Delete** or **Remove** action button on operator and simple-user consoles — including editor footers, confirmation dialogs, and the shared confirm dialog when confirming Delete/Remove — MUST use the same red danger style as the automation editor Delete button (`btn-danger`: red text/border on surface, red filled hover, light and dark themes). Other confirmation actions keep primary styling. Icon-only recycle-bin buttons keep their existing chrome.

#### Scenario: All edit dialog footers use danger styling
- **WHEN** the operator opens the device, user, camera, automation, scene, console, console-binding, console-spacer, or paired-router dialog
- **THEN** its Delete or Remove button matches the automation editor Delete button's red danger styling

#### Scenario: Delete and Remove confirmations use danger styling
- **WHEN** a delete or remove confirmation dialog opens, including the shared confirm dialog for Delete or Remove
- **THEN** its confirm button uses the same red danger styling and Cancel remains first

#### Scenario: Non-destructive confirmations stay primary
- **WHEN** the shared confirm dialog shows Continue, Change role, or Import
- **THEN** its confirm button keeps primary styling and does not inherit a previous danger style

#### Scenario: Danger styling follows theme
- **WHEN** the console switches between light and dark themes
- **THEN** Delete and Remove buttons keep the matching red light or dark danger colors and hover fill
