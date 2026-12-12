import fs from 'node:fs';
import { launch, newContext, openConsole, settle } from './lib.mjs';

const BASE = 'http://127.0.0.1:8787';
const results = [];
function check(name, ok, detail) {
    results.push({ name, ok: Boolean(ok), detail });
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}${detail ? ' — ' + detail : ''}`);
}
const browser = await launch();

// Operator: navigation + rooms + status + devices + automation.
{
    const context = await newContext(browser, { viewport: { width: 1440, height: 1000 } });
    const page = await context.newPage();
    const errors = [];
    page.on('pageerror', (error) => errors.push(String(error)));
    await openConsole(page, { scenario: 'default', pagePath: '/?lang=en' });
    await settle(page);
    await page.waitForTimeout(600);

    const nav = await page.evaluate(() => {
        const active = document.querySelector('.sidebar-btn.active');
        const style = getComputedStyle(active);
        return { shadow: style.boxShadow, aria: active.getAttribute('aria-current'), background: style.backgroundColor };
    });
    check('navigation has no inset accent bar', !/inset/.test(nav.shadow), nav.shadow);
    check('navigation exposes aria-current', nav.aria === 'page', nav.aria);

    await page.evaluate(() => window.showMainSection('place'));
    await page.waitForTimeout(600);
    check('rooms use domain controls', (await page.locator('.atlas-domain-row').count()) > 0);
    check('rooms have no rendered arc gauges', (await page.locator('.console-gauge--arc:visible').count()) === 0);

    await page.evaluate(() => window.showMainSection('status'));
    await page.waitForTimeout(500);
    check('status has summary-first hierarchy', (await page.locator('.status-summary').count()) === 1 && (await page.locator('#statusDiagnostics').count()) === 1);

    await page.evaluate(() => window.showMainSection('devices'));
    await page.waitForTimeout(500);
    check('device register has search and filters', (await page.locator('.atlas-register-search').count()) === 1 && (await page.locator('.atlas-filter-btn').count()) >= 4);
    await page.locator('[data-device-filter="offline"]').click();
    await page.waitForTimeout(250);
    check('offline filter narrows the register', (await page.locator('#deviceTableBody tr[data-ieee]:visible').count()) === 1);
    const fullRestoreVisible = await page.locator('#fullRestoreDevicesBtn').isVisible();
    check('destructive restore is hidden behind More actions', !fullRestoreVisible);

    await page.evaluate(() => window.showMainSection('automation'));
    await page.waitForTimeout(900);
    check('automation rows expose a readable rule summary', (await page.locator('.atlas-automation-summary').count()) > 0);

    await page.locator('.atlas-automation-name').first().click();
    await page.waitForTimeout(500);
    const sections = await page.locator('#automationEditDialog .automation-edit-section .upload-title').allInnerTexts();
    check('automation editor uses When/If/Then semantics', sections.includes('When') && sections.includes('If') && sections.includes('Then'), sections.join(', '));
    const widths = await page.locator('#automationEditDialog input[type="text"]:visible').evaluateAll((els) => els.map((el) => el.getBoundingClientRect().width));
    check('automation text inputs are content-aware', widths.every((width) => width <= 1100), widths.join(','));

    // Device editor advanced disclosure.
    await page.keyboard.press('Escape');
    await page.waitForTimeout(250);
    if (await page.locator('#unsavedChangesDialog').isVisible()) {
        await page.locator('#unsavedChangesDialog button').filter({hasText:'Close without saving'}).click();
        await page.waitForTimeout(250);
    }
    await page.evaluate(() => window.showMainSection('devices'));
    await page.waitForTimeout(400);
    await page.locator('[data-device-filter="all"]').click();
    await page.waitForTimeout(250);
    await page.locator('#deviceTableBody tr[data-ieee]:visible').first().click();
    await page.waitForTimeout(500);
    check('device editor has a collapsed advanced section', (await page.locator('#deviceAdvancedDetails').count()) === 1 && !(await page.locator('#deviceAdvancedDetails').evaluate((el) => el.open)));
    const fieldWidths = await page.locator('#parameter-tab-settings .field > input:visible').evaluateAll((els) => els.map((el) => el.getBoundingClientRect().width));
    check('device fields are not stretched across the dialog', fieldWidths.every((width) => width <= 640), fieldWidths.join(','));

    check('operator page has no page errors', errors.length === 0, errors.join(' | '));
    await context.close();
}

// Simple-user page.
{
    const context = await newContext(browser, { viewport: { width: 1440, height: 1000 } });
    const page = await context.newPage();
    const errors = [];
    page.on('pageerror', (error) => errors.push(String(error)));
    await openConsole(page, { scenario: 'role-simple', pagePath: '/user?__panel=0&lang=ru' });
    await settle(page);
    await page.waitForTimeout(600);
    check('simple dashboard has one clear title', (await page.locator('.user-dashboard-title').count()) === 1);
    check('simple dashboard uses domain controls', (await page.locator('.atlas-domain-row').count()) >= 8);
    check('simple dashboard has no arc gauges', (await page.locator('.console-gauge--arc:visible').count()) === 0);
    check('simple dashboard has no page errors', errors.length === 0, errors.join(' | '));
    await context.close();
}

// Mobile overflow + read-only roles.
{
    const context = await newContext(browser, { viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true });
    const page = await context.newPage();
    await openConsole(page, { scenario: 'default', pagePath: '/?lang=en' });
    await settle(page);
    await page.waitForTimeout(500);
    for (const section of ['overview', 'devices', 'place', 'automation', 'status']) {
        await page.evaluate((name) => window.showMainSection(name), section);
        await page.waitForTimeout(300);
        const overflow = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
        check(`390px ${section} has no horizontal overflow`, overflow <= 0, String(overflow));
    }
    await context.close();
}

const failed = results.filter((r) => !r.ok);
fs.mkdirSync('../../.design/reports', { recursive: true });
fs.writeFileSync('../../.design/reports/ux-regression.json', JSON.stringify({ generatedAt: new Date().toISOString(), results }, null, 2));
await browser.close();
console.log(`\n${results.length} checks, ${failed.length} failed`);
process.exit(failed.length ? 1 : 0);
