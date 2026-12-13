// Round-3 full-resolution capture: 5 screens × 3 concepts × 5 viewports,
// plus themes, scenarios, dialogs and development pages.
import fs from 'node:fs';
import path from 'node:path';
import { launch, newContext, settle, DESIGN_ROOT, ensureDir } from './lib.mjs';

const OUT = path.join(DESIGN_ROOT, 'screenshots/round3');
const concepts = ['hearth', 'atlas', 'daylight'];
const screens = ['overview', 'rooms', 'devices', 'automations', 'device'];
const viewports = [
  { name: '1440x900', width: 1440, height: 900 },
  { name: '1280x800', width: 1280, height: 800 },
  { name: '1920x1080', width: 1920, height: 1080 },
  { name: '834x1112', width: 834, height: 1112 },
  { name: '390x844', width: 390, height: 844 },
];
const scenarios = ['default', 'dense', 'empty', 'domain-offline', 'domain-low-battery', 'content-stress', 'loading', 'error-server'];
const report = { generatedAt: new Date().toISOString(), vision: 'native', captures: [] };
const browser = await launch();

async function capture({ concept, screen, width, height, scenario = 'default', theme = null, suffix = '', fullPage = false, dialog = false, dev = false, devPath = null, label = null, filter = null }) {
  const dir = dev ? path.join(OUT, 'dev') : path.join(OUT, concept);
  ensureDir(dir);
  const context = await newContext(browser, { viewport: { width, height } });
  const page = await context.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  const base = dev ? `http://127.0.0.1:8787${devPath}` : `http://127.0.0.1:8787/__proto/${concept}/index.html?screen=${screen}&__scenario=${scenario}`;
  const url = base + (theme ? (base.includes('?') ? '&' : '?') + 'theme=' + theme : '') + (filter ? (base.includes('?') || theme ? '&' : '?') + 'filter=' + filter : '') + (scenario === 'loading' ? (base.includes('?') || theme || filter ? '&' : '?') + 'demo=loading' : '');
  await page.goto(url, { waitUntil: 'domcontentloaded', timeout: 45000 });
  if (!dev) { if (scenario === 'loading') await page.waitForTimeout(900); else if (scenario === 'error-server') await page.waitForTimeout(2200); else await page.waitForFunction(() => window.__PROTO_READY__ === true, { timeout: 25000 }).catch(() => {}); }
  await settle(page);
  await page.waitForTimeout(140);
  if (dialog) {
    const button = page.locator('[data-new-rule]').first();
    if (await button.count()) { await button.click(); await page.waitForTimeout(300); }
  }
  const file = path.join(dir, `${label || screen}${suffix}__${width}x${height}.png`);
  await page.screenshot({ path: file, fullPage });
  const metrics = await page.evaluate(() => ({ scrollWidth: document.documentElement.scrollWidth, clientWidth: document.documentElement.clientWidth, height: document.body.scrollHeight }));
  if (scenario === 'error-server') errors.splice(0, errors.length, ...errors.filter((message) => !/Failed to load resource/.test(message)));
  report.captures.push({ concept: dev ? 'shared' : concept, screen: label || screen, width, height, scenario, theme, file: path.relative(DESIGN_ROOT, file), errors, metrics, dialog });
  console.log((dev ? 'shared' : concept), (label || screen) + suffix, width + 'x' + height, 'errors=' + errors.length, 'overflow=' + (metrics.scrollWidth > metrics.clientWidth + 2));
  await context.close();
}

for (const concept of concepts) {
  for (const vp of viewports) {
    for (const screen of screens) await capture({ concept, screen, width: vp.width, height: vp.height });
  }
}
for (const concept of concepts) {
  const alt = concept === 'atlas' ? 'light' : 'dark';
  await capture({ concept, screen: 'overview', width: 1440, height: 900, theme: alt, suffix: '-' + alt });
}
for (const concept of concepts) {
  for (const scenario of scenarios.filter((s) => s !== 'default')) {
    await capture({ concept, screen: 'overview', width: 1440, height: 900, scenario, suffix: '-' + scenario });
  }
  await capture({ concept, screen: 'devices', width: 1440, height: 900, scenario: 'role-viewer', suffix: '-viewer' });
  await capture({ concept, screen: 'devices', width: 1440, height: 900, scenario: 'domain-offline', suffix: '-offline-filter' });
  await capture({ concept, screen: 'devices', width: 1440, height: 900, scenario: 'default', suffix: '-active-filter', filter: 'offline' });
  await capture({ concept, screen: 'automations', width: 1440, height: 900, dialog: true, suffix: '-dialog' });
}
for (const concept of concepts) await capture({ concept, screen: 'components', label: concept + '-components', width: 1440, height: 900, dev: true, devPath: `/__proto/${concept}/components.html`, fullPage: true, suffix: '' });
await capture({ concept: 'shared', screen: 'icon-gallery', label: 'icon-gallery', width: 1440, height: 900, dev: true, devPath: '/__design/shared/icon-gallery.html', fullPage: true, suffix: '' });
await capture({ concept: 'shared', screen: 'compare', label: 'compare', width: 1600, height: 1000, dev: true, devPath: '/__proto/compare/index.html', suffix: '' });
fs.writeFileSync(path.join(DESIGN_ROOT, 'reports/round3-capture-final.json'), JSON.stringify(report, null, 1));
console.log('captures', report.captures.length, 'errors', report.captures.reduce((n, c) => n + c.errors.length, 0), 'overflow', report.captures.filter((c) => c.metrics.scrollWidth > c.metrics.clientWidth + 2).length);
await browser.close();
