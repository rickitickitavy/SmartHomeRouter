// Shared Playwright bootstrap for the design harness.
// Keeps browser resolution, determinism and mock-safety in one place.

import { chromium } from 'playwright';
import fs from 'node:fs';
import path from 'node:path';

export const MOCK_ORIGIN = process.env.MOCK_ORIGIN || 'http://127.0.0.1:8787';
export const DESIGN_ROOT = process.env.DESIGN_ROOT || path.resolve(process.cwd(), '../../.design');

export function resolveExecutable() {
  // Prefer Playwright's own pinned browser; DSH_CHROMIUM exists for machines
  // where only a system Chrome is available.
  if (process.env.DSH_CHROMIUM) return process.env.DSH_CHROMIUM;
  return undefined;
}

export async function launch() {
  const executablePath = resolveExecutable();
  return chromium.launch({ executablePath, args: ['--font-render-hinting=none'] });
}

export async function newContext(browser, { viewport = { width: 1440, height: 900 }, offlineIcons = false } = {}) {
  const context = await browser.newContext({
    viewport,
    deviceScaleFactor: 1,
    colorScheme: 'dark',
    reducedMotion: 'reduce',
    locale: 'en-GB',
    timezoneId: 'Europe/Moscow',
  });
  if (offlineIcons) {
    // The gateway runs on a LAN with no internet. Blocking the MDI CDN shows the
    // real offline rendering instead of the developer-machine rendering.
    await context.route('**cdn.jsdelivr.net/**', (route) => route.abort());
    await context.route('**fonts.googleapis.com/**', (route) => route.abort());
  }
  await context.addInitScript(() => {
    const style = document.createElement('style');
    style.textContent =
      '*,*::before,*::after{animation-duration:0.001s!important;animation-delay:0s!important;' +
      'transition-duration:0s!important;caret-color:transparent!important;scroll-behavior:auto!important}';
    const attach = () => document.documentElement && document.documentElement.appendChild(style);
    if (document.documentElement) attach();
    else document.addEventListener('DOMContentLoaded', attach);
  });
  return context;
}

export async function settle(page, timeout = 15000) {
  await page.waitForLoadState('domcontentloaded');
  await page.waitForTimeout(300);
  try {
    await page.waitForLoadState('networkidle', { timeout });
  } catch {
    /* live sockets keep the network busy; DOM state below is the real gate */
  }
  await page.evaluate(() => document.fonts && document.fonts.ready);
  await page.waitForTimeout(400);
}

export async function openConsole(page, { scenario = 'default', pagePath = '/', panel = false, auto = true } = {}) {
  const url = new URL(pagePath, MOCK_ORIGIN);
  url.searchParams.set('__scenario', scenario);
  url.searchParams.set('__panel', panel ? '1' : '0');
  if (!auto) url.searchParams.set('__auto', '0');
  await page.goto(url.toString(), { waitUntil: 'domcontentloaded' });
  await settle(page);
  return page;
}

export function ensureDir(dir) {
  fs.mkdirSync(dir, { recursive: true });
  return dir;
}

export function slug(text) {
  return String(text)
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-|-$/g, '');
}

export async function collectProblems(page) {
  return page.evaluate(() => {
    const unhandled = window.__MOCK_UNHANDLED__ || [];
    const visible = (el) => {
      if (!el) return false;
      const rect = el.getBoundingClientRect();
      const style = getComputedStyle(el);
      return rect.width > 0 && rect.height > 0 && style.visibility !== 'hidden' && style.display !== 'none';
    };
    const overflow = [];
    for (const el of document.querySelectorAll('body *')) {
      if (!visible(el)) continue;
      const r = el.getBoundingClientRect();
      if (r.width > 2 && r.right > window.innerWidth + 2) {
        overflow.push({
          tag: el.tagName.toLowerCase(),
          id: el.id || '',
          cls: String(el.className || '').slice(0, 80),
          right: Math.round(r.right),
        });
        if (overflow.length > 20) break;
      }
    }
    return {
      title: document.title,
      scrollWidth: document.documentElement.scrollWidth,
      clientWidth: document.documentElement.clientWidth,
      horizontalOverflow: document.documentElement.scrollWidth > document.documentElement.clientWidth + 2,
      overflowing: overflow,
      unhandled,
    };
  });
}
