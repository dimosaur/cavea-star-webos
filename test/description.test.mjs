import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, readPkg } from '../scripts/project.mjs';
import { description, markdownToHtml } from '../scripts/description.mjs';

test('Homebrew Channel description: what\'s new at its marker', () => {
  const read = (f) => fs.readFileSync(path.join(ROOT, f), 'utf8');
  const html = description(read('assets/description.html'), read('CHANGELOG.md'), readPkg().version);
  assert.ok(html.includes("<h3>What's new in v" + readPkg().version));
  assert.ok(!html.includes('WHATS_NEW'));
});

test('changelog markdown → html', () => {
  assert.equal(markdownToHtml('Intro <b>\nline.\n\n- **a** `x`\n- b & c'),
    '<p>Intro &lt;b&gt; line.</p>\n<ul>\n<li><b>a</b> <code>x</code></li>\n<li>b &amp; c</li>\n</ul>');
  assert.equal(markdownToHtml('### Fixed\n\n- x'), '<h4>Fixed</h4>\n<ul>\n<li>x</li>\n</ul>');
  // No blank lines needed around headings and lists.
  assert.equal(markdownToHtml('### Fixed\n- a\n  wrapped\n- b\nIntro:\n- c'),
    '<h4>Fixed</h4>\n<ul>\n<li>a wrapped</li>\n<li>b</li>\n</ul>\n<p>Intro:</p>\n<ul>\n<li>c</li>\n</ul>');
  assert.equal(markdownToHtml('- a\n\n- b\n\nafter'), '<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n<p>after</p>', 'loose list stays one list');
  assert.equal(markdownToHtml('`a**b**` **c**'), '<p><code>a**b**</code> <b>c</b></p>');
  assert.equal(markdownToHtml('**use `x`**'), '<p><b>use <code>x</code></b></p>');
  assert.throws(() => description('<p></p>', '## 1.0.0\n\nx\n', '1.0.0'), /marker/);
  assert.throws(() => description('<!-- WHATS_NEW -->', '', '1.0.0'), /no "## 1.0.0"/);
});
