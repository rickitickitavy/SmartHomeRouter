# UX principles — Mini-HA router console

1. **The house comes first, the gateway second.** Daily control and room state
   outrank memory graphs. Diagnostics live in a dedicated place, not on top of
   the lights.
2. **Never fake certainty.** Offline, stale, sent-but-unconfirmed, unknown and
   last-seen are first-class states with text, not color alone. A missing value
   is `—` plus a reason, not `0`.
3. **One primary action per screen.** If two compete, the screen is two screens
   or the hierarchy is wrong.
4. **Routine control is direct.** From the phone home surface, the most common
   device action takes one tap and no navigation into settings.
5. **Setup is quiet, operation is dense.** Configuration screens can breathe;
   operational screens earn their pixels with data.
6. **Permissions are structural.** Hide what a role cannot do or show it as
   read-only with an explanation. Never show a control that fails with a raw
   HTTP error.
7. **Destructive actions explain consequences.** Name the object, the cascade,
   and what cannot be undone.
8. **Keyboard and screen reader are not an afterthought.** Semantic landmarks,
   visible focus, correct names, logical order.
9. **The phone layout is designed, not squeezed.** Tables become lists; actions
   become reachable; no character-per-line wrapping.
10. **Offline is the default assumption.** No icon, font or asset may depend on
    the public internet.
11. **Systems over screens.** Tokens, primitives and patterns; no local
    invention per screen.
12. **Distinct without decoration.** Identity comes from composition, type and
    data treatment, not gradients, glow or card chrome.

Each principle must appear in at least one acceptance check. Principles are
revised only when PRODUCT.md changes.
