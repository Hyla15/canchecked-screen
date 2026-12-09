// Seed profile for the ME442 ECU (MX-5 NB), built from the ME1_4 CAN template.
// Phase 2 maps channels by hand; automatic mapping follows in phase 4.

export const ME442 = {
  id: 'me442',
  name: 'ME442 (MX-5 NB)',
  dbc: 'test/fixtures/ME1_4.dbc',
  outDir: 'profiles/me442',
  can: { bitrate: 500000, bitrateMode: 'auto' },
  channels: {
    rpm: { msg: 768, signal: 'RPM' },
    tps: { msg: 768, signal: 'TPS' },
    map: { msg: 768, signal: 'MAP' },
    iat: { msg: 768, signal: 'IAT' },
    afr: { msg: 769, signal: 'AFRCurr_1' },
    afr_target: { msg: 769, signal: 'AFR_Target' },
    ign_adv: { msg: 770, signal: 'IgnAdvAngle' },
    oil_temp: { msg: 772, signal: 'Oil_T' },
    oil_press: { msg: 772, signal: 'Oil_P' },
    clt: { msg: 772, signal: 'CLT' },
    batt: { msg: 772, signal: 'VBAT' },
    gear: { msg: 773, signal: 'Gear_Pos' },
    // ME1_In_1 (832) also has a Vehicle_Speed, but that one is an input to the ECU.
    speed: { msg: 773, signal: 'Vehicle_Speed' },
    protection_flags: { msg: 773, signal: 'EPS_Ev_Msk' },
    fuel_press: { msg: 774, signal: 'Fuel_Press' },
    egt1: { msg: 775, signal: 'EGT_1' },
  },
};
