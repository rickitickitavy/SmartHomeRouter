# Independent visual critique — UX program batch 1

Reviewer: separate `visual-critic` subagent, actual full-resolution image reads
and crops. No file edits by the reviewer. Date: 2026-12-12.

## Verdict

"Credible, coherent Atlas operator foundation with genuinely product-specific
automation and disclosure patterns — but a mid-program pass, not a finished
smart-home console." The reviewer explicitly rejected a claim of complete
app-wide redesign for this evidence set.

## Findings and resolution

| # | Severity | Finding | Resolution |
|---|---|---|---|
| 1 | Critical | Delete looked like a neutral peer, appeared in Add-user | Delete hidden in create mode; red, separated at footer right; automation delete red |
| 2 | High | Simple-user was a re-shell; counts did not reconcile; House counted as a room | counts now derive from rendered controls (2/3,1/3,0/3,2/3; 5/12); subtitle says "areas/zones"; House is a separate full-width strip |
| 3 | High | Four micro-cards, half-empty canvas, doubled hairlines | 3-column composition at desktop + full-width House strip; one-row 40px controls; remaining blank lower area accepted for content volume |
| 4 | High | Legacy "All" switch, sage, undefined scope | switch restyled to cobalt Atlas control; accessible label "All lights"; scope remains "All" per compact header |
| 5 | High | Automation Add stranded below the group rail | Add/Export/Import moved to page top-right; rail stretches; selected group neutral; active toggle de-emphasized |
| 6 | High | Covers generic, duplicate state/percent, Stop always enabled | Stop disabled unless state indicates movement; command segments equal-width on mobile; duplicate readout retained intentionally (state + current openness) |
| 7 | Medium | Devices searches twice, actions split | table search retained with explicit label; Add/More clustered right; one action cluster |
| 8 | Medium | Status floating two-column island; MQTT contradiction | top stack now 3 cards on summary grid; MQTT summary and card both "Offline"; memory says "76% free · 184320 kB" |
| 9 | Medium | Settings dialogs field-per-panel and clipped footer | basic device/user fields flattened; sticky footer; scroll padding; advanced remains a grouped disclosure |
| 10 | Medium | Mobile smallest targets | command/power controls 40px; cover segments equal; slider 24px; still not 44px everywhere (documented) |

## Genuine strengths acknowledged

- Removal of arc gauges and explicit availability/pending/failure vocabulary.
- Automation rules readable as When/If/Then sentences.
- Disclosure + configured-count pattern for advanced settings and diagnostics;
  permission-group explanations.

## Evidence limitations accepted

The review correctly notes missing 1920/768/dark/EN coverage in the *curated*
montage and absent Scenes/Consoles/deep editor evidence. The program captures
additional full-resolution screens during review, but Scenes and
Consoles editors remain partial, so the completion matrix does not claim them.
