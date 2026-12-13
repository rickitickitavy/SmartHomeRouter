# Spec Delta: control-consoles

## ADDED Requirements

### Requirement: Consoles and Place use the original widget presentation
Operator Place, operator Consoles view mode, and the simple-user page MUST render consoles with the original pre-Atlas widget presentation. Device rows and cells MUST NOT add horizontal separator rules above or below a binding, a header rule beyond the widget card, or injected badges or labels such as “Edit” or “Show title”. Gauge bindings MUST render their gauge, icon bindings MUST render the configured icon, and binary controls MUST keep their control. Widget and cell sizing MUST follow the existing viewport requirements: non-full-width widgets stay capped at 10 cm, full-width widgets span the console content width, and no page-level style may force an auto-fit or three-column track over those rules. For the same widget and viewport, Place and the simple-user page MUST render the same widget size and padding. Composite cells MUST fit their gauge or icon inside the cell. The console editor preview MUST show only the widget content, without an extra grid column or injected edit labels.

#### Scenario: Gauge binding renders on user page and Place
- **WHEN** the same console with a temperature gauge binding is opened on the simple-user page and in operator Place
- **THEN** both show the arc gauge with the value and open the same history when activated

#### Scenario: No separator lines in cells
- **WHEN** a console has several device bindings in one widget
- **THEN** the bindings are separated by spacing only, with no rule above or below each row

#### Scenario: Non-full-width widget keeps its width
- **WHEN** a console is shown on a wide viewport with one widget whose `fullWidth` is false
- **THEN** that widget is at most 10 cm wide instead of stretching to the console width

#### Scenario: Full-width widget spans
- **WHEN** a console is shown on a wide viewport with a widget whose `fullWidth` is true
- **THEN** that widget spans the full console content width

#### Scenario: Place and simple-user sizes match
- **WHEN** the same console layout is opened in Place and on the simple-user page at the same viewport size
- **THEN** matching widgets use the same size and padding on both pages

#### Scenario: Editor preview has no injected labels
- **WHEN** the console editor shows a widget preview
- **THEN** the preview shows the widget content only, without extra “Edit” or “Show title” badges or an empty extra column
