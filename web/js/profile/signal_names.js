// What the name of a signal says: which channel it can be, and how sure that is. A name is cut into words
// ("ECU1_EngRPM_x": ecu, 1, eng, rpm, x). Somewhere in it has to be a name of the channel (channels.js), and
// the words around that decide: they say nothing (ecu, sensor, kpa), they number it (1, or 2), they make it
// something else (limit, target, fan: then it is not the channel), or nobody knows (then the user is asked).

import { CHANNELS, normalizeName } from './channels.js';
import { unitConversion } from './units.js';

const words = (text) => new Set(text.trim().split(/\s+/));

const SAY_NOTHING = words(`engine eng motor moteur motore ecu ecm pcm dme ems emu sensor sensors sens sonde probe value val wert
  valeur valor valore waarde signal sig measured meas actual act current cur curr ist live can data bank cyl cylinder x
  the of de du des d l la le del della di do da van het der filtered filt smoothed`);
const FIRST = words('1 01 a first primary pri main');
const NOT_FIRST = words('b second secondary sec backup');

// Never the value itself: a limit, a target, a state, something worked out from it, or another part of the car.
const SOMETHING_ELSE = words(`limit limiter lim hardlimit softlimit cut max maximum min minimum peak hist threshold
  target tgt targ setpoint set desired demand demanded requested request req command cmd commanded goal idle
  warning warn alarm alert fault failure fail error err dtc status stat state switch sw light lamp led level lvl valid validity
  invalid flag active enable enabled disable disabled on off ok
  trim correction corr compensation comp offset gain delta diff difference differential derivative rate dot ratio duty pwm output
  count counter cnt time timer delay adc volt voltage mv resistance ohm
  fan pump turbo turbine compressor shaft driveshaft wheel tyre tire gearbox transmission trans tcu tcm clutch brake steering
  ambient outside outdoor cabin interior room exhaust fuel knock launch traction control ctrl cruise shift selector lever pedal inj
  injector injection valve cam vvt crankcase case tank washer ac aircon hybrid hv
  soll sollwert ziel grenz grenze grenzwert begrenzer warnung fehler lufter luefter getriebe kupplung bremse rad aussen umgebung
  kraftstoff turbolader consigne cible seuil limite defaut alerte alarme ventilateur boite embrayage frein roue ambiante exterieur
  exterieure objetivo consigna fallo alarma ventilador caja embrague freno rueda ambiente exterior obiettivo soglia guasto allarme
  ventola cambio frizione ruota esterna doel grens waarschuwing fout storing ventilator versnellingsbak koppeling rem wiel buiten`);
// The same, but natural in the name or the message of these channels.
const BELONGS = {
  batt: words('voltage volt'),
  lambda: words('exhaust'),
  afr: words('exhaust'),
  gear: words('gearbox transmission trans tcu tcm clutch getriebe boite caja cambio versnellingsbak'),
  speed: words('wheel brake steering transmission trans gearbox'),
  map: words('turbo turbolader compressor'),
  egt1: words('turbo turbolader'),
  afr_target: words('target setpoint desired demand cible consigne objetivo obiettivo doel soll'),
  lambda_target: words('target setpoint desired demand cible consigne objetivo obiettivo doel soll'),
};
// What a value is, said once more: "CLT_Temp", "Gear_Number".
const KIND = {
  temperature: words('temp temperature tmp temperatur temperatura temperatuur t deg'),
  pressure: words('press pressure pres druck pression presion pressione druk p'),
  percent: words('pos position angle opening'),
  speed: words('speed spd'),
  vehicleSpeed: words('speed spd'),
  angle: words('angle ang adv advance'),
  count: words('pos posn position number num no nr'),
};
// Words of the name of a message that make what is in it doubtful: "RPM" in "Limits", or in "Cooling_Fan".
const DOUBTFUL_MESSAGE = words(`limit lim max min peak hist threshold target tgt setpoint desired demand requested request req
  command cmd commanded warning alarm alert fault error calibration calib config configuration setting setup
  fan pump turbo gearbox transmission trans tcu tcm clutch brake steering wheel tyre tire
  hv bms hybrid inverter dcdc charger traction climate hvac aircon cabin ambient weather
  soll sollwert ziel grenzwert grenzwerte warnung fehler lufter luefter getriebe kupplung bremse turbolader
  consigne limite seuil defaut alarme ventilateur boite objetivo fallo alarma ventilador caja obiettivo soglia allarme ventola cambio
  grens grenswaarden waarschuwing ventilator versnellingsbak`);

const singular = (w) => (w.length > 3 && w.endsWith('s') ? w.slice(0, -1) : w);
const has = (set, w) => set.has(w) || set.has(singular(w));
const belongs = (channel, w) => !!(BELONGS[channel.id] && has(BELONGS[channel.id], w)) || !!KIND[channel.quantity]?.has(w);

/** The words of a name, lower case and without accents: "ECU1_EngRPM_x" -> ecu, 1, eng, rpm, x. */
export function nameWords(name) {
  return String(name || '').slice(0, 200).normalize('NFKD').replace(/\p{M}+/gu, '')
    .replace(/(k|h|M|m)(Pa|Bar)(?![a-z])/g, (u) => u.toLowerCase())
    .replace(/([\p{Ll}\d])(\p{Lu})/gu, '$1 $2').replace(/(\p{Lu})(\p{Lu}\p{Ll})/gu, '$1 $2')
    .replace(/(\p{L})(\d)/gu, '$1 $2').replace(/(\d)(\p{L})/gu, '$1 $2')
    .split(/[^\p{L}\d]+/u).filter(Boolean).slice(0, 16).map(normalizeName);
}

const ALIASES = new Map();  // normalized name -> [{ channel, kind, why }]
for (const channel of CHANNELS) {
  const add = (alias, kind, why = '') => ALIASES.set(alias, [...(ALIASES.get(alias) || []), { channel, kind, why }]);
  for (const a of channel.aliases) add(a, 'sure');
  for (const a of channel.weak || []) add(a, 'weak');
  for (const [a, why] of Object.entries(channel.ask || {})) add(a, 'ask', why);
}

// Where a name of a channel is in `list`: per channel the longest, and none that is only a part of the name of
// another channel ("lambda" in "lambda target").
function findAliases(list) {
  const found = new Map();
  for (let from = 0; from < list.length; from++) {
    let joined = '';
    for (let to = from + 1; to <= list.length; to++) {
      joined += list[to - 1];
      for (const a of ALIASES.get(joined) || []) {
        const before = found.get(a.channel);
        if (!before || to - from > before.to - before.from) found.set(a.channel, { ...a, from, to, alias: joined });
      }
    }
  }
  const all = [...found.values()];
  return all.filter((a) => !all.some((b) => b !== a && b.from <= a.from && b.to >= a.to && b.to - b.from > a.to - a.from));
}

/**
 * The channels that a signal called `name` can be: a list of { channel, tier, unit, doubt }.
 *   tier: 0 its own name, 1 the first of more ("EGT1"), 2 a name that says less ("Speed")
 *   unit: a unit in the name ("CLT_F"), or ''
 *   doubt: why the name alone is not enough, as a sentence without its full stop, or ''
 * `common`: the words that all signals of the file have (commonWords); `message`: those of the name of its message.
 * Both say nothing in the name of a signal, but a number only when all have it: "EGT_2" in "Bank_2" is the second.
 */
export function readName(name, common = new Set(), message = common) {
  const list = nameWords(name);
  const aliases = findAliases(list);
  const out = [];
  for (const a of aliases) {
    const { channel } = a;
    // Another value in the same name: "TPS_MAP" is about neither.
    if (aliases.some((b) => b !== a && b.kind === 'sure' && (b.from >= a.to || b.to <= a.from))) continue;
    const isUnit = (text) => {
      const c = unitConversion(text, channel.quantity);
      return c.ok && (c.note === '' || c.note === 'converted');
    };
    let unit = '';
    let first = a.alias.endsWith('1') && channel.id !== 'egt1';
    let second = false;
    let other = false;
    const unknown = [];
    for (const part of [list.slice(0, a.from), list.slice(a.to)]) {
      const text = part.join('');
      if (text && part.length > 1 && isUnit(text)) { unit = text; continue; }  // "km_h", "deg_C"
      for (const w of part) {
        if (w === 'current' && channel.id === 'batt') other = true;  // amperes; elsewhere it is "now"
        else if (FIRST.has(w)) first = true;
        else if (isUnit(w)) unit = w;
        else if (has(SAY_NOTHING, w) || (w === 'abs' && channel.id === 'map')) continue;
        else if (NOT_FIRST.has(w) || (/^\d+$/.test(w) && Number(w) < 17)) second = second || !common.has(w);
        else if (has(SOMETHING_ELSE, w) && !belongs(channel, w)) other = true;
        else if (!common.has(w) && !message.has(w) && !belongs(channel, w) && !ALIASES.get(w)?.some((x) => x.channel === channel)) unknown.push(w);
      }
    }
    // A general word among others that nobody knows ("Display_Speed") is no reason to ask.
    if (other || (a.kind !== 'sure' && unknown.length)) continue;
    let doubt = a.why;
    if (second) doubt = `By its name it is not the first ${channel.label} of the engine`;
    else if (unknown.length) doubt = `Its name says more than ${channel.label}: "${unknown.join(' ')}"`;
    out.push({ channel, tier: a.kind === 'sure' ? (first ? 1 : 0) : 2, unit, doubt });
  }
  return out;
}

/** The words that all names start with ("MX5_RPM", "MX5_CLT", ...): they tell nothing apart. */
export function commonWords(names) {
  if (names.length < 3) return new Set();
  let common = null;
  for (const n of names) {
    const list = nameWords(n);
    if (!common) common = list;
    let same = 0;
    while (same < common.length && same < list.length && common[same] === list[same]) same++;
    common = common.slice(0, same);
    if (!same) break;
  }
  return new Set(common);
}

/** Whether the name of a message makes a value of `channel` in it doubtful: "Limits", "Cooling_Fan". */
export function doubtfulMessage(channel, messageName) {
  return nameWords(messageName).some((w) => has(DOUBTFUL_MESSAGE, w) && !belongs(channel, w));
}
