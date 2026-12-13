// Capture representative interaction states (dialogs) for the baseline.
//
//   node capture_dialogs.mjs
//
// Each state is reachable from a named section and button. Screenshots are
// stored under .design/screenshots/before/dialogs/ and summarized in
// .design/reports/baseline-dialogs.json.

import fs from 'node:fs';
import path from 'node:path';
import { launch, newContext, openConsole, settle, ensureDir, DESIGN_ROOT } from './lib.mjs';

const OUT = path.join(DESIGN_ROOT, 'screenshots', 'before', 'dialogs');
const REPORT = path.join(DESIGN_ROOT, 'reports', 'baseline-dialogs.json');
ensureDir(OUT);

const STATES = [
  { id: 'device-search', section: 'devices', button: '#addDeviceBtn' },
  { id: 'console-editor', section: 'consoles', buttonText: 'Add console' },
  { id: 'automation-editor', section: 'automation', buttonText: 'Add' },
  { id: 'user-editor', section: 'security', buttonText: 'Add user' },
  { id: 'camera-editor', section: 'cameras', buttonText: 'Add' },
  { id: 'full-backup', section: 'system', tab: 'maintenance', buttonText: 'Full backup' },
];

const browser = await launch();
const context = await newContext(browser, { viewport: { width: 1440, height: 900 } });
const page = await context.newPage();
const results = [];
for (const state of STATES) {
  await openConsole(page, { scenario: 'default', pagePath: '/' });
  await page.click(`.sidebar-btn[data-section="${state.section}"]`);
  await page.waitForTimeout(250);
  if (state.tab) {
    await page.click(`.tab-btn[data-tab="${state.tab}"]`);
    await page.waitForTimeout(250);
  }
  if (state.button) {
    await page.click(state.button);
  } else {
    const button = page.locator(`#section-${state.section} button`, { hasText: state.buttonText }).first();
    await button.click();
  }
  await settle(page);
  const overlay = await page.evaluate(() => {
    const nodes = [...document.querySelectorAll('.dialog-overlay, .scene-bind-overlay, [role="dialog"]')];
    const visible = nodes.find((node) => {
      const rect = node.getBoundingClientRect();
      return rect.width > 0 && rect.height > 0 && getComputedStyle(node).display !== 'none';
    });
    return visible ? { id: visible.id, role: visible.getAttribute('role'), ariaModal: visible.getAttribute('aria-modal') } : null;
  });
  const file = path.join(OUT, `${state.id}.png`);
  await page.screenshot({ path: file, animations: 'disabled' });
  results.push({ ...state, overlay, screenshot: path.relative(DESIGN_ROOT, file) });
  console.log(state.id, '→', overlay);
}
fs.writeFileSync(REPORT, JSON.stringify({ generatedAt: new Date().toISOString(), results }, null, 1));
console.log('report:', REPORT);
await context.close();
await browser.close();
