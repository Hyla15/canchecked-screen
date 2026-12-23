// Which rule has its page on the screen: the mock server's copy of dash::PageSwitcher
// (lib/dashcore/src/dashcore/page_rules.h, where the rules are explained). tools/page_rules_trace.mjs writes what it
// does to test/fixtures/page_rules.json, and the firmware's test follows that.

import { LEAST_ON_PAGE_MS } from '../web/js/model/page_rules.js';

const sameWhen = (a, b) => a.key === b.key && a.when === b.when && a.limit === b.limit && (a.forMs || 0) === (b.forMs || 0);

export class PageSwitcher {
  constructor() {
    this.rules = [];
    this.showing = -1;
    this.shownMs = null;  // null: the page may change at once
  }

  configure(rules, margins, now) {
    const before = this.rules;
    const was = before[this.showing];
    const taken = new Set();
    this.rules = rules.map((rule, i) => {
      const old = before.find((s) => !taken.has(s) && sameWhen(s.rule, rule));
      if (old) taken.add(old);
      const state = old || { over: false, on: false, blocked: false, since: 0 };
      return Object.assign(state, { rule, margin: margins[i] ?? 0 });
    });
    const showing = was ? this.rules.indexOf(was) : -1;
    if (was && showing < 0) this.show(-1, now);
    this.showing = showing;
  }

  chosen(now) {
    for (const s of this.rules) s.blocked ||= s.over;
    this.show(-1, now);
  }

  show(rule, now) {
    this.showing = rule;
    this.shownMs = now;
  }

  // `readings`: the value of each rule, null without one. Returns the rule that has its page on the screen, or -1.
  update(readings, now) {
    this.rules.forEach((s, i) => {
      const v = readings[i];
      if (!Number.isFinite(v)) {
        s.over = s.on = false;
        return;
      }
      const room = s.over ? s.margin : 0;
      if (!(s.rule.when === 'below' ? v <= s.rule.limit + room : v >= s.rule.limit - room)) {
        s.over = s.on = s.blocked = false;
        return;
      }
      if (!s.over) s.since = now;
      s.over = true;
      s.on ||= now - s.since >= (s.rule.forMs || 0);
    });
    const want = this.rules.findIndex((s) => s.on && !s.blocked);
    if (this.shownMs !== null && now - this.shownMs >= LEAST_ON_PAGE_MS) this.shownMs = null;
    if (want === this.showing) return want;
    if (want >= 0 && this.showing >= 0 && this.rules[want].rule.page === this.rules[this.showing].rule.page) this.showing = want;
    else if (this.shownMs === null) this.show(want, now);
    return this.showing;
  }
}
