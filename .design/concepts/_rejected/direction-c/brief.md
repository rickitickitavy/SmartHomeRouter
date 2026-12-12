# Direction C — Fabric

**Status:** concept, not approved. Prototype: `design/prototypes/direction-c/`.

## Philosophy

The console is a network instrument. The mesh is the product: devices are nodes,
radio paths are edges, and the gateway sits at the centre like a switchboard.
Built for the owner or technician who diagnoses as much as controls.

## Information architecture

**Fabric** (topology) is home; **Devices** is a register; **Rules** is automation;
**System** is vitals. Selection opens an inspector rather than navigating; the
event tape is always present.

## Navigation and shell

Command bar with modes and search; topology canvas; 330 px inspector; 132 px
event tape. No sidebar. The tape is the running history of the box.

## Typography and color

`ui-monospace` for almost everything; system sans only for prose headings. Tiny
scale (9–13 px) with uppercase hardware labels. Near-black, cyan for selection
and links, orange for warnings, red for faults. Thin lines, no fills except nodes.

## Density and components

Medium on the canvas, high in the inspector and tape. Nodes, edges weighted by
signal, selection halo, key/value inspector, event rows. No cards.

## Responsive strategy

Phone: the topology becomes a room list with expandable device lines; the
inspector collapses; the tape becomes a 128 px strip. No pan/zoom requirement.

## Interaction

Hover reveals labels; click selects and inspects; commands are explicit buttons;
arrow/tab navigation across nodes. Reduced motion removes transitions.

## Trade-offs and complexity

Topology is not how a household thinks; daily control is slower; the graph needs
careful layout at 100+ devices. Implementation: high (graph layout, selection,
mobile fallback).

## Memorable element

The **live fabric** — edge weight and node rings encode signal and availability,
with the gateway at the centre and an event tape underneath.
