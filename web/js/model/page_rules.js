// Pages that come on the screen by themselves (display.json "pageRules", docs/profile-schema.md): while a
// value is above or below a limit, the page of that rule is shown. The firmware's side is
// lib/dashcore/src/dashcore/page_rules.h; which page is on the screen is decided there (and for the mock server in
// tools/page_switcher.mjs).

import { gaugeScale } from './gauge.js';
import { isKey } from './own_values.js';

export const MAX_PAGE_RULES = 8;
export const MAX_RULE_FOR_MS = 60000;
export const LEAST_ON_PAGE_MS = 3000;  // PageSwitcher::kLeastOnPageMs

export const pageRulesOf = (cfg) => (Array.isArray(cfg?.pageRules) ? cfg.pageRules : []);

// The rules as the firmware reads them (readPageRules in screen_config.cpp): what is not complete is left out.
export function normalizePageRules(list, pageCount) {
  const out = [];
  for (const r of Array.isArray(list) ? list : []) {
    if (out.length === MAX_PAGE_RULES) break;
    if (!r || typeof r !== 'object' || !isKey(r.key) || !['above', 'below', undefined].includes(r.when)) continue;
    if (typeof r.limit !== 'number' || !Number.isFinite(Math.fround(r.limit))) continue;
    if (!Number.isInteger(r.page) || r.page < 0 || r.page >= pageCount) continue;
    const forMs = Number.isFinite(r.forMs) ? Math.floor(Math.max(0, Math.min(MAX_RULE_FOR_MS, r.forMs))) : 0;
    out.push({ key: r.key, when: r.when || 'above', limit: r.limit, ...(forMs ? { forMs } : {}), page: r.page });
  }
  return out;
}

// Puts `rules` in the settings; none: the field goes, as the firmware writes it.
export function setPageRules(cfg, rules) {
  if (rules.length) cfg.pageRules = rules;
  else delete cfg.pageRules;
}

// Page `index` is gone: the rules that show it go too, and the others keep showing the page they showed.
export function rulesWithoutPage(cfg, index) {
  setPageRules(cfg, pageRulesOf(cfg).filter((r) => r.page !== index).map((r) => (r.page > index ? { ...r, page: r.page - 1 } : r)));
}

// Pages `a` and `b` changed places.
export function rulesWithPagesSwapped(cfg, a, b) {
  const to = new Map([[a, b], [b, a]]);
  setPageRules(cfg, pageRulesOf(cfg).map((r) => (to.has(r.page) ? { ...r, page: to.get(r.page) } : r)));
}

// The rules that show page `index`, by their number (from 1).
export const rulesOfPage = (cfg, index) => pageRulesOf(cfg).flatMap((r, i) => (r.page === index ? [i + 1] : []));

// How far back over its limit a value has to go before the rule is over, in its own unit
// (dash::pageRuleMargin).
export function ruleMargin(rule, { min, max }) {
  const room = rule.when === 'below' ? max - rule.limit : rule.limit - min;
  return Math.max(0, Math.min((max - min) / 40, room / 2));
}

// A rule in words: "RPM above 5000 rpm for 2 s: page 2". `shown(own)`: a limit as a person sees it.
export const ruleText = (r, label, shown) => `${label} ${r.when === 'below' ? 'below' : 'above'} ${shown(r.limit)}${r.forMs ? ` for ${r.forMs / 1000} s` : ''}: page ${r.page + 1}`;

// One rule more: a high RPM, or else the first value there is, with a page that is not the chosen one.
export function addPageRule(cfg, catalog) {
  const rules = pageRulesOf(cfg);
  if (rules.length >= MAX_PAGE_RULES || cfg.pages.length < 2) return false;
  const has = (key) => catalog?.values?.some((v) => v.key === key && v.available !== false);
  const key = has('rpm') ? 'rpm' : catalog?.values?.[0]?.key || cfg.values[0]?.key || 'rpm';
  const page = cfg.pages.findIndex((_, i) => i !== (cfg.activePage ?? 0) && !rules.some((r) => r.page === i));
  const other = (cfg.activePage ?? 0) === 0 ? 1 : 0;
  setPageRules(cfg, [...rules, { key, when: 'above', limit: defaultLimit(ruleScale(key, cfg, catalog), 'above'), page: page < 0 ? other : page }]);
  return true;
}

// A limit to begin with: at three quarters of the scale, or a quarter for "below".
export function defaultLimit({ min, max }, when) {
  return Number((min + (max - min) * (when === 'below' ? 0.25 : 0.75)).toPrecision(2)) + 0;
}

// The scale that the margin is of: the value's default one, in its own unit.
export const ruleScale = (key, cfg, catalog) => gaugeScale(key, { values: [], differences: cfg.differences }, catalog);
