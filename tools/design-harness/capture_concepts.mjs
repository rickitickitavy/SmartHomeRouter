// Capture the three replacement concepts across screens, viewports, themes and states.
import fs from 'node:fs';
import path from 'node:path';
import { launch, newContext, settle, DESIGN_ROOT, ensureDir } from './lib.mjs';

const concepts = ['hearth', 'atlas', 'daylight'];
const screens = ['overview', 'rooms', 'devices', 'automations', 'device'];
const viewports = [
  { name: 'desktop', width: 1440, height: 900 },
  { name: 'mobile', width: 390, height: 844 },
];
const states = ['default', 'dense', 'empty', 'domain-offline', 'content-stress'];
const output = path.join(DESIGN_ROOT, 'screenshots', 'concepts');
const report = { generatedAt: new Date().toISOString(), captures: [] };
const browser = await launch();

async function capture({ concept, screen, width, height, theme, scenario, suffix }) {
  const dir = path.join(output, concept);
  ensureDir(dir);
  const context = await newContext(browser, { viewport: { width, height } });
  const page = await context.newPage();
  const errors = [];
  page.on('pageerror', (error) => errors.push(String(error)));
  page.on('console', (message) => { if (message.type() === 'error') errors.push(message.text()); });
  const url = `http://127.0.0.1:8787/__proto/${concept}/index.html?screen=${screen}&__scenario=${scenario}` + (theme ? `&theme=${theme}` : '');
  await page.goto(url, { waitUntil: 'domcontentloaded', timeout: 45000 });
  await page.waitForFunction(() => window.__PROTO_READY__ === true, { timeout: 20000 }).catch(() => {});
  await settle(page);
  const name = `${screen}${suffix}__${width}x${height}.png`;
  await page.screenshot({ path: path.join(dir, name) });
  const metrics = await page.evaluate(() => ({
    scrollWidth: document.documentElement.scrollWidth,
    clientWidth: document.documentElement.clientWidth,
    bodyHeight: document.body.scrollHeight,
    title: document.title,
  }));
  report.captures.push({ concept, screen, theme: theme || null, scenario, width, height, file: path.relative(DESIGN_ROOT, path.join(dir, name)), errors, metrics });
  console.log(concept, name, 'errors=' + errors.length, 'overflow=' + (metrics.scrollWidth > metrics.clientWidth + 2));
  await context.close();
}

for (const concept of concepts) {
  for (const viewport of viewports) {
    for (const screen of screens) {
      await capture({ concept, screen, width: viewport.width, height: viewport.height, theme: null, scenario: 'default', suffix: '' });
    }
  }
}
for (const concept of concepts) {
  const theme = concept === 'atlas' ? 'light' : 'dark';
  await capture({ concept, screen: 'overview', width: 1440, height: 900, theme, scenario: 'default', suffix: '-' + theme });
}
for (const concept of concepts) {
  for (const scenario of states.filter((name) => name !== 'default')) {
    await capture({ concept, screen: 'overview', width: 1440, height: 900, theme: null, scenario, suffix: '-' + scenario });
  }
}
fs.writeFileSync(path.join(DESIGN_ROOT, 'reports', 'concept-round2-capture.json'), JSON.stringify(report, null, 1));
console.log('captures:', report.captures.length);
await browser.close();
