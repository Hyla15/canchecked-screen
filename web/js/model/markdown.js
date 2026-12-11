// Reads the Markdown of release notes (GitHub's generated notes, or written by hand) into
// plain blocks, so the Update tab can show them as text with headings and lists instead of
// "##" and "*". Only what release notes use: headings, paragraphs, lists, code, rules,
// bold, italic, inline code and links. Never HTML: the page builds the elements itself, so
// nothing in the notes can run as code.
//
// Blocks:  { type: 'heading', level, spans } | { type: 'paragraph', spans }
//          | { type: 'list', ordered, items: [spans] } | { type: 'code', text } | { type: 'rule' }
// Spans:   { text } | { text, strong } | { text, em } | { text, code } | { text, href } | { br }

const HEADING = /^ {0,3}(#{1,6})[ \t]+(.*?)(?:[ \t]+#+)?[ \t]*$/;
const RULE = /^ {0,3}([-*_])(?:[ \t]*\1){2,}[ \t]*$/;
const ITEM = /^[ \t]*([*+-]|\d{1,9}[.)])[ \t]+(.*)$/;
const FENCE = /^ {0,3}(```|~~~)/;

// Bare links: up to a space or bracket; punctuation at the end belongs to the sentence.
const URL_RE = /https?:\/\/[^\s<>()[\]]+/y;
const TRAILING = /[.,;:!?'"]+$/;

export function safeHref(url) {
  return /^https?:\/\/[^\s]+$/i.test(url) ? url : null;
}

// What a bare GitHub link shows: "#12" for a pull request or issue, "v0.5.1...v0.6.0" for a
// comparison, otherwise the address itself.
export function linkLabel(url) {
  const m = /^https:\/\/github\.com\/[^/]+\/[^/]+\/(?:pull|issues)\/(\d+)\/?$/.exec(url);
  if (m) return `#${m[1]}`;
  const c = /^https:\/\/github\.com\/[^/]+\/[^/]+\/compare\/([^/?#]+)$/.exec(url);
  if (c) return c[1];
  return url;
}

function pushText(spans, text) {
  if (!text) return;
  const last = spans[spans.length - 1];
  if (last && Object.keys(last).length === 1 && 'text' in last) last.text += text;
  else spans.push({ text });
}

// Closing `marker` at or after `from`, not directly after a space ("2 * 3 * 4" is no emphasis).
function closing(s, marker, from) {
  for (let i = s.indexOf(marker, from); i >= 0; i = s.indexOf(marker, i + 1)) {
    if (i > from && s[i - 1] !== ' ') return i;
  }
  return -1;
}

export function parseInline(s) {
  const spans = [];
  let i = 0;
  let plain = '';
  const flush = () => { pushText(spans, plain); plain = ''; };
  while (i < s.length) {
    const ch = s[i];
    if (ch === '\\' && i + 1 < s.length && /[\\`*_[\]()#+\-.!<>~]/.test(s[i + 1])) {
      plain += s[i + 1];
      i += 2;
      continue;
    }
    if (ch === '`') {
      const end = s.indexOf('`', i + 1);
      if (end > i + 1) {
        flush();
        spans.push({ text: s.slice(i + 1, end), code: true });
        i = end + 1;
        continue;
      }
    }
    if ((ch === '*' || ch === '_') && s[i + 1] === ch && s[i + 2] && s[i + 2] !== ' ') {
      const end = closing(s, ch + ch, i + 2);
      if (end > 0) {
        flush();
        spans.push({ text: textOf(s.slice(i + 2, end)), strong: true });
        i = end + 2;
        continue;
      }
    }
    // *italic*; _italic_ only between words' edges, so snake_case_names stay as they are.
    const wordBefore = i > 0 && /[0-9A-Za-z]/.test(s[i - 1]);
    if ((ch === '*' || (ch === '_' && !wordBefore)) && s[i + 1] && s[i + 1] !== ' ' && s[i + 1] !== ch) {
      const end = closing(s, ch, i + 1);
      const wordAfter = end > 0 && /[0-9A-Za-z]/.test(s[end + 1] || '');
      if (end > 0 && !(ch === '_' && wordAfter)) {
        flush();
        spans.push({ text: textOf(s.slice(i + 1, end)), em: true });
        i = end + 1;
        continue;
      }
    }
    if (ch === '[') {
      const m = /^\[([^\]]*)\]\(([^)\s]*)\)/.exec(s.slice(i));
      if (m) {
        flush();
        const href = safeHref(m[2]);
        const text = textOf(m[1]) || m[2];
        spans.push(href ? { text, href } : { text });
        i += m[0].length;
        continue;
      }
    }
    if (ch === '<') {
      const m = /^<(https?:\/\/[^\s>]+)>/.exec(s.slice(i));
      if (m) {
        flush();
        spans.push({ text: linkLabel(m[1]), href: m[1] });
        i += m[0].length;
        continue;
      }
    }
    if (ch === 'h' && !(i > 0 && /[0-9A-Za-z]/.test(s[i - 1]))) {
      URL_RE.lastIndex = i;
      const m = URL_RE.exec(s);
      if (m) {
        const url = m[0].replace(TRAILING, '');
        flush();
        spans.push({ text: linkLabel(url), href: url });
        i += url.length;
        continue;
      }
    }
    plain += ch;
    i++;
  }
  flush();
  return spans;
}

// The text of spans, for a part that is shown in one style (a bold part, a link's words).
function textOf(s) {
  return parseInline(s).map((p) => p.text || '').join('');
}

export function parseMarkdown(text) {
  const lines = String(text || '')
    .replace(/\r\n?/g, '\n')
    .replace(/<!--[\s\S]*?-->/g, '')  // GitHub puts a comment above generated notes
    .split('\n');
  const blocks = [];
  let para = null;   // lines of the open paragraph
  let list = null;   // the open list block, its items as raw text until it closes
  let code = null;   // lines of the open code block

  const closePara = () => {
    if (!para) return;
    const spans = [];
    para.forEach((l, n) => {
      if (n) spans.push({ br: true });
      spans.push(...parseInline(l.trim()));
    });
    blocks.push({ type: 'paragraph', spans });
    para = null;
  };
  const closeList = () => {
    if (!list) return;
    blocks.push({ type: 'list', ordered: list.ordered, items: list.items.map((t) => parseInline(t.trim())) });
    list = null;
  };

  for (const line of lines) {
    if (code) {
      if (FENCE.test(line)) {
        blocks.push({ type: 'code', text: code.join('\n') });
        code = null;
      } else {
        code.push(line);
      }
      continue;
    }
    if (FENCE.test(line)) {
      closePara();
      closeList();
      code = [];
      continue;
    }
    if (!line.trim()) {
      closePara();
      closeList();
      continue;
    }
    const heading = HEADING.exec(line);
    if (heading) {
      closePara();
      closeList();
      blocks.push({ type: 'heading', level: heading[1].length, spans: parseInline(heading[2]) });
      continue;
    }
    if (RULE.test(line)) {
      closePara();
      closeList();
      blocks.push({ type: 'rule' });
      continue;
    }
    const item = ITEM.exec(line);
    if (item) {
      closePara();
      const ordered = /\d/.test(item[1]);
      if (list && list.ordered !== ordered) closeList();
      if (!list) list = { ordered, items: [] };
      list.items.push(item[2]);
      continue;
    }
    if (list) {
      // A line under a list item belongs to it (indented or not).
      list.items[list.items.length - 1] += ` ${line.trim()}`;
      continue;
    }
    if (!para) para = [];
    para.push(line);
  }
  if (code) blocks.push({ type: 'code', text: code.join('\n') });
  closePara();
  closeList();
  return blocks;
}
