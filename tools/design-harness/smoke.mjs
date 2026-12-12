// Scenario coverage smoke test.
//
//   node smoke.mjs --out ../../.design/screenshots/before/scenarios
//
// For every scenario: open the shell, walk every main section, and record what
// broke. This is the check that decides whether the mock is good enough to do
// visual work against — not a screenshot gallery.

import fs from 'node:fs';
import path from 'node:path';
import { launch, newContext, openConsole, settle, ensureDir, slug, collectProblems, DESIGN_ROOT } from './lib.mjs';

const args = process.argv.slice(2);
const arg = (name, fallback) => {
  const i = args.indexOf('--' + name);
  return i >= 0 ? args[i + 1] : fallback;
};
const outDir = path.resolve(arg('out', path.join(DESIGN_ROOT, 'screenshots', 'before', 'scenarios')));
const reportDir = path.resolve(arg('reports', path.join(DESIGN_ROOT, 'reports')));
const only = arg('scenarios', '');
const shotStates = (arg('shots', 'status,devices,place')).split(',');
const SECTIONS = ['place', 'status', 'network', 'devices', 'automation', 'cameras', 'scenes',
  'consoles', 'security', 'interconnect', 'system', 'account'];

const catalogue = await (await fetch('http://127.0.0.1:8787/__mock/scenarios')).json();
const scenarios = catalogue.scenarios
  .map((s) => s.id)
  .filter((id) => !only || only.split(',').includes(id));

ensureDir(outDir);
ensureDir(reportDir);
const browser = await launch();
const context = await newContext(browser, { viewport: { width: 1440, height: 900 } });
const page = await context.newPage();
const log = { console: [], pageErrors: [], bad: [], failed: [] };
page.on('console', (m) => { if (m.type() === 'error') log.console.push(m.text().slice(0, 240)); });
page.on('pageerror', (e) => log.pageErrors.push(String(e).slice(0, 300)));
page.on('response', (r) => { if (r.url().includes('/api/') && r.status() >= 400) log.bad.push(`${r.status()} ${r.url().split('/api/')[1]}`); });
page.on('requestfailed', (r) => { if (!r.url().startsWith('http://127.0.0.1')) log.failed.push(r.url().slice(0, 160)); });

const results = [];
for (const id of scenarios) {
  log.console.length = 0; log.pageErrors.length = 0; log.bad.length = 0; log.failed.length = 0;
  const row = { scenario: id, sections: {}, errors: {}, shots: [] };
  try {
    await openConsole(page, { scenario: id, pagePath: '/' });
    const loginVisible = await page.locator('#loginOverlay').isVisible().catch(() => false);
    row.loginScreen = loginVisible;
    row.url = page.url();
    for (const section of SECTIONS) {
      const btn = page.locator(`.sidebar-btn[data-section="${section}"]`);
      if ((await btn.count()) === 0) { row.sections[section] = 'absent'; continue; }
      const visible = await btn.first().isVisible().catch(() => false);
      if (!visible) { row.sections[section] = 'hidden'; continue; }
      await btn.first().click({ timeout: 4000 }).catch(() => {});
      await page.waitForTimeout(160);
      const active = await page.locator(`#section-${section}.active`).count();
      row.sections[section] = active ? 'ok' : 'not-activated';
      if (shotStates.includes(section)) {
        const file = path.join(outDir, `${id}__${section}.png`);
        await page.screenshot({ path: file, animations: 'disabled' });
        row.shots.push(path.relative(DESIGN_ROOT, file));
      }
    }
    row.problems = await collectProblems(page);
  } catch (error) {
    row.fatal = String(error).slice(0, 400);
  }
  row.errors = { console: [...log.console], pageErrors: [...log.pageErrors], api: [...log.bad], failed: [...log.failed] };
  results.push(row);
  const bad = row.sections ? Object.entries(row.sections).filter(([, v]) => v === 'not-activated').map(([k]) => k) : [];
  console.log(
    `${id.padEnd(20)} sections=${Object.keys(row.sections || {}).length} bad=${bad.join(',') || '-'} ` +
    `console=${row.errors.console.length} api=${row.errors.api.length} page=${row.errors.pageErrors.length}`
  );
}

const report = { generatedAt: new Date().toISOString(), results };
fs.writeFileSync(path.join(reportDir, 'scenario-smoke.json'), JSON.stringify(report, null, 1));
await context.close();
await browser.close();
console.log('report:', path.join(reportDir, 'scenario-smoke.json'));
