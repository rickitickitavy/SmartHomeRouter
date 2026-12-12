# Operator — Overview

- Route: `/#section-overview` (default after sign-in).
- Purpose: estate health, attention, rooms, activity, automation health.
- Data: existing `/api/status`, `/api/devices`, `/api/automations`, `/api/log`.
- States reviewed: default, RU/EN, light/dark, 1920/1440/1280/834/390, role viewer/member.
- Evidence: `.design/screenshots/production/operator/overview-*`, `production-axe.json` (overview checks 0).
- Remaining: raw log bodies and user/device names remain source-language data; activity is newest-first and limited to 8 rows.
