// Release notes from CHANGELOG.md: the section under "## <version>" (optionally
// "## <version> — Title"), up to the next "## " heading.
//
//   node scripts/changelog.mjs [version]          notes (default: package.json version)
//   node scripts/changelog.mjs --title [version]  release title, e.g. "v1.2.0 — Title"
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { ROOT, readPkg } from './project.mjs';

const HEADING_RE = /^##\s+\[?v?(\d+\.\d+\.\d+)\]?(?:\s*[-–—:]\s*(.*?))?\s*$/;

export function releaseNotes(changelog, version) {
  const lines = changelog.split(/\r?\n/);
  const start = lines.findIndex((l) => (l.match(HEADING_RE) || [])[1] === version);
  if (start < 0) return null;
  let end = lines.findIndex((l, i) => i > start && /^##\s/.test(l));
  if (end < 0) end = lines.length;
  const notes = lines.slice(start + 1, end).join('\n').trim();
  if (!notes) return null;
  const title = lines[start].match(HEADING_RE)[2];
  return { title: 'v' + version + (title ? ' — ' + title : ''), notes };
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const args = process.argv.slice(2);
  const wantTitle = args[0] === '--title';
  const version = (wantTitle ? args[1] : args[0]) || readPkg().version;
  const file = path.join(ROOT, 'CHANGELOG.md');
  const found = fs.existsSync(file) ? releaseNotes(fs.readFileSync(file, 'utf8'), version) : null;
  if (!found) {
    console.error(`changelog: CHANGELOG.md has no "## ${version}" section with notes`);
    process.exit(1);
  }
  console.log(wantTitle ? found.title : found.notes);
}
