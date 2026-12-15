// The seed profiles built into the firmware, in this order; the first one is the active
// profile of a new dashboard. tools/make_profile.mjs writes them to profiles/<id>/ and the
// list to profiles/seeds.json, which tools/embed_assets.py and the mock server read.

import { ME442 } from './me442.mjs';
import { EMU_BLACK } from './emu_black.mjs';
import { HALTECH } from './haltech.mjs';

export const SEEDS = [ME442, EMU_BLACK, HALTECH];
