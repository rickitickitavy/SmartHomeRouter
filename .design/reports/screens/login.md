# Login

- Routes: `data/index.html` and `data/user.html` sign-in overlay.
- Added Atlas brand header and RU/EN switcher. Existing auth fields, remember-me and error path unchanged.
- States reviewed: RU/EN, light/dark, 1440 and 390.
- Evidence: `.design/screenshots/production/login-*`, axe 0.
- Remaining: the pre-auth page cannot know a returning user's saved theme until authentication; it starts light.
