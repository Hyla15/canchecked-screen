// The gallery of gauge designs: all of them as small previews, each with values that suit it. A tap
// puts one over the whole screen on a new page (pages/display.js). What that page has on it is in
// model/custom_layout.js, fullScreenGauge().

import { h, modal } from '../ui.js';
import { designTiles } from './look_editor.js';

// Shows the gallery. `sample(design)`: what the preview of a design shows (look_editor.js). Resolves to
// the design that was chosen, or null.
export function pickFromGallery(sample) {
  return modal('Choose a gauge', null, (done) => {
    const tiles = designTiles(null, sample, done);
    return {
      body: [
        h('p', { class: 'small muted' }, 'It fills a new page, with values that suit it. You can change the values, colours and place afterwards.'),
        h('div', { class: 'gallery' }, tiles),
        h('div', { class: 'row' }, h('button', { onclick: () => done(null) }, 'Cancel')),
      ],
      focus: () => tiles.querySelector('button').focus(),
    };
  });
}
