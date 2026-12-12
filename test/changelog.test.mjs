import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, readPkg } from '../scripts/project.mjs';
import { releaseNotes } from '../scripts/changelog.mjs';

test('CHANGELOG.md has notes for the package.json version', () => {
  const { version } = readPkg();
  const found = releaseNotes(fs.readFileSync(path.join(ROOT, 'CHANGELOG.md'), 'utf8'), version);
  assert.ok(found, `add a "## ${version}" section to CHANGELOG.md`);
});

test('release notes: section, optional title, next heading ends it', () => {
  const md = '# Changelog\n\n## 1.2.0 — Faster\n\n- a\n- b\n\n## [1.1.0]\n\nfirst\n\n## v1.0.0\n';
  assert.deepEqual(releaseNotes(md, '1.2.0'), { title: 'v1.2.0 — Faster', notes: '- a\n- b' });
  assert.deepEqual(releaseNotes(md, '1.1.0'), { title: 'v1.1.0', notes: 'first' });
  assert.equal(releaseNotes(md, '1.0.0'), null, 'empty section');
  assert.equal(releaseNotes(md, '1.3.0'), null, 'missing section');
  assert.equal(releaseNotes('## 1.2.10\n\nx\n', '1.2.1'), null, 'no prefix match');
});
