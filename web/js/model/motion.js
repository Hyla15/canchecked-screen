// The dashboard's own motion sensor, as GET /api/device tells about it ("motion").

export const MAX_TURN = 180;  // as the firmware (dash::kMaxMotionTurn)
export const FILTERS = [{ value: 'calm', label: 'Calm' }, { value: 'quick', label: 'Quick' }];

// { sensor, levelled, filter, turn }, or null for a dashboard that says nothing about it.
export function motionOf(device) {
  const m = device && device.motion;
  if (!m || typeof m !== 'object') return null;
  return {
    sensor: !!m.sensor, levelled: !!m.levelled, filter: FILTERS.some((f) => f.value === m.filter) ? m.filter : 'calm',
    turn: Number.isFinite(m.turn) ? m.turn : 0,
  };
}

// What there is to say about it, and whether the G-forces can be measured.
export function motionState(m) {
  if (!m.sensor) return { good: false, text: 'The motion sensor does not answer: the G-forces show --.' };
  if (!m.levelled) return { good: false, text: 'Not levelled yet: the G-forces show -- until you do that once.' };
  return { good: true, text: 'The sensor is levelled. Do it again after the dashboard has moved in the car.' };
}
