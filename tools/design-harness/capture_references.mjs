// Capture real, public product references for art-direction research.
// Public pages only; no login, paywall or access-control bypass.

import fs from 'node:fs';
import path from 'node:path';
import { launch, newContext, ensureDir, DESIGN_ROOT } from './lib.mjs';

const OUT = path.join(DESIGN_ROOT, 'references', 'approved');
const REPORT = path.join(DESIGN_ROOT, 'research', 'reference-library.json');
ensureDir(OUT);

const TARGETS = [
  { id: 'home-assistant-demo', url: 'https://demo.home-assistant.io/', wait: 9000, note: 'official public demo' },
  { id: 'apple-home-appstore', url: 'https://apps.apple.com/us/app/home/id1110145103', wait: 4000, note: 'official App Store listing' },
  { id: 'apple-home-marketing', url: 'https://www.apple.com/home-app/', wait: 3000, note: 'official product page' },
  { id: 'unifi-wifi', url: 'https://ui.com/wifi', wait: 5000, note: 'official product page' },
  { id: 'linear-home', url: 'https://linear.app/', wait: 4000, note: 'official product page with embedded UI' },
  { id: 'raycast-home', url: 'https://www.raycast.com/', wait: 4000, note: 'official product page' },
];

const browser = await launch();
const results = [];
for (const target of TARGETS) {
  const context = await newContext(browser, { viewport: { width: 1440, height: 960 } });
  const page = await context.newPage();
  const record = { ...target, capturedAt: new Date().toISOString(), images: [] };
  try {
    await page.goto(target.url, { waitUntil: 'domcontentloaded', timeout: 45000 });
    await page.waitForTimeout(target.wait);
    record.title = await page.title();
    record.finalUrl = page.url();
    const file = path.join(OUT, target.id + '.png');
    await page.screenshot({ path: file, fullPage: false });
    record.screenshot = path.relative(DESIGN_ROOT, file);
    // Collect the largest visible images (often the product screenshots).
    record.images = await page.evaluate(() => {
      return [...document.querySelectorAll('img')]
        .map((img) => ({ src: img.currentSrc || img.src, w: img.naturalWidth, h: img.naturalHeight, alt: img.alt || '' }))
        .filter((img) => img.src && img.w >= 600 && img.h >= 300)
        .slice(0, 8);
    });
    // App Store gallery assets are usually in a picture/source set.
    if (target.id.startsWith('apple')) {
      const sources = await page.evaluate(() => {
        const urls = new Set();
        document.querySelectorAll('source, img').forEach((node) => {
          const srcset = node.getAttribute('srcset') || '';
          (srcset ? srcset.split(',') : [node.getAttribute('src') || '']).forEach((part) => {
            const url = part.trim().split(' ')[0];
            if (/mzstatic|apple\.com\/v\//.test(url)) urls.add(url);
          });
        });
        return [...urls].slice(0, 12);
      });
      record.assetUrls = sources;
    }
    console.log(target.id, '→', record.title, record.screenshot);
  } catch (error) {
    record.error = String(error).slice(0, 300);
    console.log(target.id, 'FAILED', record.error);
  }
  results.push(record);
  await context.close();
}
fs.writeFileSync(REPORT, JSON.stringify({ generatedAt: new Date().toISOString(), references: results }, null, 1));
console.log('report:', REPORT);
await browser.close();
