// The signals of the active profile as the dashboard decodes them: signals.json from the
// DBC, with the corrections and own signals of mapping.json (profile/mapping.js).

import { api } from '../api.js';
import { effectiveLayer } from '../profile/mapping.js';

/** @param {object} catalog GET /api/catalog (for the profile id) */
export async function loadSignals(catalog) {
  const id = catalog?.profile?.id;
  const [signals, mapping] = await Promise.all([
    api('GET', '/api/signals').catch(() => ({ schema: 1, messages: [] })),
    id ? api('GET', `/api/profiles/file?id=${encodeURIComponent(id)}&name=mapping.json`).catch(() => null) : null,
  ]);
  return effectiveLayer(signals, mapping);
}
