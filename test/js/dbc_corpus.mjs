// DBC files of which the right mapping is known, written for this test, and a measurement of what the
// automatic mapping makes of them: per channel how often it is right, wrong, not found, or left to the user.
//
//   node test/js/dbc_corpus.mjs                 the table
//   node test/js/dbc_corpus.mjs --all           and what became of every channel of every file
//   node test/js/dbc_corpus.mjs a.dbc b.dbc     what the mapping makes of DBC files of your own
//
// automap_corpus.test.mjs keeps the numbers where they are.

import { readFileSync } from 'node:fs';
import { basename, join } from 'node:path';

import { CHANNEL_IDS } from '../../web/js/profile/channels.js';
import { newProfileFiles } from '../../web/js/profile/files.js';
import { findSignal } from '../../web/js/profile/mapping.js';
import { isMain, root } from '../../tools/cli.mjs';

// ---- writing a DBC --------------------------------------------------------------------------------

/** A signal line: S('CLT', 0, 8, 'degC', { f: 1, o: -40 }). `more`: f(actor), o(ffset), signed, be
 * (big-endian), range ("[0|0]": not given), mux ("M", "m1"). */
export function S(name, start, len, unit = '', { f = 1, o = 0, signed = false, be = false, range = '[0|0]', mux = '' } = {}) {
  return ` SG_ ${name}${mux ? ` ${mux}` : ''} : ${start}|${len}@${be ? 0 : 1}${signed ? '-' : '+'} (${f},${o}) ${range} "${unit}" Vector__XXX`;
}

/** A message with its signal lines. An extended ID is given as in a DBC, with bit 31 (ext()). */
export const M = (id, name, signals, dlc = 8) => [`BO_ ${id} ${name}: ${dlc} ECU`, ...signals, ''].join('\n');
export const ext = (id) => id + 0x80000000;
const dbc = (...parts) => ['VERSION ""', '', 'NS_ :', '\tCM_', '\tVAL_', '', 'BS_:', '', 'BU_: ECU', '', ...parts, ''].join('\n');

const tempC = { f: 0.1, signed: true };
const kPa = { f: 0.1 };
const frame = (id, bytes, more = {}) => ({ id, ext: false, dlc: bytes.length, bytes: Uint8Array.from(bytes), n: 10, ...more });
const u16 = (...values) => values.flatMap((v) => [v & 0xff, (v >> 8) & 0xff]);
const latin1 = (text) => Uint8Array.from(text, (c) => c.charCodeAt(0));
const fixture = (name) => new Uint8Array(readFileSync(join(root, 'test/fixtures', name)));

const engine = (n, extra = []) => dbc(M(0x100, 'Engine', [
  S(n.rpm, 0, 16, 'rpm'), S(n.clt, 16, 16, '°C', tempC), S(n.iat, 32, 16, '°C', tempC), S(n.map, 48, 16, 'kPa', kPa),
]), M(0x101, 'Engine_2', [
  S(n.tps, 0, 16, '%', kPa), S(n.oil_press, 16, 16, 'kPa', kPa), S(n.oil_temp, 32, 16, '°C', tempC), S(n.fuel_press, 48, 16, 'kPa', kPa),
]), M(0x102, 'Engine_3', [
  S(n.batt, 0, 16, 'V', { f: 0.01 }), S(n.speed, 16, 16, 'km/h', kPa), S(n.gear, 32, 8), S(n.ign_adv, 40, 16, '°', tempC),
]), ...extra);

const GERMAN = {
  rpm: 'Motordrehzahl', clt: 'Kuehlmitteltemperatur', iat: 'Ansauglufttemperatur', map: 'Saugrohrdruck', tps: 'Drosselklappe',
  oil_press: 'Oeldruck', oil_temp: 'Oeltemperatur', fuel_press: 'Kraftstoffdruck', batt: 'Batteriespannung',
  speed: 'Fahrzeuggeschwindigkeit', gear: 'Gang', ign_adv: 'Zuendwinkel',
};
const FRENCH = {
  rpm: 'Regime_Moteur', clt: 'Temp_Eau', iat: 'Temp_Air_Admission', map: 'Pression_Admission', tps: 'Position_Papillon',
  oil_press: 'Pression_Huile', oil_temp: 'Temp_Huile', fuel_press: 'Pression_Carburant', batt: 'Tension_Batterie',
  speed: 'Vitesse_Vehicule', gear: 'Rapport_Engage', ign_adv: 'Avance_Allumage',
};
const SPANISH = {
  rpm: 'RPM_Motor', clt: 'Temp_Refrigerante', iat: 'Temp_Aire_Admision', map: 'Presion_Admision', tps: 'Posicion_Mariposa',
  oil_press: 'Presion_Aceite', oil_temp: 'Temp_Aceite', fuel_press: 'Presion_Combustible', batt: 'Voltaje_Bateria',
  speed: 'Velocidad_Vehiculo', gear: 'Marcha', ign_adv: 'Avance_Encendido',
};
const SNAKE = {
  rpm: 'engine_speed', clt: 'coolant_temp', iat: 'intake_air_temp', map: 'manifold_pressure', tps: 'throttle_position',
  oil_press: 'oil_pressure', oil_temp: 'oil_temperature', fuel_press: 'fuel_pressure', batt: 'battery_voltage',
  speed: 'vehicle_speed', gear: 'current_gear', ign_adv: 'ignition_advance',
};
const CAMEL = {
  rpm: 'EngineSpeed', clt: 'EngineCoolantTemp', iat: 'IntakeAirTemp', map: 'ManifoldAbsolutePressure', tps: 'ThrottlePos',
  oil_press: 'EngineOilPressure', oil_temp: 'EngineOilTemp', fuel_press: 'FuelRailPressure', batt: 'BatteryVoltage',
  speed: 'VehicleSpeed', gear: 'GearPosition', ign_adv: 'IgnitionTiming',
};
const with_ = (names, change) => Object.fromEntries(Object.entries(names).map(([ch, n]) => [ch, change(n)]));
const twoSpeeds = dbc(M(0x100, 'Dash_1', [S('Vehicle_Speed', 0, 16, 'km/h', kPa), S('RPM', 16, 16, 'rpm')]),
  M(0x200, 'Dash_2', [S('Vehicle_Speed', 0, 16, 'km/h', kPa)]));
const good = [S('RPM', 0, 16, 'rpm'), S('CLT', 16, 16, '°C', tempC)];

// ---- the files ------------------------------------------------------------------------------------
// is:     the channels with one right answer: "signal", or "id:signal" when the name is there twice
// unsure: the channels of which the file does not tell: the signals a person has to choose from
// Every other channel has to stay without a signal. def: fields of a mapped signal to check as well.

const committed = {
  'ME1_4.dbc': {
    rpm: 'RPM', tps: 'TPS', map: 'MAP', clt: 'CLT', iat: 'IAT', afr: 'AFRCurr_1', afr_target: 'AFR_Target', batt: 'VBAT',
    ign_adv: 'IgnAdvAngle', oil_press: 'Oil_P', oil_temp: 'Oil_T', fuel_press: 'Fuel_Press', egt1: 'EGT_1', gear: 'Gear_Pos',
    speed: '773:Vehicle_Speed', protection_flags: 'EPS_Ev_Msk',
  },
  'ECUMaster_EMU_Black_CAN_stream.dbc': {
    rpm: 'RPM', tps: 'TPS', map: 'MAP', clt: 'CLT', iat: 'IAT', lambda: 'LAMBDA', lambda_target: 'LAMBDA_TARGET',
    batt: 'BATTERY_VOLTAGE', ign_adv: 'IGNITION_ANGLE', oil_press: 'OIL_PRESSURE', oil_temp: 'OIL_TEMPERATURE',
    fuel_press: 'FUEL_PRESSURE', egt1: 'EGT1', gear: 'GEAR', speed: 'VSPD',
  },
  'Haltech_Broadcast_V2.dbc': {
    rpm: 'RPM', tps: 'Throttle_Position', map: 'Manifold_Pressure', clt: 'Coolant_Temperature', iat: 'Air_Temperature',
    lambda: 'Wideband_Overall', lambda_target: 'Target_Lambda', batt: 'Battery_Voltage', ign_adv: 'Ignition_Angle',
    oil_press: 'Oil_Pressure', oil_temp: 'Oil_Temperature', fuel_press: 'Fuel_Pressure', egt1: 'EGT_1', gear: '1136:Gear',
    speed: 'Vehicle_Speed',
  },
};

export const CORPUS = [
  ...Object.entries(committed).map(([file, is]) => ({ name: file, bytes: fixture(file), is })),

  // -- names
  { name: 'snake_case', text: engine(SNAKE), is: SNAKE },
  { name: 'CamelCase', text: engine(CAMEL), is: CAMEL },
  { name: 'German', text: engine(GERMAN), is: GERMAN },
  { name: 'French', text: engine(FRENCH), is: FRENCH },
  { name: 'Spanish', text: engine(SPANISH), is: SPANISH },
  { name: 'every name starts with ECU1_', text: engine(with_(SNAKE, (n) => `ECU1_${n}`)), is: with_(SNAKE, (n) => `ECU1_${n}`) },
  {
    name: 'words around the name',
    text: dbc(M(0x100, 'Data', [S('ECU1_EngRPM_x', 0, 16, 'rpm'), S('Sensor_CoolantTemp_Value', 16, 16, '°C', tempC), S('MAP_Sensor_kPa', 32, 16, 'kPa', kPa)])),
    is: { rpm: 'ECU1_EngRPM_x', clt: 'Sensor_CoolantTemp_Value', map: 'MAP_Sensor_kPa' },
  },
  {
    name: 'letters that are not English (UTF-8)',
    text: dbc(M(0x100, 'Motor', [S('Motordrehzahl', 0, 16, 'U/min'), S('Kühlmitteltemperatur', 16, 16, '°C', tempC), S('Öldruck', 32, 16, 'bar', { f: 0.01 })])),
    is: { rpm: 'Motordrehzahl', clt: 'Kühlmitteltemperatur', oil_press: 'Öldruck' },
  },
  {
    name: 'the same in Latin-1, with a comment',
    bytes: latin1(dbc(M(0x100, 'Motor', [S('Motordrehzahl', 0, 16, 'U/min'), S('Kühlmitteltemperatur', 16, 16, '°C', tempC)]), 'CM_ SG_ 256 Motordrehzahl "für die \\"Anzeige\\"";')),
    is: { rpm: 'Motordrehzahl', clt: 'Kühlmitteltemperatur' },
  },

  // -- units
  {
    name: 'no units at all',
    text: dbc(M(0x100, 'Engine', [S('RPM', 0, 16), S('CLT', 16, 16, '', tempC), S('MAP', 32, 16, '', kPa), S('Vehicle_Speed', 48, 16, '', kPa)])),
    is: { rpm: 'RPM' }, unsure: { clt: ['CLT'], map: ['MAP'], speed: ['Vehicle_Speed'] },
  },
  {
    name: 'one unit missing, the other temperatures are in °C',
    text: dbc(M(0x100, 'Engine', [S('CLT', 0, 16, '', tempC), S('IAT', 16, 16, '°C', tempC), S('Oil_Temp', 32, 16, '°C', tempC)])),
    is: { clt: 'CLT', iat: 'IAT', oil_temp: 'Oil_Temp' },
  },
  {
    name: 'one unit missing, the other temperatures are in °F',
    text: dbc(M(0x100, 'Engine', [S('CLT', 0, 16, '', tempC), S('IAT', 16, 16, '°F', tempC), S('Oil_Temp', 32, 16, '°F', tempC)])),
    is: { iat: 'IAT', oil_temp: 'Oil_Temp' }, unsure: { clt: ['CLT'] },
  },
  {
    name: 'units as people write them',
    text: dbc(M(0x100, 'Engine', [S('RPM', 0, 16, 'tr/min'), S('CLT', 16, 16, 'Deg. C', tempC), S('IAT', 32, 16, 'Grad C', tempC), S('MAP', 48, 16, 'kPa abs', kPa)]),
      M(0x101, 'Engine_2', [S('Vehicle_Speed', 0, 16, 'mi/h', kPa), S('Battery_Voltage', 16, 16, 'Vdc', { f: 0.01 }), S('Ignition_Angle', 32, 16, '°KW', tempC)])),
    is: { rpm: 'RPM', clt: 'CLT', iat: 'IAT', map: 'MAP', speed: 'Vehicle_Speed', batt: 'Battery_Voltage', ign_adv: 'Ignition_Angle' },
  },
  {
    name: 'American units',
    text: dbc(M(0x100, 'Engine', [S('CLT', 0, 16, 'degF', tempC), S('Oil_Pressure', 16, 16, 'psi', kPa), S('Vehicle_Speed', 32, 16, 'mph', kPa)])),
    is: { clt: 'CLT', oil_press: 'Oil_Pressure', speed: 'Vehicle_Speed' },
  },
  {
    name: 'units nobody knows, or that say too little',
    text: dbc(M(0x100, 'Engine', [S('RPM', 0, 16, 'x10 rpm'), S('CLT', 16, 16, '0.1 C'), S('IAT', 32, 16, 'deg', tempC), S('MAP', 48, 16, 'counts')])),
    unsure: { rpm: ['RPM'], clt: ['CLT'], iat: ['IAT'], map: ['MAP'] },
  },
  {
    name: 'gauge and absolute pressures the wrong way round',
    text: dbc(M(0x100, 'Engine', [S('MAP', 0, 16, 'psig', tempC), S('Oil_Pressure', 16, 16, 'bara', { f: 0.01 })])),
    unsure: { map: ['MAP'], oil_press: ['Oil_Pressure'] },
  },
  {
    name: 'an air-fuel ratio called lambda',
    text: dbc(M(0x100, 'Engine', [S('Lambda', 0, 8, '', { f: 0.1, range: '[0|25.5]' })])),
    unsure: { lambda: ['Lambda'] },
  },

  // -- byte order, identifiers, multiplexing
  {
    name: 'Intel and Motorola in one file',
    text: dbc(M(0x100, 'Engine', [S('RPM', 7, 16, 'rpm', { be: true }), S('CLT', 23, 16, '°C', { ...tempC, be: true })]), M(0x101, 'More', [S('MAP', 0, 16, 'kPa', kPa)])),
    is: { rpm: 'RPM', clt: 'CLT', map: 'MAP' },
  },
  {
    name: '29-bit identifiers',
    text: dbc(M(ext(0x0cf00400), 'EEC1', [S('EngineSpeed', 24, 16, 'rpm', { f: 0.125 })]), M(ext(0x18feee00), 'ET1', [S('EngineCoolantTemperature', 0, 8, 'deg C', { o: -40 }), S('FuelTemperature1', 8, 8, 'deg C', { o: -40 })])),
    is: { rpm: '217056256:EngineSpeed', clt: 'EngineCoolantTemperature' }, isExt: true,
  },
  {
    name: '29-bit identifiers without the mark for it',
    text: dbc(M(0x0cf00400, 'EEC1', [S('EngineSpeed', 24, 16, 'rpm', { f: 0.125 })])),
    is: { rpm: '217056256:EngineSpeed' }, isExt: true,
  },
  {
    name: 'multiplexed',
    text: dbc(M(0x100, 'Pages', [S('Page', 0, 8, '', { mux: 'M' }), S('RPM', 8, 16, 'rpm', { mux: 'm0' }), S('CLT', 8, 16, '°C', { ...tempC, mux: 'm1' }), S('IAT', 24, 16, '°C', { ...tempC, mux: 'm1' })])),
    is: { rpm: 'RPM', clt: 'CLT', iat: 'IAT' }, def: { clt: { mux: { switch: 'Page', value: 1 } } },
  },
  {
    name: 'extended multiplexing, the inner switch first',
    text: dbc(M(0x100, 'Pages', [S('Inner', 8, 8, '', { mux: 'm0M' }), S('Page', 0, 8, '', { mux: 'M' }), S('CLT', 16, 16, '°C', { ...tempC, mux: 'm1' }), S('Oil_Temp', 16, 16, '°C', { ...tempC, mux: 'm3' })]),
      'SG_MUL_VAL_ 256 Inner Page 0-0;', 'SG_MUL_VAL_ 256 CLT Page 1-1;', 'SG_MUL_VAL_ 256 Oil_Temp Inner 3-3;'),
    is: { clt: 'CLT' }, def: { clt: { mux: { switch: 'Page', value: 1 } } },
  },
  {
    name: 'multiplexed, but the switch is missing',
    text: dbc(M(0x100, 'Pages', [S('RPM', 8, 16, 'rpm', { mux: 'm0' }), S('CLT', 24, 16, '°C', { ...tempC, mux: 'm1' })])),
    unsure: { rpm: ['RPM'], clt: ['CLT'] },
  },

  // -- how the file is written
  { name: 'BOM, CRLF and tabs', text: `\uFEFF${engine(SNAKE).replaceAll('\n', '\r\n').replaceAll(' SG_ ', '\tSG_\t')}`, is: SNAKE },
  { name: 'line ends of an old Mac (CR)', text: engine(SNAKE).replaceAll('\n', '\r'), is: SNAKE },
  { name: 'saved as UTF-16', bytes: new Uint8Array(Buffer.from(`\uFEFF${engine(SNAKE)}`, 'utf16le')), is: SNAKE },
  { name: 'every line indented', text: engine(SNAKE).replaceAll('\n', '\n  '), is: SNAKE },
  {
    name: 'quotes and escaped quotes in comments',
    text: dbc(M(0x100, 'Engine', good), 'CM_ SG_ 256 RPM "the \\"real\\" speed\nBO_ in a comment; is text";', 'CM_ SG_ 256 CLT "C:\\\\cars";'),
    is: { rpm: 'RPM', clt: 'CLT' },
  },
  {
    name: 'a quote too many in a comment, before what says that a value is a float',
    text: dbc(M(0x100, 'Engine', [S('RPM', 0, 32, 'rpm', { signed: true }), S('CLT', 32, 16, '°C', tempC)]), 'CM_ SG_ 256 CLT "in a 5" pipe";', 'SIG_VALTYPE_ 256 RPM : 1;'),
    is: { rpm: 'RPM', clt: 'CLT' }, def: { rpm: { type: 'float32' } },
  },

  // -- what only looks like it
  {
    name: 'temperatures and angles of other things',
    text: dbc(M(0x100, 'Temps', [S('Fuel_Temp', 0, 16, '°C', tempC), S('Intake_Valve_Angle', 16, 16, 'deg', tempC), S('Ambient_Temp', 32, 16, '°C', tempC), S('Transmission_Oil_Temp', 48, 16, '°C', tempC)]),
      M(0x101, 'Temps_2', [S('Coolant_Pressure', 0, 16, 'kPa', kPa), S('ECU_Temp', 16, 16, '°C', tempC), S('Coolant_Level', 32, 8, '%'), S('Richesse', 40, 16, '', { f: 0.001 })])),
  },
  {
    name: 'limits, targets, warnings, requests and wheels',
    text: dbc(M(0x100, 'Status', [S('RPM_Limit', 0, 16, 'rpm'), S('Target_Boost', 16, 16, 'kPa', kPa), S('Oil_Press_Warning', 32, 8), S('Gear_Requested', 40, 8), S('MAP_Target', 48, 16, 'kPa', kPa)]),
      M(0x101, 'Wheels', ['FL', 'FR', 'RL', 'RR'].map((w, i) => S(`Wheel_Speed_${w}`, i * 16, 16, 'km/h', kPa))),
      M(0x102, 'Rest', [S('Fan_RPM', 0, 16, 'rpm'), S('Turbo_Speed', 16, 16, 'rpm', { f: 10 }), S('Clt_Fault', 32, 8), S('Max_Coolant_Temp', 40, 16, '°C', tempC)])),
  },
  {
    name: 'the engine speed of a fan, the oil of a gearbox, the battery of a hybrid',
    text: dbc(M(0x100, 'Cooling_Fan', [S('RPM', 0, 16, 'rpm')]), M(0x101, 'Gearbox', [S('Oil_Temp', 0, 16, '°C', tempC), S('Oil_Pressure', 16, 16, 'kPa', kPa)]), M(0x102, 'HV_BMS', [S('Battery_Voltage', 0, 16, 'V', { f: 0.1 })])),
    unsure: { rpm: ['RPM'], oil_temp: ['Oil_Temp'], oil_press: ['Oil_Pressure'], batt: ['Battery_Voltage'] },
  },
  {
    name: 'limits and targets that only the message names',
    text: dbc(M(0x100, 'Limits', [S('RPM', 0, 16, 'rpm'), S('CLT', 16, 16, '°C', tempC)]), M(0x101, 'Boost_Targets', [S('MAP', 0, 16, 'kPa', kPa)]), M(0x102, 'Throttle_Cmd', [S('Throttle', 0, 16, '%', kPa)])),
    unsure: { rpm: ['RPM'], clt: ['CLT'], map: ['MAP'], tps: ['Throttle'] },
  },
  {
    name: 'switches with the name of a value',
    text: dbc(M(0x100, 'Switches', [S('IGN', 0, 2), S('MAP', 2, 4), S('Gear', 6, 2), S('Coolant', 8, 2), S('Throttle', 10, 2), S('Speed', 12, 3)])),
  },
  { name: 'the timing of the injection', text: dbc(M(0x100, 'Injection', [S('Timing', 0, 16, 'deg', tempC)])), unsure: { ign_adv: ['Timing'] } },
  {
    name: 'only the second bank',
    text: dbc(M(0x100, 'Bank_2', [S('Lambda_Bank2', 0, 16, 'lambda', { f: 0.001 }), S('EGT2', 16, 16, '°C'), S('Coolant_Temp_2', 32, 16, '°C', tempC)])),
    unsure: { lambda: ['Lambda_Bank2'], egt1: ['EGT2'], clt: ['Coolant_Temp_2'] },
  },

  // -- more than one
  {
    name: 'two coolant sensors',
    text: dbc(M(0x100, 'Engine', [S('Coolant_Temp', 0, 16, '°C', tempC)]), M(0x200, 'Cooler', [S('Water_Temp', 0, 16, '°C', tempC)])),
    unsure: { clt: ['Coolant_Temp', 'Water_Temp'] },
  },
  {
    name: 'two lambdas',
    text: dbc(M(0x100, 'Left', [S('Lambda', 0, 16, 'lambda', { f: 0.001 })]), M(0x101, 'Right', [S('Lambda', 0, 16, 'lambda', { f: 0.001 })])),
    unsure: { lambda: ['256:Lambda', '257:Lambda'] },
  },
  { name: 'vehicle speed in two messages', text: twoSpeeds, is: { rpm: 'RPM' }, unsure: { speed: ['256:Vehicle_Speed', '512:Vehicle_Speed'] } },
  {
    name: 'the same, one of them on the bus', text: twoSpeeds, frames: [frame(0x200, u16(823, 0, 0, 0))],
    is: { speed: '512:Vehicle_Speed' },
  },
  {
    name: 'the same, one of them impossible', text: twoSpeeds, frames: [frame(0x100, u16(65535, 3000, 0, 0)), frame(0x200, u16(823, 0, 0, 0))],
    is: { rpm: 'RPM', speed: '512:Vehicle_Speed' },
  },
  {
    name: 'the same, both possible', text: twoSpeeds, frames: [frame(0x100, u16(600, 3000, 0, 0)), frame(0x200, u16(823, 0, 0, 0))],
    is: { rpm: 'RPM' }, unsure: { speed: ['256:Vehicle_Speed', '512:Vehicle_Speed'] },
  },
  {
    name: 'an average, and its two sensors',
    text: dbc(M(0x100, 'Lambdas', [S('Lambda1', 0, 16, 'lambda', { f: 0.001 }), S('Lambda2', 16, 16, 'lambda', { f: 0.001 }), S('Lambda_Average', 32, 16, 'lambda', { f: 0.001 })])),
    is: { lambda: 'Lambda_Average' },
  },
  {
    name: 'one the ECU sends, one it gets',
    text: dbc(M(0x90, 'ECU_Input', [S('Vehicle_Speed', 0, 16, 'km/h', kPa)]), M(0x100, 'Status', [S('Vehicle_Speed', 0, 16, 'km/h', kPa)])),
    is: { speed: '256:Vehicle_Speed' },
  },

  // -- broken, but the rest can be used
  { name: 'a message that is there twice', text: dbc(M(0x100, 'Engine', good), M(0x100, 'Engine', good)), is: { rpm: 'RPM', clt: 'CLT' } },
  {
    name: 'one identifier for two messages',
    text: dbc(M(0x100, 'Engine', good), M(0x100, 'Body', [S('Vehicle_Speed', 0, 16, 'km/h', kPa), S('Battery_Voltage', 48, 16, 'V', { f: 0.01 })])),
    unsure: { rpm: ['RPM'], clt: ['CLT'], speed: ['Vehicle_Speed'], batt: ['Battery_Voltage'] },
  },
  {
    name: 'one name for two signals of a message',
    text: dbc(M(0x100, 'Engine', [S('RPM', 0, 16, 'rpm'), S('CLT', 16, 16, '°C', tempC), S('CLT', 32, 16, '°C')])),
    is: { rpm: 'RPM' }, unsure: { clt: ['CLT'] },
  },
  {
    name: 'signals beyond the end of their message',
    text: dbc(M(0x100, 'Engine', [S('RPM', 0, 16, 'rpm'), S('CLT', 40, 16, '°C', tempC)], 4), M(0x101, 'More', [S('MAP', 56, 16, 'kPa', kPa)])),
    is: { rpm: 'RPM' }, unsure: { clt: ['CLT'] },
  },
  {
    name: 'signals on top of each other',
    text: dbc(M(0x100, 'Engine', [S('RPM', 0, 16, 'rpm'), S('CLT', 8, 16, '°C', tempC), S('Battery_Voltage', 32, 16, 'V', { f: 0.01 })])),
    is: { batt: 'Battery_Voltage' }, unsure: { rpm: ['RPM'], clt: ['CLT'] },
  },
  {
    name: 'a line that starts a message is gone',
    text: dbc(M(0x100, 'Engine', good), M(0x101, 'More', [S('MAP', 0, 16, 'kPa', kPa)])).replace('BO_ 257 More: 8 ECU\n', ''),
    is: { clt: 'CLT' }, unsure: { rpm: ['RPM'], map: ['MAP'] },
  },
  {
    name: 'a line that starts a message is damaged',
    text: dbc(M(0x100, 'Engine', good), M(0x101, 'More', [S('MAP', 48, 16, 'kPa', kPa)])).replace('More: 8', 'More 8'),
    is: { rpm: 'RPM', clt: 'CLT' },
  },
  { name: 'length 0', text: dbc(M(0x100, 'Engine', [...good, S('MAP', 32, 0, 'kPa')])), is: { rpm: 'RPM', clt: 'CLT' } },
  { name: 'factor 0', text: dbc(M(0x100, 'Engine', [...good, S('MAP', 32, 16, 'kPa', { f: 0 })])), is: { rpm: 'RPM', clt: 'CLT' } },
  {
    name: 'numbers that are none',
    text: dbc(M(0x100, 'Engine', [...good, S('MAP', 32, 16, 'kPa', { f: 'NaN' }), S('TPS', 48, 8, '%', { f: '1e999' }), S('Gear', 56, 8, '', { f: '1,0' })])),
    is: { rpm: 'RPM', clt: 'CLT' },
  },
  {
    name: 'absurd sizes',
    text: dbc(M(0x100, 'Engine', good), M(0x101, 'Huge', [S('MAP', 0, 16, 'kPa', kPa)], 99999999), M(99999999999, 'Far', [S('TPS', 0, 16, '%', kPa)]), M(0x102, 'Long', [S('IAT', 0, 1e9, '°C'), S('Gear', 1e9, 8)])),
    is: { rpm: 'RPM', clt: 'CLT' },
  },

  // -- not to be used at all: `error` is what has to be said
  { name: 'cut off in a signal', text: engine(SNAKE).slice(0, engine(SNAKE).indexOf('oil_pressure') + 20), error: /stops halfway.*again/s },
  { name: 'cut off in a comment', text: dbc(M(0x100, 'Engine', good), 'CM_ SG_ 256 RPM "the speed of'), error: /stops halfway.*again/s },
  { name: 'empty', text: '', error: /empty/ },
  { name: 'a web page', text: '<!DOCTYPE html>\n<html><head><title>engine.dbc</title></head><body>404</body></html>\n', error: /web page.*itself/s },
  { name: 'a zip file', bytes: Uint8Array.from([0x50, 0x4b, 3, 4, 20, 0, 0, 0, 8, 0, 1, 2, 3]), error: /zip file.*[Uu]npack/s },
  { name: 'other text', text: 'hello world', error: /no CAN signals/ },
  { name: 'signals without any message', text: dbc(...good), error: /outside a message/ },
  { name: 'only signals that are damaged', text: dbc(M(0x100, 'Engine', [S('RPM', 0, 16, 'rpm').replace('@1', '@7')])), error: /line \d+.*byte order/s },
];

// ---- measuring ------------------------------------------------------------------------------------

const bytesOf = (c) => c.bytes ?? new TextEncoder().encode(c.text);
// Whether `ref` ({ msg, signal }) is what the case names: "signal" or "id:signal".
const matches = (want, ref) => want === ref.signal || want === `${ref.msg}:${ref.signal}`;

/** What the page makes of one file: { auto, signals, mapping } or { error }. */
export async function mapFile(bytes, frames = []) {
  try {
    const r = await newProfileFiles({ name: 'x', fileName: 'x.dbc', bytes, frames, createdAt: 'x' });
    return { auto: r.auto, mapping: r.mapping, signals: r.files['signals.json'] };
  } catch (e) {
    return { error: e.message };
  }
}

/**
 * What became of each channel of a case: a list of { channel, got, detail }, `got` one of
 *   right, wrong, "not found", "asked" (left to the user, with everything to choose from that has to be there).
 * Channels that rightly have nothing are left out.
 */
export async function judge(c) {
  const r = await mapFile(bytesOf(c), c.frames);
  const out = [];
  if (r.error !== undefined) {
    if (c.error) return { rows: out, message: r.error, clear: c.error.test(r.error) };
    for (const channel of Object.keys({ ...c.is, ...c.unsure })) out.push({ channel, got: 'not found', detail: r.error });
    return { rows: out, message: r.error, clear: false };
  }
  for (const channel of CHANNEL_IDS) {
    const mapped = r.auto.channels[channel];
    const doubt = (r.auto.doubts || []).find((d) => d.channel === channel);
    const is = c.is?.[channel];
    const unsure = c.unsure?.[channel];
    if (mapped) {
      const sig = findSignal(r.signals, mapped)?.sig;
      const def = c.def?.[channel];
      const ok = !!is && matches(is, mapped) && (!c.isExt || mapped.ext)
        && (!def || Object.entries(def).every(([k, v]) => JSON.stringify(sig[k]) === JSON.stringify(v)));
      out.push({ channel, got: ok ? 'right' : 'wrong', detail: `${mapped.msg}:${mapped.signal}` });
    } else if (doubt) {
      const wanted = unsure ?? (is ? [is] : []);
      const complete = wanted.length > 0 && wanted.every((w) => doubt.candidates.some((x) => matches(w, x)));
      out.push({ channel, got: complete ? 'asked' : 'wrong', detail: `${doubt.why} (${doubt.candidates.map((x) => x.signal).join(', ')})`, needless: !!is });
    } else if (is || unsure) {
      out.push({ channel, got: 'not found', detail: '' });
    }
  }
  return { rows: out, message: '', clear: !c.error };
}

export const OUTCOMES = ['right', 'wrong', 'not found', 'asked'];

/** The whole corpus: { cases: [{ name, rows, message, clear }], perChannel: { rpm: { right, ... } }, total }. */
export async function measure(corpus = CORPUS) {
  const zero = () => Object.fromEntries(OUTCOMES.map((o) => [o, 0]));
  const perChannel = Object.fromEntries(CHANNEL_IDS.map((id) => [id, zero()]));
  const total = zero();
  const cases = [];
  for (const c of corpus) {
    const r = await judge(c);
    cases.push({ name: c.name, broken: !!c.error, ...r });
    for (const row of r.rows) {
      perChannel[row.channel][row.got]++;
      total[row.got]++;
    }
  }
  return { cases, perChannel, total };
}

/** The measurement as a table of text. */
export function tableText({ perChannel, total, cases }) {
  const line = (name, n) => `${name.padEnd(18)}${OUTCOMES.map((o) => String(n[o]).padStart(11)).join('')}`;
  const broken = cases.filter((c) => c.broken);
  return [
    `${'channel'.padEnd(18)}${OUTCOMES.map((o) => o.padStart(11)).join('')}`,
    ...Object.entries(perChannel).map(([ch, n]) => line(ch, n)),
    line('total', total),
    `${cases.length} files; of the ${broken.length} that cannot be used, ${broken.filter((c) => c.clear).length} get a message that says what is wrong`,
  ].join('\n');
}

if (isMain(import.meta.url)) {
  const args = process.argv.slice(2);
  const files = args.filter((a) => !a.startsWith('--'));
  for (const f of files) {
    const r = await mapFile(new Uint8Array(readFileSync(f)));
    console.log(`== ${basename(f)}${r.error ? `: ${r.error}` : ''}`);
    for (const m of r.auto?.found || []) console.log(`  ${m.channel.padEnd(17)}${m.signal} (${m.msgName}) ${m.unit}`);
    for (const d of r.auto?.doubts || []) console.log(`  ${d.channel.padEnd(17)}? ${d.why} ${d.candidates.map((x) => `${x.signal} (${x.msgName}) ${x.unit}`).join(', ')}`);
    for (const x of r.auto?.rejected || []) console.log(`  ${x.channel.padEnd(17)}- ${x.signal}: ${x.reason}`);
  }
  if (!files.length) {
    const m = await measure();
    if (args.includes('--all')) {
      for (const c of m.cases) {
        console.log(`== ${c.name}${c.message ? `: ${c.message}` : ''}`);
        for (const r of c.rows) console.log(`  ${r.channel.padEnd(17)}${r.got.padEnd(10)} ${r.detail}`);
      }
    }
    console.log(tableText(m));
  }
}
