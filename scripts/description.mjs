// Homebrew Channel app page (fullDescriptionUrl): assets/description.html with
// "What's new" from CHANGELOG.md inserted at <!-- WHATS_NEW -->.
//
//   node scripts/description.mjs [version]   (default: package.json version)
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { ROOT, readPkg } from './project.mjs';
import { releaseNotes } from './changelog.mjs';

const escape = (s) => s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
// Code spans are set aside first, so ** inside them stays literal while bold
// may still wrap them.
const inline = (s) => {
  const code = [];
  return escape(s)
    .replace(/`([^`]+)`/g, (m, c) => '\u0000' + (code.push(c) - 1) + '\u0000')
    .replace(/\*\*(.+?)\*\*/g, '<b>$1</b>')
    .replace(/\u0000(\d+)\u0000/g, (m, i) => '<code>' + code[i] + '</code>');
};

// Enough Markdown for changelog notes, not full CommonMark: "### " headings,
// "- " / "* " lists (indented lines continue an item; blank lines between items
// keep one list), paragraphs. An unindented line after a list starts a paragraph.
export function markdownToHtml(md) {
  const out = [];
  let para = [];
  let list = null;
  const flush = () => {
    if (para.length) out.push('<p>' + inline(para.join(' ')) + '</p>');
    if (list) out.push('<ul>\n' + list.map((item) => '<li>' + inline(item) + '</li>').join('\n') + '\n</ul>');
    para = [];
    list = null;
  };
  for (const raw of md.split('\n')) {
    const line = raw.trim();
    const heading = line.match(/^#{3,}\s+(.*)$/);
    const item = line.match(/^[-*]\s+(.*)$/);
    if (!line) { if (!list) flush(); }
    else if (heading) { flush(); out.push('<h4>' + inline(heading[1]) + '</h4>'); }
    else if (item) { if (para.length) flush(); (list = list || []).push(item[1]); }
    else if (list && /^\s/.test(raw)) list[list.length - 1] += ' ' + line;
    else { if (list) flush(); para.push(line); }
  }
  flush();
  return out.join('\n');
}

export function description(template, changelog, version) {
  const found = releaseNotes(changelog, version);
  if (!found) throw new Error(`CHANGELOG.md has no "## ${version}" section with notes`);
  if (!template.includes('<!-- WHATS_NEW -->')) throw new Error('template has no <!-- WHATS_NEW --> marker');
  const whatsNew = `<h3>What's new in ${escape(found.title)}</h3>\n` + markdownToHtml(found.notes);
  return template.replace('<!-- WHATS_NEW -->', () => whatsNew);
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const version = process.argv[2] || readPkg().version;
  const read = (f) => fs.readFileSync(path.join(ROOT, f), 'utf8');
  try {
    process.stdout.write(description(read('assets/description.html'), read('CHANGELOG.md'), version));
  } catch (e) {
    console.error('description: ' + e.message);
    process.exit(1);
  }
}
