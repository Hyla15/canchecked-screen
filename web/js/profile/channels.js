// Logical channels for the browser: the same table as lib/dashcore/src/dashcore/channels.cpp
// (test/js/channels.test.mjs checks that they agree), plus the names a DBC uses for each
// channel, for automatic mapping.
//
// Aliases are compared after normalizeName(): lower case, without "_", "-", "." and spaces.
// They are matched exactly, never as a part of a longer name, so "Air_Temperature" is IAT
// but "Ambient_Air_Temperature" is not. The first alias of a channel is the best match.

export const CHANNELS = [
  {
    id: 'rpm', label: 'RPM', unit: '', quantity: 'speed', decimals: 0, min: 0, max: 12000,
    aliases: ['rpm', 'enginespeed', 'engspeed', 'enginerpm', 'engrpm', 'revs', 'tacho', 'nengine'],
  },
  {
    id: 'tps', label: 'TPS', unit: '%', quantity: 'percent', decimals: 0, min: -5, max: 105,
    aliases: ['tps', 'throttleposition', 'throttlepos', 'throttle', 'tps1', 'throttleangle', 'tp'],
  },
  {
    id: 'map', label: 'MAP', unit: 'kPa', quantity: 'pressure', decimals: 0, min: 0, max: 400,
    aliases: ['map', 'manifoldpressure', 'manifoldabsolutepressure', 'manifoldpress', 'mapkpa', 'map1'],
  },
  {
    id: 'clt', label: 'CLT', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 150,
    aliases: ['clt', 'coolanttemperature', 'coolanttemp', 'ect', 'watertemperature', 'watertemp',
      'enginecoolanttemp', 'enginecoolanttemperature', 'cts', 'coolant'],
  },
  {
    id: 'iat', label: 'IAT', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 120,
    aliases: ['iat', 'intakeairtemperature', 'intakeairtemp', 'airtemperature', 'airtemp', 'mat',
      'manifoldairtemp', 'manifoldairtemperature', 'inletairtemp', 'inletairtemperature', 'act', 'iat1',
      'intaketemp', 'intaketemperature'],
  },
  {
    id: 'afr', label: 'AFR', unit: '', quantity: 'afr', decimals: 1, min: 6, max: 25,
    aliases: ['afr', 'afr1', 'afrcurr1', 'afrcurr', 'airfuelratio', 'afrcurrent', 'afractual', 'wbafr'],
  },
  {
    id: 'lambda', label: 'Lambda', unit: 'λ', quantity: 'lambda', decimals: 2, min: 0.4, max: 1.7,
    aliases: ['lambda', 'lambda1', 'lambdaactual', 'widebandoverall', 'widebandsensor1', 'wideband1',
      'lambdacurr1', 'lam', 'lam1', 'wblambda', 'lambdaaverage', 'lambdaavg', 'lambdaa'],
  },
  {
    id: 'afr_target', label: 'AFR tgt', unit: '', quantity: 'afr', decimals: 1, min: 6, max: 25,
    aliases: ['afrtarget', 'targetafr', 'afrtgt', 'afrtarget1', 'afrtarg', 'afrtgt1'],
  },
  {
    id: 'lambda_target', label: 'Lam tgt', unit: 'λ', quantity: 'lambda', decimals: 2, min: 0.4, max: 1.7,
    aliases: ['lambdatarget', 'targetlambda', 'lambdatgt', 'lamtarget', 'lambdatarget1', 'targetlambda1'],
  },
  {
    id: 'batt', label: 'Batt', unit: 'V', quantity: 'voltage', decimals: 1, min: 6, max: 18,
    aliases: ['batt', 'vbat', 'batteryvoltage', 'battvolt', 'battvoltage', 'battery', 'vbatt', 'batvolt',
      'ubat', 'supplyvoltage', 'ecubatteryvoltage'],
  },
  {
    id: 'ign_adv', label: 'Ign', unit: '°', quantity: 'angle', decimals: 1, min: -30, max: 60,
    aliases: ['ignadvangle', 'ignitionangle', 'ignang', 'ignadv', 'ignitionadvance', 'ignitiontiming',
      'ignangle', 'sparkadvance', 'sparkadv', 'timing', 'ign', 'advdeg'],
  },
  {
    id: 'oil_press', label: 'Oil P', unit: 'kPa', quantity: 'pressure', decimals: 0, min: 0, max: 1200,
    aliases: ['oilp', 'oilpressure', 'oilpress', 'engineoilpressure', 'eop'],
  },
  {
    id: 'oil_temp', label: 'Oil T', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 170,
    aliases: ['oilt', 'oiltemperature', 'oiltemp', 'engineoiltemperature', 'engineoiltemp', 'eot'],
  },
  {
    id: 'fuel_press', label: 'Fuel P', unit: 'kPa', quantity: 'pressure', decimals: 0, min: 0, max: 1000,
    aliases: ['fuelp', 'fuelpressure', 'fuelpress', 'frp', 'fuelrailpressure', 'fuelpressure1', 'fuelpress1',
      'fplow'],
  },
  {
    id: 'egt1', label: 'EGT', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 1250,
    aliases: ['egt1', 'egt', 'exhaustgastemperature', 'exhaustgastemp', 'exhausttemperature', 'exhausttemp',
      'egttemp1', 'egt1temp', 'exhausttemp1'],
  },
  {
    id: 'gear', label: 'Gear', unit: '', quantity: 'count', decimals: 0, min: 0, max: 8,
    aliases: ['gear', 'gearpos', 'gearposition', 'currentgear', 'curgear', 'gearengaged', 'selectedgear',
      'gearposn'],
  },
  {
    id: 'speed', label: 'Speed', unit: 'km/h', quantity: 'vehicleSpeed', decimals: 0, min: 0, max: 300,
    aliases: ['vehiclespeed', 'vss', 'vspd', 'speed', 'vehspeed', 'groundspeed', 'roadspeed', 'vehiclespd',
      'vss1'],
  },
  {
    id: 'protection_flags', label: 'Prot', unit: '', quantity: 'bitmask', decimals: 0, min: 0, max: 65535,
    aliases: ['epsevmsk', 'protectionflags', 'protflags', 'engineprotectionflags', 'protectionmask'],
  },
];

export const CHANNEL_IDS = CHANNELS.map((c) => c.id);

export function channelById(id) {
  return CHANNELS.find((c) => c.id === id) || null;
}

/** "Coolant_Temperature" -> "coolanttemperature", "AFRCurr_1" -> "afrcurr1". */
export function normalizeName(name) {
  return String(name || '').toLowerCase().replace(/[\s_.\-]+/g, '');
}

/** Position of the name in the channel's alias list (0 = best), or -1. */
export function aliasRank(channel, signalName) {
  return channel.aliases.indexOf(normalizeName(signalName));
}
