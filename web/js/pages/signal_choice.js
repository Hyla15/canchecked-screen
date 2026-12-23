// The question that the automatic mapping leaves to the user (autoMap, `doubts`): which signal is it, and in
// which unit. Shown with the result of a new DBC (profiles.js) and in the channels of Advanced.

import { idText } from '../dbc/can_id.js';
import { valueIn } from '../profile/automap.js';
import { channelById } from '../profile/channels.js';
import { overrideOf, sameRef } from '../profile/mapping.js';
import { fmtValue, h } from '../ui.js';

/** What a person sees of a channel: "Coolant temperature (CLT)". */
export function channelTitle(ch) {
  return `${ch.name[0].toUpperCase()}${ch.name.slice(1)} (${ch.label})`;
}

/**
 * Everything to choose from for one doubt. `mapping`: that of now, for what is chosen already (null: nothing);
 * onpick(candidate, unit) with null for "None of these"; unit is null when it is not in doubt.
 */
export function signalChoice(doubt, mapping, onpick, { disabled = false } = {}) {
  const channel = channelById(doubt.channel);
  const now = mapping?.channels[doubt.channel];
  const button = (on, text, value, pick) => h('button', {
    class: on ? 'primary' : '', 'aria-pressed': String(on), disabled, onclick: pick,
  }, text, value === null ? null : h('span', { class: 'small' }, ` · now ${fmtValue(value, channel.decimals)}${channel.unit ? ` ${channel.unit}` : ''}`));

  const candidate = (c) => {
    const chosen = !!now && sameRef(now, c);
    const unitNow = chosen ? overrideOf(mapping, c)?.set.unit ?? c.unit : '';
    return h('div', { class: 'candidate', role: 'group', 'aria-label': `${c.signal} in ${c.msgName}` },
      h('div', null, h('b', null, c.signal), h('span', { class: 'small muted' }, ` in message ${c.msgName}, ${idText(c.msg, c.ext)}`)),
      c.why ? h('p', { class: 'small muted' }, c.why) : null,
      h('div', { class: 'row' }, c.units
        ? c.units.map((u) => button(chosen && unitNow === u, `Use it in ${u}`, valueIn(channel, c, u), () => onpick(c, u)))
        : button(chosen, 'Use this signal', valueIn(channel, c), () => onpick(c, null))));
  };
  return h('div', { class: 'choices' },
    h('p', null, doubt.why),
    doubt.candidates.map(candidate),
    doubt.more ? h('p', { class: 'small muted' }, `There are ${doubt.more} more. All signals are in the list under Advanced.`) : null,
    h('div', { class: 'row' }, button(now === null, `None: do not show ${channel.label}`, null, () => onpick(null, null))));
}
