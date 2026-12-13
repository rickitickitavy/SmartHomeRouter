# Mock authentication

Development only. This is not the product's authentication system and cannot
reach it.

## Mechanism

- `POST /api/auth/login` checks the synthetic account list and a fixed demo
  password; success issues an HttpOnly `mock_session` cookie.
- Sessions live in the mock server's memory; restart clears them.
- `GET /api/auth/me` returns the public user record including every real
  permission flag.
- Scenario `auto_login` creates a session on the first HTML request so automated
  capture does not need to submit the form. `?__auto=0` and scenarios with
  `auto_login=false` (login, blocked account, sign-in error) disable it.
- Blocked accounts are refused with 403.
- Scenario switching clears sessions, so a scenario can never inherit the
  previous role.

## Accounts (synthetic)

| User | Password | Role | Flags |
|---|---|---|---|
| `dmitry` | `demo1234` | owner | admin, all permissions, dark theme |
| `anna` | `demo1234` | household manager | control/monitor, edit consoles/scenes, light theme |
| `mira` | `demo1234` | family member | control/monitor, console `kids` |
| `guest` | `demo1234` | guest | monitor only, console `home` |
| `service` | `demo1234` | technician | device add/edit/remove, control, no users/consoles |
| `archive` | `demo1234` | blocked | blocked account; sign-in refused |

These names correspond to the product's real permission fields; the passwords
are invented for development and are documented here on purpose. They are not
production credentials and the mock server binds to `127.0.0.1` by default.

## What is enforced

- Every API handler checks the same access level the firmware handler uses
  (`user`, `admin`, or a named flag).
- Admin-only writes fail for non-admin accounts with 403.
- A blocked account cannot obtain a session.
- The last-admin deletion rule and self-deletion rule are implemented.

## What is not

- Password hashing, rate limiting, CSRF tokens, session rotation, secure cookies
  over TLS. The firmware owns those; the mock is HTTP-only and local.
- No production cookie name, store or path is reused.

## Isolation

- Cookie name `mock_session`, separate from the firmware session cookie.
- Mock code lives in `tools/local-preview/`, never in `data/` or the firmware
  image.
- `dh mock:validate` asserts that `data/`, `src/WebConsole.cpp`,
  `src/main.cpp`, and the embed script contain no mock markers.
- The server refuses to start without `MOCK_API_ENABLED=true`.

## Verification

- Login as each account and open every section (scenario smoke, 30 scenarios).
- Verify a member receives 403 on admin endpoints and that the UI should not be
  requesting them (finding H3/H6).
- Verify blocked sign-in is refused (`role-blocked`).
- Verify wrong password shows an inline error (`message-error`).
