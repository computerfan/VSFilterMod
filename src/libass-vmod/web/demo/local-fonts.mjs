// A preload hint for the preview only. The renderer still parses the original
// file and selects faces, including embedded fonts, collections and fallback.
const key = name => name.trim().replace(/^@/, '').normalize('NFC').toLowerCase();
const base = { name: 'Arial', weight: 700, italic: false };

export function fontRequests(script) {
  if (typeof script !== 'string') return []; // Preserve legacy code pages in Wasm.
  const styles = new Map(), requests = new Map();
  const lines = script.split(/\r\n?|\n/);
  let ass = false;
  for (const line of lines) {
    if (/^\s*\[(?:Script Info|Events)\]/i.test(line)) ass = true;
    const match = /^\s*Style:\s*(.*)/i.exec(line);
    if (!match) continue;
    const fields = match[1].split(',', 9);
    if (fields.length === 9) styles.set(fields[0].trim().toLowerCase(), {
      name: fields[1].trim() || base.name, weight: +fields[7] ? 700 : 400, italic: !!+fields[8],
    });
  }
  const style = name => styles.get(name.trim().replace(/^\*/, '').toLowerCase());
  const fallback = style('Default') || base;
  function scan(text, original) {
    let current = { ...original }, drawing = false, start = 0;
    const remember = end => {
      if (drawing || !text.slice(start, end).replace(/\\[nNh]/g, '').trim()) return;
      const { name, weight, italic } = current;
      requests.set(JSON.stringify([key(name), weight, italic]), { name, weight, italic });
    };
    for (const tag of text.matchAll(/\{[^{}]*\}|<\/?(?:font\b[^<>]*|[bi])>/gi)) {
      remember(tag.index);
      start = tag.index + tag[0].length;
      if (tag[0][0] === '<') {
        const face = /\bface\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+))/i.exec(tag[0]);
        if (face) current.name = face[1] || face[2] || face[3] || original.name;
        else if (/^<\/font/i.test(tag[0])) current.name = original.name;
        else if (/^<\/?b>/i.test(tag[0])) current.weight = tag[0][1] === '/' ? original.weight : 700;
        else if (/^<\/?i>/i.test(tag[0])) current.italic = tag[0][1] !== '/' || original.italic;
        continue;
      }
      for (const item of tag[0].slice(1, -1).split('\\').slice(1)) {
        const value = item.slice(1).trim();
        if (item.startsWith('fn')) {
          const name = item.slice(2).trim();
          current.name = name && name !== '0' ? name : original.name;
        } else if (item[0] === 'r' && (!value || style(value))) {
          current = { ...(style(value) || original) };
          drawing = false;
        } else if (/^p\d+$/.test(item)) drawing = +value > 0;
        else if (/^i[01]?$/.test(item)) current.italic = value ? !!+value : original.italic;
        else if (/^b\d*$/.test(item))
          current.weight = value === '0' ? 400 : value === '1' ? 700 : +value >= 100 ? +value : original.weight;
      }
    }
    remember(text.length);
  }
  if (ass) {
    for (const line of lines) {
      // Text can itself contain commas. Ignore comment events and unused styles.
      const event = /^\s*Dialogue:\s*(?:[^,]*,){3}([^,]*),(?:[^,]*,){5}(.*)$/i.exec(line);
      if (event) scan(event[2], style(event[1]) || fallback);
    }
  } else {
    // Keep multiline SRT cues together so HTML font changes span line breaks.
    for (const cue of lines.join('\n').split(/\n[ \t]*\n/)) {
      const timing = /^.*-->.*\n/m.exec(cue);
      if (timing) scan(cue.slice(timing.index + timing[0].length), fallback);
    }
  }
  return [...requests.values()];
}

function attributes(face) {
  const style = key(face.style || '').replace(/[\s-]/g, '');
  const weight = /black|heavy/.test(style) ? 900 : /extrabold|ultrabold/.test(style) ? 800
    : /demi|semibold/.test(style) ? 600 : /bold/.test(style) ? 700 : /medium/.test(style) ? 500
    : /thin/.test(style) ? 100 : /extralight|ultralight/.test(style) ? 200 : /light/.test(style) ? 300 : 400;
  return { face, weight, italic: /italic|oblique/.test(style) };
}

// Local Font Access may report a localized full name and a different family
// name. A named weight can be a face within a larger typographic family.
export function indexFonts(faces) {
  const families = new Map(), names = new Map();
  for (const face of faces) {
    const entry = attributes(face), family = key(face.family);
    if (!families.has(family)) families.set(family, []);
    families.get(family).push(entry);
    for (const name of [face.fullName, face.postscriptName, face.family + ' ' + face.style])
      if (name) names.set(key(name), entry);
  }
  return ({ name, weight, italic }) => {
    const id = key(name), exact = names.get(id);
    let choices = families.get(id);
    if (!choices && exact) {
      if (exact.italic || (!italic && weight === 400)) return exact.face;
      choices = families.get(key(exact.face.family));
      if (exact.weight !== 400) weight = exact.weight;
    }
    let best, distance = Infinity;
    for (const candidate of choices || []) {
      const score = Math.abs(candidate.weight - weight) + (candidate.italic === italic ? 0 : 50);
      if (score < distance) { best = candidate.face; distance = score; }
    }
    return best;
  };
}

// Never import the whole system collection. Add each requested face once,
// after the track's own fonts and explicit files, before its first draw.
export async function addLocalFonts(renderer, requests, lookup, cache = new Map()) {
  const loaded = new Map(), missing = new Set(), failed = new Set(), seen = new Set();
  let remaining = 128 * 1024 * 1024;
  for (const request of requests) {
    const face = lookup(request);
    if (!face) { missing.add(request.name); continue; }
    if (seen.has(face)) continue;
    seen.add(face);
    const name = face.fullName || face.postscriptName;
    let bytes = cache.get(face);
    try {
      if (seen.size > 32) throw new RangeError();
      if (!bytes) {
        const blob = await face.blob();
        if (blob.size > remaining) throw new RangeError();
        bytes = await blob.arrayBuffer();
      }
      if (!bytes.byteLength || bytes.byteLength > remaining) throw new RangeError();
      await renderer.addFont(face.postscriptName || name, bytes);
    } catch (e) {
      // One inaccessible or unsupported face must not lose the whole track.
      if (e.code === -3) throw e;
      failed.add(name);
      continue;
    }
    remaining -= bytes.byteLength;
    loaded.set(face, bytes);
  }
  return { loaded, missing, failed };
}
