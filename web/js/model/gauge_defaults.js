// What the gauges of a channel show without a choice, as lib/dashcore/src/dashcore/gauge.cpp has it.

// Where the scale begins and ends (kDefaultScales).
export const GAUGE_DEFAULTS = {
  rpm: [0, 8000], tps: [0, 100], map: [0, 200], clt: [40, 120], iat: [0, 80], afr: [10, 20],
  lambda: [0.7, 1.3], afr_target: [10, 20], lambda_target: [0.7, 1.3], batt: [10, 16], ign_adv: [-10, 50],
  oil_press: [0, 700], oil_temp: [40, 160], fuel_press: [0, 600], egt1: [0, 1000], gear: [0, 6], speed: [0, 200],
};

// Where the arc of "From the middle" starts, in the channel's own unit: what the mixture should be.
export const GAUGE_MIDDLES = { afr: 14.7, afr_target: 14.7, lambda: 1, lambda_target: 1 };
