// Deterministic screenshot + accessibility capture for the Mini-HA console.
//
//   node capture.mjs --out ../../.design/screenshots/before/desktop \
//     --viewport 1440x900 --scenario default --sections all
//
// Every run uses the same scenario, seed, viewport and frozen clock, so before
// and after images are comparable pixel-for-pixel where the design allows it.

import fs from 'node:fs';
import path from 'node:path';
import { launch, newContext, openConsole, settle, ensureDir, slug, collectProblems, DESIGN_ROOT } from './lib.mjs';

const args = process.argv.slice(2);
function arg(name, fallback) {
  const i = args.indexOf('--' + name);
  return i >= 0 ? args[i + 1] : fallback;
}
const flag = (name) => args.includes('--' + name);

const viewportArg = arg('viewport', '1440x900');
const [vw, vh] = viewportArg.split('x').map(Number);
const scenario = arg('scenario', 'default');
const outDir = path.resolve(arg('out', path.join(DESIGN_ROOT, 'screenshots', 'before', slug(viewportArg))));
const reportDir = path.resolve(arg('reports', path.join(DESIGN_ROOT, 'reports')));
const pageKind = arg('page', 'console'); // console | user | login
const offlineIcons = flag('offline-icons');
const runAxe = !flag('no-axe');
const tag = arg('tag', 'baseline');

const MAIN_SECTIONS = [
  'place', 'status', 'network', 'devices', 'automation', 'cameras', 'scenes',
  'consoles', 'security', 'interconnect', 'system', 'account',
];
const TABS = {
  network: ['wifi', 'mqtt', 'zigbee'],
  system: ['log', 'update', 'hardware', 'date-time', 'internal-db', 'maintenance'],
};

const axeSource = fs.readFileSync(path.resolve('node_modules/axe-core/axe.min.js'), 'utf8');

function attachLog(page) {
  const log = { console: [], pageErrors: [], failedRequests: [], badResponses: [] };
  page.on('console', (msg) => {
    if (msg.type() === 'error' || msg.type() === 'warning') {
      log.console.push({ type: msg.type(), text: msg.text().slice(0, 400) });
    }
  });
  page.on('pageerror', (err) => log.pageErrors.push(String(err).slice(0, 500)));
  page.on('requestfailed', (req) => {
    const url = req.url();
    if (url.startsWith('http://127.0.0.1')) return;
    log.failedRequests.push({ url: url.slice(0, 300), reason: req.failure()?.errorText || '' });
  });
  page.on('response', (res) => {
    const url = res.url();
    if (url.includes('/api/') && res.status() >= 400) {
      log.badResponses.push({ url: url.replace('http://127.0.0.1:8787', ''), status: res.status() });
    }
  });
  return log;
}

function resetLog(log) {
  log.console.length = 0;
  log.pageErrors.length = 0;
  log.failedRequests.length = 0;
  log.badResponses.length = 0;
}

async function axeScan(page) {
  if (!runAxe) return { skipped: true };
  try {
    await page.evaluate(axeSource);
    const result = await page.evaluate(async () => {
      const r = await window.axe.run(document, {
        runOnly: { type: 'tag', values: ['wcag2a', 'wcag2aa', 'wcag21a', 'wcag21aa', 'best-practice'] },
        resultTypes: ['violations'],
      });
      return r.violations.map((v) => ({
        id: v.id,
        impact: v.impact,
        help: v.help,
        nodes: v.nodes.length,
        targets: v.nodes.slice(0, 6).map((n) => n.target.join(' ')),
      }));
    });
    return { violations: result };
  } catch (error) {
    return { error: String(error).slice(0, 300) };
  }
}

async function captureState(page, log, name, outFile) {
  await page.waitForTimeout(350);
  const problems = await collectProblems(page);
  const axe = await axeScan(page);
  ensureDir(path.dirname(outFile));
  await page.screenshot({ path: outFile, animations: 'disabled' });
  return {
    state: name,
    screenshot: path.relative(DESIGN_ROOT, outFile),
    problems,
    axe,
    console: [...log.console],
    pageErrors: [...log.pageErrors],
    failedRequests: [...log.failedRequests],
    badResponses: [...log.badResponses],
  };
}

async function main() {
  ensureDir(outDir);
  ensureDir(reportDir);
  const browser = await launch();
  const context = await newContext(browser, { viewport: { width: vw, height: vh }, offlineIcons });
  const page = await context.newPage();
  const log = attachLog(page);
  const results = [];

  if (pageKind === 'user') {
    await openConsole(page, { scenario, pagePath: '/user' });
    results.push(await captureState(page, log, 'user', path.join(outDir, `${scenario}__user.png`)));
  } else if (pageKind === 'login') {
    await openConsole(page, { scenario: 'login', pagePath: '/', auto: false });
    results.push(await captureState(page, log, 'login', path.join(outDir, 'login__sign-in.png')));
    await page.fill('#loginUserName', 'dmitry');
    await page.fill('#loginPassword', 'wrong-password');
    await page.click('#loginForm button[type=submit]');
    await page.waitForTimeout(600);
    results.push(await captureState(page, log, 'login-error', path.join(outDir, 'login__error.png')));
  } else {
    await openConsole(page, { scenario, pagePath: '/' });
    const sections = arg('sections', 'all') === 'all' ? MAIN_SECTIONS : arg('sections', '').split(',');
    for (const section of sections) {
      resetLog(log);
      const button = page.locator(`.sidebar-btn[data-section="${section}"]`);
      if ((await button.count()) === 0) {
        results.push({ state: section, missing: true });
        continue;
      }
      await button.click();
      await settle(page);
      results.push(
        await captureState(page, log, section, path.join(outDir, `${scenario}__${section}.png`))
      );
      const tabs = TABS[section];
      if (tabs) {
        for (const tab of tabs) {
          const tabButton = page.locator(`.tab-btn[data-tab="${tab}"]`).first();
          if ((await tabButton.count()) === 0) continue;
          resetLog(log);
          await tabButton.click();
          await settle(page);
          results.push(
            await captureState(page, log, `${section}:${tab}`,
              path.join(outDir, `${scenario}__${section}-${tab}.png`))
          );
        }
      }
    }
  }

  const report = {
    generatedAt: new Date().toISOString(),
    scenario,
    pageKind,
    viewport: { width: vw, height: vh },
    offlineIcons,
    tag,
    base: 'http://127.0.0.1:8787',
    results,
    summary: {
      states: results.length,
      consoleErrors: results.reduce((n, r) => n + (r.console?.length || 0), 0),
      pageErrors: results.reduce((n, r) => n + (r.pageErrors?.length || 0), 0),
      axeViolations: results.reduce((n, r) => n + (r.axe?.violations?.length || 0), 0),
      horizontalOverflow: results.filter((r) => r.problems?.horizontalOverflow).length,
      unhandledMockOps: [...new Set(results.flatMap((r) => r.problems?.unhandled || []))],
    },
  };
  const reportPath = path.join(reportDir, `${tag}-${pageKind}-${slug(viewportArg)}.json`);
  fs.writeFileSync(reportPath, JSON.stringify(report, null, 1));
  console.log(JSON.stringify(report.summary, null, 1));
  console.log('report:', reportPath);
  await context.close();
  await browser.close();
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
