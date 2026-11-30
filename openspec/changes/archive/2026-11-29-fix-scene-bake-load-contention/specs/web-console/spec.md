# Spec Delta: web-console

## MODIFIED Requirements

### Requirement: Place and simple-user render scene cells alike
Place view-mode and the simple-user control page MUST both render composite scene cells with bake, aspect preservation, pin overlays, and the same live icon/gauge interaction. A scene-cell behavior MUST NOT ship on only one of those pages. For Plan and Custom scene cells, both pages MUST pace bake image requests (shared SceneKit queue) so tab/console open does not stampede `/api/scenes/bake`, and MUST retry a failed bake image load once after a short delay. Camera scene cells MUST keep their existing snapshot refresh behavior and MUST NOT use the bake load queue.

#### Scenario: User page matches Place for scene cell
- **WHEN** the same console layout with a scene cell is shown on Place and on the simple-user page
- **THEN** bake, pin positions, and click behavior match between those surfaces

#### Scenario: Bake loads are paced on both pages
- **WHEN** either page mounts several Plan or Custom scene cells at once
- **THEN** bake image requests are started with a short stagger between cells rather than all at the identical instant

#### Scenario: One bake retry on error
- **WHEN** a Plan or Custom bake image fails to load once
- **THEN** that cell retries the bake image once after a short delay
