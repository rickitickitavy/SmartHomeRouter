// Pixel comparison between two capture sets.
//
//   node visual-diff.mjs --before ../../.design/screenshots/before/desktop \
//     --after ../../.design/screenshots/after/latest --out ../../.design/reviews/diff
//
// Matching file names only. Missing captures are reported, never invented.

import fs from 'node:fs';
import path from 'node:path';
import pixelmatch from 'pixelmatch';
import { PNG } from 'pngjs';
import { ensureDir } from './lib.mjs';

const args = process.argv.slice(2);
const arg = (name, fallback) => {
  const i = args.indexOf('--' + name);
  return i >= 0 ? args[i + 1] : fallback;
};

const beforeDir = path.resolve(arg('before'));
const afterDir = path.resolve(arg('after'));
const outDir = path.resolve(arg('out'));
const threshold = Number(arg('threshold', '0.12'));
const include = arg('include', '');

function pngFiles(dir) {
  if (!fs.existsSync(dir)) return [];
  return fs
    .readdirSync(dir)
    .filter((name) => name.endsWith('.png') && (!include || name.includes(include)))
    .sort();
}

ensureDir(outDir);
const beforeFiles = pngFiles(beforeDir);
const afterFiles = pngFiles(afterDir);
const afterSet = new Set(afterFiles);
const rows = [];

for (const name of beforeFiles) {
  if (!afterSet.has(name)) {
    rows.push({ name, status: 'missing-after' });
    continue;
  }
  const a = PNG.sync.read(fs.readFileSync(path.join(beforeDir, name)));
  const b = PNG.sync.read(fs.readFileSync(path.join(afterDir, name)));
  if (a.width !== b.width || a.height !== b.height) {
    rows.push({ name, status: 'size-changed', before: [a.width, a.height], after: [b.width, b.height] });
    continue;
  }
  const diff = new PNG({ width: a.width, height: a.height });
  const changed = pixelmatch(a.data, b.data, diff.data, a.width, a.height, { threshold });
  fs.writeFileSync(path.join(outDir, name.replace('.png', '__diff.png')), PNG.sync.write(diff));
  rows.push({
    name,
    status: changed === 0 ? 'identical' : 'changed',
    changedPixels: changed,
    totalPixels: a.width * a.height,
    changedPercent: Number(((changed / (a.width * a.height)) * 100).toFixed(2)),
  });
}

for (const name of afterFiles) {
  if (!beforeFiles.includes(name)) rows.push({ name, status: 'new' });
}

const summary = {
  generatedAt: new Date().toISOString(),
  before: beforeDir,
  after: afterDir,
  threshold,
  compared: rows.filter((r) => r.status === 'changed' || r.status === 'identical').length,
  changed: rows.filter((r) => r.status === 'changed').length,
  identical: rows.filter((r) => r.status === 'identical').length,
  missing: rows.filter((r) => r.status === 'missing-after').length,
  sizeChanged: rows.filter((r) => r.status === 'size-changed').length,
  new: rows.filter((r) => r.status === 'new').length,
  rows,
};

fs.writeFileSync(path.join(outDir, 'diff-report.json'), JSON.stringify(summary, null, 1));
console.log(JSON.stringify({ compared: summary.compared, changed: summary.changed, identical: summary.identical,
  missing: summary.missing, sizeChanged: summary.sizeChanged, new: summary.new }, null, 1));
console.log('report:', path.join(outDir, 'diff-report.json'));
