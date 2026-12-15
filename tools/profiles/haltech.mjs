// Seed profile for Haltech ECUs (Elite, Nexus), built from the project's DBC of the Haltech
// broadcast protocol V2. The automatic mapping gives the same table (test/js/profile.test.mjs).

export const HALTECH = {
  id: 'haltech',
  name: 'Haltech (Elite, Nexus)',
  dbc: 'test/fixtures/Haltech_Broadcast_V2.dbc',
  outDir: 'profiles/haltech',
  can: { bitrate: 1000000, bitrateMode: 'auto' },  // the broadcast is always 1 Mbit/s
  channels: {
    rpm: { msg: 864, signal: 'RPM' },
    map: { msg: 864, signal: 'Manifold_Pressure' },
    tps: { msg: 864, signal: 'Throttle_Position' },
    oil_press: { msg: 865, signal: 'Oil_Pressure' },
    fuel_press: { msg: 865, signal: 'Fuel_Pressure' },
    ign_adv: { msg: 866, signal: 'Ignition_Angle' },
    speed: { msg: 880, signal: 'Vehicle_Speed' },
    batt: { msg: 882, signal: 'Battery_Voltage' },
    egt1: { msg: 883, signal: 'EGT_1' },
    clt: { msg: 992, signal: 'Coolant_Temperature' },
    iat: { msg: 992, signal: 'Air_Temperature' },
    oil_temp: { msg: 992, signal: 'Oil_Temperature' },
    lambda_target: { msg: 1001, signal: 'Target_Lambda' },
    lambda: { msg: 1136, signal: 'Wideband_Overall' },
    gear: { msg: 1136, signal: 'Gear' },
  },
};
