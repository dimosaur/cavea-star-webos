// Runs a webOS CLI command (ares-*) from the project's devDependency
// @webos-tools/cli, on the same Node as this script.
//
// All CLI state (device list in .webos/…, the TV's SSH key in .ssh/) lives in
// <project>/.ares-home, never in the user's real home directory.
//
// CLI usage:  node scripts/ares.mjs <ares-command> [args…]
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { ROOT } from './project.mjs';

const CLI_BIN = path.join(ROOT, 'node_modules', '@webos-tools', 'cli', 'bin');
const ARES_HOME = path.join(ROOT, '.ares-home');

// Runs `cmd args…` in the project root; returns the exit status.
export function ares(cmd, args) {
  const script = path.join(CLI_BIN, `${cmd}.js`);
  if (!fs.existsSync(script)) {
    console.error(`ares: ${cmd} not found in @webos-tools/cli; run "npm ci --ignore-scripts"`);
    return 1;
  }
  fs.mkdirSync(path.join(ARES_HOME, '.ssh'), { recursive: true, mode: 0o700 });
  // The CLI keeps its device list in APPDATA (else HOME) and the SSH key in HOME (else USERPROFILE).
  const env = { ...process.env, HOME: ARES_HOME, USERPROFILE: ARES_HOME, APPDATA: ARES_HOME };
  const r = spawnSync(process.execPath, [script, ...args], { stdio: 'inherit', cwd: ROOT, env });
  if (r.error) console.error(`ares: ${r.error.message}`);
  return r.status;
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const [cmd, ...args] = process.argv.slice(2);
  if (!cmd || !/^ares(-[a-z]+)*$/.test(cmd)) {
    console.error('usage: node scripts/ares.mjs <ares-command> [args…]   e.g. ares-setup-device');
    process.exit(2);
  }
  process.exit(ares(cmd, args) ?? 1);
}
