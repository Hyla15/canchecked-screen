// Logical channels for the browser: the same table as lib/dashcore/src/dashcore/channels.cpp
// (test/js/automap.test.mjs checks that they agree), plus what the automatic mapping has to know:
//  - name: what it is, for somebody who does not know the label
//  - aliases: the names a DBC uses for it. They are compared after normalizeName(): lower case, without
//    accents, "_", "-", "." and spaces. All of a name has to be one of them, apart from words that
//    say nothing or are about something else (signal_names.js): "Air_Temperature" is IAT, but
//    "Ambient_Air_Temperature" is not.
//  - weak: names that say less; only used when none of the aliases is there
//  - ask: names that can be it, but never without asking: what is said then
//  - needs: a value it has to be able to have; a signal that cannot is no such value, or has another unit
//  - minBits: fewer are a switch or a state (6 when not given)
//  - zero: what its pressure counts from, "air" (outside) or "vacuum"
//  - most: a range in the DBC that goes beyond it is that of something else

export const CHANNELS = [
  {
    id: 'rpm', label: 'RPM', unit: '', quantity: 'speed', decimals: 0, min: 0, max: 12000, needs: 3000,
    name: 'engine speed',
    aliases: ['rpm', 'enginespeed', 'engspeed', 'engspd', 'enginerpm', 'engrpm', 'motorrpm', 'revs', 'tacho', 'nengine', 'nmot', 'speedengine',
      'motordrehzahl', 'regimemoteur', 'rpmmotor', 'velocidadmotor', 'revolucionesmotor', 'regimenmotor', 'regimemotore', 'girimotore',
      'motortoerental', 'rotacaomotor', 'motorvarvtal'],
    weak: ['drehzahl', 'regime', 'revoluciones', 'giri', 'toerental', 'rotacao', 'varvtal'],
  },
  {
    id: 'tps', label: 'TPS', unit: '%', quantity: 'percent', decimals: 0, min: -5, max: 105, needs: 50,
    name: 'throttle position',
    aliases: ['tps', 'throttleposition', 'throttlepos', 'tps1', 'throttleangle', 'throttlevalveposition',
      'drosselklappe', 'drosselklappenstellung', 'drosselklappenwinkel', 'drosselklappenposition', 'positionpapillon', 'anglepapillon',
      'ouverturepapillon', 'posicionmariposa', 'aperturamariposa', 'posizionefarfalla', 'aperturafarfalla', 'gasklepstand',
      'gasklephoek', 'posicaoborboleta'],
    weak: ['throttle', 'tp', 'papillon', 'mariposa', 'farfalla', 'gasklep', 'borboleta'],
  },
  {
    id: 'map', label: 'MAP', unit: 'kPa', quantity: 'pressure', decimals: 0, min: 0, max: 400, needs: 90, zero: 'vacuum',
    name: 'pressure in the inlet manifold',
    aliases: ['map', 'manifoldpressure', 'manifoldabsolutepressure', 'manifoldabspressure', 'manifoldpress', 'map1',
      'intakemanifoldpressure', 'intakemanifoldabsolutepressure', 'inletmanifoldpressure', 'intakepressure', 'inletpressure',
      'saugrohrdruck', 'ansaugrohrdruck', 'ansaugdruck', 'pressionadmission', 'pressioncollecteur', 'presionadmision',
      'presioncolector', 'pressionecollettore', 'pressioneaspirazione', 'inlaatdruk', 'spruitstukdruk', 'inlaatspruitstukdruk',
      'pressaoadmissao', 'pressaocoletor', 'insugstryck', 'pmanifold', 'pintake', 'pressuremanifold'],
    ask: Object.fromEntries(['boost', 'boostpressure', 'boostpress', 'turbopressure', 'ladedruck', 'pressionturbo', 'presionturbo',
      'pressioneturbo', 'turbodruk', 'laaddruk', 'laddtryck'].map((a) => [a, 'Boost often counts from the outside air, and MAP from vacuum'])),
  },
  {
    id: 'clt', label: 'CLT', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 150, needs: 80,
    name: 'coolant temperature',
    aliases: ['clt', 'coolanttemperature', 'coolanttemp', 'ect', 'watertemperature', 'watertemp',
      'enginecoolanttemp', 'enginecoolanttemperature', 'cts', 'coolanttmp', 'tempcoolant', 'temperaturecoolant', 'tempwater', 'tcoolant', 'twater',
      'kuhlmitteltemperatur', 'kuehlmitteltemperatur', 'kuhlwassertemperatur', 'kuehlwassertemperatur', 'wassertemperatur',
      'tempeau', 'temperatureeau', 'eautemp', 'templiquiderefroidissement', 'temperatureliquiderefroidissement', 'temprefrigerante',
      'temperaturarefrigerante', 'tempagua', 'temperaturaagua', 'tempacqua', 'temperaturaacqua', 'temperaturaliquidorefrigerante',
      'koelwatertemperatuur', 'koelwatertemp', 'koelvloeistoftemperatuur', 'koelvloeistoftemp', 'watertemperatuur', 'kylvattentemp'],
    weak: ['coolant'],
    ask: Object.fromEntries(['enginetemp', 'enginetemperature', 'motortemperatur', 'temperaturemoteur', 'temperaturamotor',
      'temperaturamotore', 'motortemperatuur'].map((a) => [a, 'Engine temperature is mostly that of the coolant, but not always'])),
  },
  {
    id: 'iat', label: 'IAT', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 120, needs: 40,
    name: 'temperature of the inlet air',
    aliases: ['iat', 'intakeairtemperature', 'intakeairtemp', 'mat',
      'manifoldairtemp', 'manifoldairtemperature', 'inletairtemp', 'inletairtemperature', 'iat1',
      'intaketemp', 'intaketemperature', 'inlettemp', 'inlettemperature', 'manifoldtemp', 'manifoldtemperature',
      'intakemanifoldtemp', 'intakemanifoldtemperature', 'airchargetemp', 'airchargetemperature', 'airintaketemp',
      'airintaketemperature', 'tans', 'tintake', 'ansauglufttemperatur', 'ansaugtemperatur', 'ladelufttemperatur', 'tempairadmission',
      'temperatureairadmission', 'tempadmission', 'temperatureadmission', 'tempaireadmision', 'temperaturaaireadmision',
      'tempadmision', 'temperaturaadmision', 'tempariaaspirata', 'temperaturaariaaspirata', 'inlaatluchttemperatuur',
      'inlaatluchttemp', 'inlaattemperatuur', 'temperaturaaradmissao', 'insugstemp'],
    weak: ['airtemperature', 'airtemp', 'act', 'lufttemperatur', 'temperatureair', 'tempair', 'tair', 'temperaturaaire', 'tempaire',
      'temperaturaaria', 'temparia', 'luchttemperatuur'],
  },
  {
    id: 'afr', label: 'AFR', unit: '', quantity: 'afr', decimals: 1, min: 6, max: 25, needs: 14,
    name: 'air-fuel ratio',
    aliases: ['afr', 'afr1', 'afrcurr1', 'afrcurr', 'airfuelratio', 'afrcurrent', 'afractual', 'wbafr', 'widebandafr'],
  },
  {
    id: 'lambda', label: 'Lambda', unit: 'λ', quantity: 'lambda', decimals: 2, min: 0.4, max: 1.7, needs: 1,
    name: 'mixture as lambda',
    aliases: ['lambda', 'lambda1', 'lambdaactual', 'widebandoverall', 'widebandsensor1', 'wideband1',
      'lambdacurr1', 'lambdacurr', 'lam', 'lam1', 'wblambda', 'lambdaaverage', 'lambdaavg', 'lambdaoverall'],
    weak: ['wideband', 'lambdasonde'],
  },
  {
    id: 'afr_target', label: 'AFR tgt', unit: '', quantity: 'afr', decimals: 1, min: 6, max: 25, needs: 14,
    name: 'the air-fuel ratio the ECU aims for',
    aliases: ['afrtarget', 'targetafr', 'afrtgt', 'afrtarget1', 'afrtarg', 'afrtgt1', 'afrsetpoint', 'afrdesired', 'desiredafr',
      'afrsoll', 'sollafr'],
  },
  {
    id: 'lambda_target', label: 'Lam tgt', unit: 'λ', quantity: 'lambda', decimals: 2, min: 0.4, max: 1.7, needs: 1,
    name: 'the lambda the ECU aims for',
    aliases: ['lambdatarget', 'targetlambda', 'lambdatgt', 'lamtarget', 'lambdatarget1', 'targetlambda1', 'lambdasetpoint',
      'lambdadesired', 'desiredlambda', 'lambdasoll', 'solllambda', 'lambdasollwert', 'lambdacible', 'lambdaconsigne',
      'consignelambda', 'lambdaobjetivo', 'lambdaobiettivo', 'lambdadoel'],
  },
  {
    id: 'batt', label: 'Batt', unit: 'V', quantity: 'voltage', decimals: 1, min: 6, max: 18, needs: 12, most: 60,
    name: 'battery voltage',
    aliases: ['batt', 'vbat', 'batteryvoltage', 'battvolt', 'battvoltage', 'vbatt', 'batvolt',
      'ubat', 'ubatt', 'ecusupplyvoltage', 'ecubatteryvoltage', 'batvoltage', 'batteryvolts', 'systemvoltage', 'ecuvoltage',
      'batteriespannung', 'bordspannung', 'bordnetzspannung', 'tensionbatterie', 'voltajebateria', 'tensionbateria',
      'tensionebatteria', 'accuspanning', 'boordspanning', 'tensaobateria', 'batterispanning'],
    weak: ['battery', 'bat', 'batterie', 'bateria', 'batteria', 'accu'],
    ask: { supplyvoltage: 'A supply voltage can be that of the car, or the 5 V of the sensors' },
  },
  {
    id: 'ign_adv', label: 'Ign', unit: '°', quantity: 'angle', decimals: 1, min: -30, max: 60, needs: 15,
    name: 'ignition advance',
    aliases: ['ignadvangle', 'ignitionangle', 'ignang', 'ignadv', 'ignitionadvance', 'ignitiontiming',
      'ignangle', 'sparkadvance', 'sparkadv', 'advdeg', 'igntiming', 'sparktiming', 'sparkangle', 'ignitionadvanceangle',
      'timingadvance', 'zundwinkel', 'zuendwinkel', 'zundzeitpunkt', 'zuendzeitpunkt', 'avanceallumage', 'angleallumage',
      'avanceencendido', 'anguloencendido', 'anticipoaccensione', 'angoloaccensione', 'ontstekingstijdstip', 'ontstekingshoek',
      'avancoignicao'],
    weak: ['ign', 'avance', 'anticipo'],
    ask: { timing: 'Timing can be that of the ignition, or of the injection' },
  },
  {
    id: 'oil_press', label: 'Oil P', unit: 'kPa', quantity: 'pressure', decimals: 0, min: 0, max: 1200, needs: 200, zero: 'air',
    name: 'pressure of the engine oil',
    aliases: ['oilp', 'oilpressure', 'oilpress', 'engineoilpressure', 'eop', 'engoilpress', 'engoilpressure', 'poil', 'pressoil', 'pressureoil',
      'oeldruck', 'oldruck', 'motoroeldruck', 'motoroldruck', 'pressionhuile', 'presionaceite', 'pressioneolio', 'oliedruk',
      'motoroliedruk', 'pressaooleo', 'oljetryck'],
  },
  {
    id: 'oil_temp', label: 'Oil T', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 170, needs: 80,
    name: 'temperature of the engine oil',
    aliases: ['oilt', 'oiltemperature', 'oiltemp', 'engineoiltemperature', 'engineoiltemp', 'eot', 'engoiltemp', 'toil', 'oiltmp',
      'tempoil', 'temperatureoil', 'oeltemperatur', 'oltemperatur', 'motoroeltemperatur', 'motoroltemperatur', 'temphuile', 'temperaturehuile',
      'tempaceite', 'temperaturaaceite', 'tempolio', 'temperaturaolio', 'olietemperatuur', 'olietemp', 'motorolietemperatuur',
      'tempoleo', 'temperaturaoleo', 'oljetemp'],
  },
  {
    id: 'fuel_press', label: 'Fuel P', unit: 'kPa', quantity: 'pressure', decimals: 0, min: 0, max: 1000, needs: 200, zero: 'air', most: 5000,
    name: 'fuel pressure',
    aliases: ['fuelp', 'fuelpressure', 'fuelpress', 'frp', 'fuelrailpressure', 'fuelpressure1', 'fuelpress1',
      'railpressure', 'pfuel', 'pressfuel', 'pressurefuel', 'kraftstoffdruck', 'benzindruck', 'pressioncarburant', 'pressionessence', 'presioncombustible',
      'presiongasolina', 'pressionecarburante', 'pressionebenzina', 'brandstofdruk', 'benzinedruk', 'pressaocombustivel',
      'bransletryck'],
    weak: ['fplow'],
  },
  {
    id: 'egt1', label: 'EGT', unit: '°C', quantity: 'temperature', decimals: 0, min: -40, max: 1250, needs: 500,
    name: 'exhaust gas temperature',
    aliases: ['egt1', 'egt', 'exhaustgastemperature', 'exhaustgastemp', 'exhausttemperature', 'exhausttemp',
      'egttemp1', 'egt1temp', 'exhausttemp1', 'abgastemperatur', 'tempechappement', 'temperatureechappement',
      'tempgazechappement', 'temperaturegazechappement', 'tempescape', 'temperaturaescape', 'temperaturagasescape', 'tempscarico',
      'temperaturascarico', 'temperaturagasscarico', 'uitlaatgastemperatuur', 'uitlaatgastemp', 'uitlaattemperatuur'],
  },
  {
    id: 'gear', label: 'Gear', unit: '', quantity: 'count', decimals: 0, min: 0, max: 8, needs: 4, minBits: 3,
    name: 'the gear that is engaged',
    aliases: ['gear', 'gearpos', 'gearposition', 'currentgear', 'curgear', 'gearengaged', 'selectedgear',
      'gearposn', 'engagedgear', 'actualgear', 'gearnumber', 'gearnum', 'transcurrentgear', 'gang', 'eingelegtergang',
      'ganganzeige', 'rapportengage', 'rapportboite', 'marcha', 'marchaengranada', 'marcia', 'marciainserita', 'versnelling',
      'vaxel'],
    weak: ['rapport'],
  },
  {
    id: 'speed', label: 'Speed', unit: 'km/h', quantity: 'vehicleSpeed', decimals: 0, min: 0, max: 300, needs: 100,
    name: 'speed of the car',
    aliases: ['vehiclespeed', 'vss', 'vspd', 'vehspeed', 'vehspd', 'groundspeed', 'roadspeed', 'vehiclespd',
      'vss1', 'carspeed', 'wheelbasedvehiclespeed', 'vfzg', 'vveh', 'vvehicle', 'speedvehicle', 'fahrzeuggeschwindigkeit', 'vitessevehicule',
      'velocidadvehiculo', 'velocitaveicolo', 'voertuigsnelheid', 'rijsnelheid', 'velocidadeveiculo', 'fordonshastighet'],
    weak: ['speed', 'geschwindigkeit', 'vitesse', 'velocidad', 'velocita', 'snelheid', 'velocidade', 'hastighet'],
  },
  {
    id: 'protection_flags', label: 'Prot', unit: '', quantity: 'bitmask', decimals: 0, min: 0, max: 65535, needs: 3, minBits: 2,
    name: 'what the ECU protects the engine against',
    aliases: ['epsevmsk', 'protectionflags', 'protflags', 'engineprotectionflags', 'protectionmask'],
  },
];

export const CHANNEL_IDS = CHANNELS.map((c) => c.id);

export function channelById(id) {
  return CHANNELS.find((c) => c.id === id) || null;
}

/** "Coolant_Temperature" -> "coolanttemperature", "AFRCurr_1" -> "afrcurr1", "Öldruck" -> "oldruck". */
export function normalizeName(name) {
  return String(name || '').normalize('NFKD').replace(/\p{M}+/gu, '').toLowerCase().replace(/ß/g, 'ss').replace(/[\s_.\-]+/g, '');
}
