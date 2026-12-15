import { test } from 'node:test';
import assert from 'node:assert/strict';
import { linkLabel, parseInline, parseMarkdown, safeHref } from '../../web/js/model/markdown.js';

// What GitHub's --generate-notes writes (the release workflow uses it), as the API sends it.
const GENERATED = [
  '<!-- Release notes generated using configuration in .github/release.yml at v0.6.0 -->',
  '',
  "## What's Changed",
  '* Startup screen: your own picture or GIF by @Hyla15 in https://github.com/Hyla15/canchecked-screen/pull/5',
  '* Update: a new firmware waits 8 s before it confirms itself by @Hyla15 in https://github.com/Hyla15/canchecked-screen/pull/6',
  '',
  '',
  '**Full Changelog**: https://github.com/Hyla15/canchecked-screen/compare/v0.5.1...v0.6.0',
].join('\r\n');

test('generated release notes: heading, list with short links, bold line', () => {
  const blocks = parseMarkdown(GENERATED);
  assert.deepEqual(blocks.map((b) => b.type), ['heading', 'list', 'paragraph']);
  assert.deepEqual(blocks[0], { type: 'heading', level: 2, spans: [{ text: "What's Changed" }] });
  const items = blocks[1].items;
  assert.equal(items.length, 2);
  assert.deepEqual(items[0], [
    { text: 'Startup screen: your own picture or GIF by @Hyla15 in ' },
    { text: '#5', href: 'https://github.com/Hyla15/canchecked-screen/pull/5' },
  ]);
  assert.deepEqual(blocks[2].spans, [
    { text: 'Full Changelog', strong: true },
    { text: ': ' },
    { text: 'v0.5.1...v0.6.0', href: 'https://github.com/Hyla15/canchecked-screen/compare/v0.5.1...v0.6.0' },
  ]);
});

test('no markers are left in the text', () => {
  const text = parseMarkdown(GENERATED).flatMap((b) => (b.items ? b.items.flat() : b.spans)).map((s) => s.text).join('');
  assert.ok(!/[#*]{2}|<!--/.test(text), text);
});

test('paragraph lines keep their line breaks; a blank line starts a new paragraph', () => {
  const blocks = parseMarkdown('First line\nsecond line\n\nNew paragraph');
  assert.deepEqual(blocks, [
    { type: 'paragraph', spans: [{ text: 'First line' }, { br: true }, { text: 'second line' }] },
    { type: 'paragraph', spans: [{ text: 'New paragraph' }] },
  ]);
});

test('lists: ordered, bullets, continuation lines', () => {
  const blocks = parseMarkdown('1. one\n2. two\n   more of two\n- a\n+ b');
  assert.deepEqual(blocks, [
    { type: 'list', ordered: true, items: [[{ text: 'one' }], [{ text: 'two more of two' }]] },
    { type: 'list', ordered: false, items: [[{ text: 'a' }], [{ text: 'b' }]] },
  ]);
});

test('headings of every level, rules and code blocks', () => {
  const blocks = parseMarkdown('# One #\n### Three\n---\n```\nx = 1;\n  y\n```\n#nohashtag');
  assert.deepEqual(blocks, [
    { type: 'heading', level: 1, spans: [{ text: 'One' }] },
    { type: 'heading', level: 3, spans: [{ text: 'Three' }] },
    { type: 'rule' },
    { type: 'code', text: 'x = 1;\n  y' },
    { type: 'paragraph', spans: [{ text: '#nohashtag' }] },
  ]);
});

test('inline: code, emphasis, links; snake_case and arithmetic stay as they are', () => {
  assert.deepEqual(parseInline('Use `pio run` and *mind* _this_'), [
    { text: 'Use ' }, { text: 'pio run', code: true }, { text: ' and ' }, { text: 'mind', em: true }, { text: ' ' }, { text: 'this', em: true },
  ]);
  assert.deepEqual(parseInline('set ap_off_after_min to 2 * 3 * 4'), [{ text: 'set ap_off_after_min to 2 * 3 * 4' }]);
  assert.deepEqual(parseInline('see [the docs](https://example.com/a) or <https://example.com/b>.'), [
    { text: 'see ' }, { text: 'the docs', href: 'https://example.com/a' }, { text: ' or ' },
    { text: 'https://example.com/b', href: 'https://example.com/b' }, { text: '.' },
  ]);
  assert.deepEqual(parseInline('at https://example.com/x.'), [{ text: 'at ' }, { text: 'https://example.com/x', href: 'https://example.com/x' }, { text: '.' }]);
  assert.deepEqual(parseInline('\\*not bold\\*'), [{ text: '*not bold*' }]);
  assert.deepEqual(parseInline('2 *3 and 4'), [{ text: '2 *3 and 4' }], 'an opening mark that is never closed');
  assert.deepEqual(parseInline('a *b * c* d'), [{ text: 'a ' }, { text: 'b * c', em: true }, { text: ' d' }]);
});

test('only http(s) links become links', () => {
  assert.ok(parseInline('[click](javascript:alert(1))').every((s) => !s.href));
  assert.deepEqual(parseInline('[x](javascript:alert)'), [{ text: 'x' }]);
  assert.equal(safeHref('javascript:alert(1)'), null);
  assert.equal(safeHref('data:text/html,hi'), null);
  assert.equal(safeHref('https://github.com/'), 'https://github.com/');
});

test('HTML in the notes is text, never markup', () => {
  const blocks = parseMarkdown('<img src=x onerror=alert(1)> <b>bold</b>');
  assert.deepEqual(blocks, [{ type: 'paragraph', spans: [{ text: '<img src=x onerror=alert(1)> <b>bold</b>' }] }]);
});

test('GitHub links are shortened', () => {
  assert.equal(linkLabel('https://github.com/a/b/pull/12'), '#12');
  assert.equal(linkLabel('https://github.com/a/b/issues/3'), '#3');
  assert.equal(linkLabel('https://github.com/a/b/compare/v1.0.0...v1.1.0'), 'v1.0.0...v1.1.0');
  assert.equal(linkLabel('https://example.com/pull/1'), 'https://example.com/pull/1');
});

test('empty or missing notes give no blocks', () => {
  assert.deepEqual(parseMarkdown(''), []);
  assert.deepEqual(parseMarkdown(undefined), []);
  assert.deepEqual(parseMarkdown('<!-- only a comment -->\n\n'), []);
});
