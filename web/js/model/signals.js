// The signals of the active profile as the dashboard decodes them: signals.json from the
// DBC, with the corrections and own signals of mapping.json (profile/mapping.js).

import { api } from '../api.js';
import { effectiveLayer } from '../profile/mapping.js';

// A profile without the file; an answer that did not come is not that: with half of it, values would be shown without their
// corrections, or as unknown.
const missing = (instead) => (e) => {
  if (e.status === 404) return instead;
  throw e;
};

/** @param {object} catalog GET /api/catalog (for the profile id). Throws when the dashboard does not answer. */
export async function loadSignals(catalog) {
  const id = catalog?.profile?.id;
  const slow = { timeout: 30000 };  // up to 4 MB
  const [signals, mapping] = await Promise.all([
    api('GET', '/api/signals', undefined, slow).catch(missing({ schema: 1, messages: [] })),
    id ? api('GET', `/api/profiles/file?id=${encodeURIComponent(id)}&name=mapping.json`, undefined, slow).catch(missing(null)) : null,
  ]);
  return effectiveLayer(signals, mapping);
}
