// Capture every design direction with identical data, viewports and states.
//
//   node capture_prototypes.mjs --out ../../.design/screenshots/concepts
//
// Directions are directories under design/prototypes with a manifest.json.
// The prototypes read the same mock API as the application, so the datasets are
// identical across directions; only the design differs.

import fs from 'node:fs';
import path from 'node:path';
import { launch, newContext, settle, ensureDir, slug, collectProblems, DESIGN_ROOT, MOCK_ORIGIN } from './lib.mjs';

const args = process.argv.slice(2);
const arg = (name, fallback) => {
  const i = args.indexOf('--' + name);
  return i >= 0 ? args[i + 1] : fallback;
};
const outRoot = path.resolve(arg('out', path.join(DESIGN_ROOT, 'screenshots', 'concepts')));
const reportPath = path.resolve(arg('report', path.join(DESIGN_ROOT, 'reports', 'concept-capture.json')));
const scenario = arg('scenario', 'default');
const only = arg('directions', '');
const viewports = (arg('viewports', '1440x900,390x844')).split(',').map((v) => v.split('x').map(Number));
const protoRoot = path.join(DESIGN_ROOT, 'prototypes');

const directions = fs.existsSync(protoRoot)
  ? fs.readdirSync(protoRoot).filter((name) => {
      const manifest = path.join(protoRoot, name, 'manifest.json');
      return fs.existsSync(manifest) && (!only || only.split(',').includes(name));
    })
  : [];

if (!directions.length) {
  console.error('No prototypes with manifest.json under', protoRoot);
  process.exit(1);
}

const axeSource = fs.readFileSync(path.resolve('node_modules/axe-core/axe.min.js'), 'utf8');
const browser = await launch();
const results = [];

for (const dir of directions) {
  const manifest = JSON.parse(fs.readFileSync(path.join(protoRoot, dir, 'manifest.json'), 'utf8'));
  for (const viewport of viewports) {
    const context = await newContext(browser, { viewport: { width: viewport[0], height: viewport[1] } });
    const page = await context.newPage();
    const errors = [];
    page.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
    for (const screen of manifest.screens) {
      const url = `${MOCK_ORIGIN}/__proto/${dir}/index.html?screen=${encodeURIComponent(screen)}&__scenario=${scenario}&__panel=0`;
      await page.goto(url, { waitUntil: 'domcontentloaded' });
      await settle(page);
      await page.waitForTimeout(250);
      const file = path.join(outRoot, dir, `${slug(screen)}__${viewport[0]}x${viewport[1]}.png`);
      ensureDir(path.dirname(file));
      await page.screenshot({ path: file, animations: 'disabled' });
      let axe = { violations: [] };
      try {
        await page.evaluate(axeSource);
        axe = await page.evaluate(async () => {
          const r = await window.axe.run(document, {
            runOnly: { type: 'tag', values: ['wcag2a', 'wcag2aa', 'wcag21a', 'wcag21aa'] },
            resultTypes: ['violations'],
          });
          return { violations: r.violations.map((v) => ({ id: v.id, impact: v.impact, nodes: v.nodes.length, help: v.help })) };
        });
      } catch (error) {
        axe = { error: String(error).slice(0, 200) };
      }
      const problems = await collectProblems(page);
      results.push({
        direction: dir,
        name: manifest.name,
        screen,
        viewport,
        screenshot: path.relative(DESIGN_ROOT, file),
        axe,
        problems,
        errors: [...errors],
      });
      errors.length = 0;
    }
    await context.close();
  }
}

ensureDir(path.dirname(reportPath));
fs.writeFileSync(reportPath, JSON.stringify({ generatedAt: new Date().toISOString(), scenario, results }, null, 1));
for (const dir of directions) {
  const rows = results.filter((r) => r.direction === dir);
  const violations = rows.reduce((n, r) => n + (r.axe?.violations?.length || 0), 0);
  console.log(`${dir}: ${rows.length} captures, axe=${violations}, errors=${rows.reduce((n, r) => n + r.errors.length, 0)}`);
}
console.log('report:', reportPath);
await browser.close();
