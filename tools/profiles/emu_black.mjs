// Seed profile for the ECUMaster EMU Black, built from the project's own DBC of its CAN
// stream (written from ECUMaster's EMU Black User Manual 1.4, chapter "CAN Stream").
// The automatic mapping gives the same table (test/js/profile.test.mjs).

export const EMU_BLACK = {
  id: 'emu_black',
  name: 'ECUMaster EMU Black',
  dbc: 'test/fixtures/ECUMaster_EMU_Black_CAN_stream.dbc',
  outDir: 'profiles/emu_black',
  // The EMU Black sends at 1 Mbit/s by default (500 kbit/s can be set); auto finds either.
  can: { bitrate: 1000000, bitrateMode: 'auto' },
  channels: {
    rpm: { msg: 1536, signal: 'RPM' },
    tps: { msg: 1536, signal: 'TPS' },
    map: { msg: 1536, signal: 'MAP' },
    iat: { msg: 1536, signal: 'IAT' },
    speed: { msg: 1538, signal: 'VSPD' },
    oil_temp: { msg: 1538, signal: 'OIL_TEMPERATURE' },
    oil_press: { msg: 1538, signal: 'OIL_PRESSURE' },    // bar, shown in kPa
    fuel_press: { msg: 1538, signal: 'FUEL_PRESSURE' },  // bar, shown in kPa
    clt: { msg: 1538, signal: 'CLT' },
    ign_adv: { msg: 1539, signal: 'IGNITION_ANGLE' },
    lambda: { msg: 1539, signal: 'LAMBDA' },
    egt1: { msg: 1539, signal: 'EGT1' },
    gear: { msg: 1540, signal: 'GEAR' },
    batt: { msg: 1540, signal: 'BATTERY_VOLTAGE' },
    lambda_target: { msg: 1543, signal: 'LAMBDA_TARGET' },
  },
};
