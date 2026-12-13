// Mock acceptance checks. Writes a machine-readable report and exits non-zero
// if a required capability is missing.
//
//   node mock-acceptance.mjs

import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { launch, newContext, openConsole, settle, DESIGN_ROOT, MOCK_ORIGIN } from './lib.mjs';

const report = { generatedAt: new Date().toISOString(), checks: [], externalHosts: [] };
const add = (name, ok, detail = '') => {
  report.checks.push({ name, ok: Boolean(ok), detail });
  console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}${detail ? '  — ' + detail : ''}`);
};

const health = await (await fetch(MOCK_ORIGIN + '/__mock/health')).json();
add('mock server answers', health.ok === true, `scenario ${health.scenario}, seed ${health.seed}`);

const coverage = await (await fetch(MOCK_ORIGIN + '/__mock/coverage')).json();
add('API coverage is complete', coverage.coveragePercent === 100,
  `${coverage.implementedCount}/${coverage.expectedCount}`);

const unhandled = await fetch(MOCK_ORIGIN + '/api/definitely-not-implemented');
add('unknown operations fail closed', unhandled.status === 501, `HTTP ${unhandled.status}`);

const browser = await launch();
const context = await newContext(browser, { viewport: { width: 1440, height: 900 } });
const page = await context.newPage();
const hosts = new Set();
page.on('request', (request) => {
  try {
    const url = new URL(request.url());
    if (!['127.0.0.1', 'localhost'].includes(url.hostname)) hosts.add(url.hostname);
  } catch { /* ignore */ }
});

// Scenario isolation
for (const [scenario, expected] of [['empty', 0], ['dense', 98], ['sparse', 3]]) {
  await openConsole(page, { scenario, pagePath: '/' });
  const devices = await page.evaluate(async () => (await (await fetch('/api/devices')).json()).length);
  add(`scenario ${scenario} serves its own dataset`, devices === expected, `${devices} devices`);
}
await openConsole(page, { scenario: 'default', pagePath: '/' });
const base = await page.evaluate(async () => {
  const devices = await (await fetch('/api/devices')).json();
  const light = devices.find((d) => d.state && d.state.state === 'ON' && d.type === 'router');
  return { count: devices.length, ieee: light.ieee, state: light.state.state };
});
add('default dataset is populated', base.count === 34, `${base.count} devices`);

// Mutation + reset
const commandResult = await page.evaluate(async (ieee) => {
  const response = await fetch('/api/devices/command', {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ ieee, command: 'state=OFF' }),
  });
  const devices = await (await fetch('/api/devices')).json();
  const device = devices.find((d) => d.ieee === ieee);
  return { status: response.status, state: device.state.state };
}, base.ieee);
add('device command mutates the shared dataset', commandResult.status === 200 && commandResult.state === 'OFF',
  `state ${commandResult.state}`);

await fetch(MOCK_ORIGIN + '/__mock/reset', { method: 'POST' });
const restored = await page.evaluate(async (ieee) => {
  const devices = await (await fetch('/api/devices')).json();
  return devices.find((d) => d.ieee === ieee).state.state;
}, base.ieee);
add('reset restores the deterministic dataset', restored === base.state, `state ${restored}`);

// Auth
const badLogin = await fetch(MOCK_ORIGIN + '/api/auth/login', {
  method: 'POST', headers: { 'Content-Type': 'application/json' },
  body: JSON.stringify({ userName: 'dmitry', password: 'wrong' }),
});
add('wrong password is refused', badLogin.status === 401, `HTTP ${badLogin.status}`);

const blocked = await fetch(MOCK_ORIGIN + '/api/auth/login', {
  method: 'POST', headers: { 'Content-Type': 'application/json' },
  body: JSON.stringify({ userName: 'archive', password: 'demo1234' }),
});
add('blocked account is refused', blocked.status === 403, `HTTP ${blocked.status}`);

// Panel + explorer
await openConsole(page, { scenario: 'default', pagePath: '/', panel: false });
const panelHidden = await page.locator('.mock-panel').count();
add('scenario panel is hidden by default', panelHidden === 0);
await page.goto(MOCK_ORIGIN + '/?__scenario=default&__panel=1', { waitUntil: 'domcontentloaded' });
await settle(page);
const panelVisible = await page.locator('.mock-panel').isVisible().catch(() => false);
add('scenario panel opens with ?__panel=1', panelVisible);

const explorer = await browser.newPage();
await explorer.goto(MOCK_ORIGIN + '/__design/scenarios.html', { waitUntil: 'networkidle' });
const cards = await explorer.locator('.card').count();
add('scenario explorer lists every scenario', cards >= 30, `${cards} cards`);

// Screenshot determinism
await openConsole(page, { scenario: 'default', pagePath: '/' });
const shotA = await page.screenshot({ animations: 'disabled' });
await openConsole(page, { scenario: 'default', pagePath: '/' });
const shotB = await page.screenshot({ animations: 'disabled' });
const hashA = crypto.createHash('sha256').update(shotA).digest('hex');
const hashB = crypto.createHash('sha256').update(shotB).digest('hex');
add('screenshots are deterministic for a fixed scenario', hashA === hashB, hashA.slice(0, 12));

report.externalHosts = [...hosts];
add('no unexpected external hosts', [...hosts].every((host) => host.includes('jsdelivr')),
  hosts.size ? [...hosts].join(', ') : 'none');

fs.mkdirSync(path.join(DESIGN_ROOT, 'reports'), { recursive: true });
fs.writeFileSync(path.join(DESIGN_ROOT, 'reports', 'mock-acceptance.json'), JSON.stringify(report, null, 1));
const failed = report.checks.filter((check) => !check.ok);
console.log(`\n${report.checks.length - failed.length}/${report.checks.length} checks passed`);
await context.close();
await browser.close();
if (failed.length) process.exit(1);
