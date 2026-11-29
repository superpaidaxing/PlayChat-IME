// Run once by the installer (as the signed-in user). PlayChat commits English, so punctuation typed between
// messages should be English too. Only an untouched default `punctuation_lock = "follow"` is changed; a value the
// player picked in Settings is kept. Byte-level edit: the rest of config.toml (Chinese comments) is untouched.
import fs from 'node:fs';
import path from 'node:path';

const local = process.env.LOCALAPPDATA;
const file = local && path.join(local, 'PlayChatIME', 'data', 'config.toml');
const marker = file && path.join(path.dirname(file), 'migrated-punctuation-beta10');
export function migrate(text) {
  return text.replace(/^(\s*punctuation_lock\s*=\s*)"follow"/m, '$1"english"');
}
if (file && fs.existsSync(file) && !fs.existsSync(marker)) {
  try {
    const before = fs.readFileSync(file, 'latin1');
    const after = migrate(before);
    if (after !== before) fs.writeFileSync(file, after, 'latin1');
    fs.writeFileSync(marker, '');
  } catch {}
}
