// No access to the user's installed fonts is needed for this test.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const demo = resolve(process.argv[2], 'demo');
const { fontRequests, indexFonts, addLocalFonts } = await import(pathToFileURL(resolve(demo, 'local-fonts.mjs')));
const request = (name, weight = 400, italic = false) => ({ name, weight, italic });
const splash = readFileSync(new URL('../../../docs/samples/splash.ass', import.meta.url), 'utf8');
assert.deepEqual(fontRequests(splash), [request('Segoe UI Black')]);
assert.deepEqual(fontRequests(readFileSync(resolve(demo, 'sample.ass'), 'utf8')), []);
assert.deepEqual(fontRequests(new Uint8Array([0xff, 0xfe])), []);
const script = [
  '[Script Info]', '[V4+ Styles]',
  'Style: Default,Sample,60,0,0,0,0,0,0,0,0',
  'Style: Heading,Sample,60,0,0,0,0,-1,0,0,0',
  'Style: Unused,Other,60,0,0,0,0,0,0,0,0',
  '[Events]',
  'Comment: 0,0:00:00.00,0:00:03.00,Unused,,0,0,0,,Ignored',
  'Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,One, two{\\b1\\i1}three{\\rHeading}four',
  'Dialogue: 0,0:00:00.00,0:00:03.00,Unused,,0,0,0,,{\\fn@本地\\blur3\\bord1}字{\\p1\\fnUnused}m 0 0',
  'Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\\fnSample Heavy}A{\\fn\\b600}B{\\b0}A',
].join('\r\n');
const requested = fontRequests(script);
assert.deepEqual(requested, [request('Sample'), request('Sample', 700, true), request('Sample', 700),
  request('@本地'), request('Sample Heavy'), request('Sample', 600)]);
assert.deepEqual(fontRequests('1\n00:00:01,000 --> 00:00:03,100\n<font face="Sample">Hello\nworld</font>'),
  [request('Sample', 700)]);
const reads = [];
function entry(family, style, fullName, postscriptName) {
  return { family, style, fullName, postscriptName, async blob() {
    reads.push(postscriptName);
    return new Blob([postscriptName]);
  } };
}
const regular = entry('Sample', 'Regular', 'Sample', 'SampleMT');
const bold = entry('Sample', 'Bold', 'Sample Negreta', 'Sample-Bold');
const boldItalic = entry('Sample', 'Bold Italic', 'Sample Negreta cursiva', 'Sample-BoldItalic');
const heavy = entry('Sample', 'Heavy', 'Sample Heavy', 'SampleHeavy');
const han = entry('Local', 'Regular', '本地', 'Local-Regular');
const other = entry('Other', 'Regular', 'Other', 'Other-Regular');
const lookup = indexFonts([other, heavy, boldItalic, regular, bold, han]);
assert.deepEqual(requested.map(lookup), [regular, boldItalic, bold, han, heavy, bold]);
assert.equal(lookup(request('sample bold')), bold);
assert.equal(lookup(request('SampleMT')), regular);
assert.equal(lookup(request('Missing')), undefined);
assert.deepEqual(reads, []);
const added = [];
const renderer = { async addFont(name, data) {
  assert.equal(new TextDecoder().decode(data), name);
  added.push(name);
} };
const { loaded, missing } = await addLocalFonts(renderer, [...requested, request('Missing')], lookup);
assert.deepEqual([...missing], ['Missing']);
assert.deepEqual(reads, ['SampleMT', 'Sample-BoldItalic', 'Sample-Bold', 'Local-Regular', 'SampleHeavy']);
assert.deepEqual(added, reads);
const next = await addLocalFonts(renderer, [request('Sample')], lookup, loaded);
assert.deepEqual([...next.loaded.keys()], [regular]);
assert.equal(reads.length, 5);
assert.equal(added.length, 6);
other.blob = async () => { throw new Error('Unavailable'); };
const partial = await addLocalFonts(renderer, [request('Other'), request('Sample')], lookup);
assert.deepEqual([...partial.failed], ['Other']);
assert.deepEqual([...partial.loaded.keys()], [regular]);
console.log('Preview font requests, face matching, reuse and partial failure passed');
