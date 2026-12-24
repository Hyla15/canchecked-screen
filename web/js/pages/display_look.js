// The Display tab's "Background and colours" card: the theme colours of every page and each
// page's background (colour, picture or GIF, and an animal), with "Still while driving". It also
// keeps the background behind the page previews (`backdrop`), so the page editor and this card
// show the same picture and animal.

import { api } from '../api.js';
import { screenOf } from '../model/startup_upload.js';
import { createPictureUpload, kb } from './picture_upload.js';
import { screenPreview } from './screen_svg.js';
import {
  createBackgroundView, forgetBackgroundFile, holdWholeFiles, loadFirstFrame, previewCar,
} from './background_view.js';
import { carMood } from '../model/critters.js';
import {
  ANIMALS as CRITTER_ANIMALS, ANIMAL_SIZES, BACKGROUND_FILES, BACKGROUND_TYPES, MAX_DARKEN,
  normalizeBackground, storedBackground, usesFile,
} from '../model/background.js';
import { dropPicture, filesOf } from '../model/item_art.js';
import { ask, field, h, replace, segmented, switchRow } from '../ui.js';
import { DEFAULT_THEME, canonical, clone, themeOf } from '../model/screen.js';
import { shownUnit } from '../model/shown_unit.js';
import { ownNumber, shownNumber } from '../profile/units.js';

const BG_GIF_MS = 20000;  // a background GIF runs at most this long before it loops
// "Still while driving", as the firmware has it without a setting: on. Turned off it is saved as
// such, so it stays off.
const STILL = { enabled: true, speed: 10, rpm: 2500 };
// Asked before it is turned off: whoever does so takes the responsibility.
const STILL_OFF = {
  title: 'Let the background move while driving?',
  body: 'With this off, the background and the animal keep moving while you drive, which can draw your '
    + 'eyes from the road. You turn it off entirely at your own risk and responsibility: the makers of '
    + 'this dashboard accept no liability for anything that happens because of it. Keep your eyes on '
    + 'the road and follow the law where you drive.',
  ok: 'I accept',
  cancel: 'Keep it on',
};
// What the animals do when asked ("Try it"), per animal.
const TRIES = {
  raccoon: [['bin', 'Rubbish bin'], ['steal', 'Steal']],
  cat: [['butterfly', 'Butterfly'], ['laser', 'Laser dot'], ['roll', 'Roll over'], ['sleep', 'Sleep']],
  monkey: [['banana', 'Banana'], ['flip', 'Somersault'], ['scratch', 'Scratch']],
};
// The theme colours shown under "Background and colours". The needle colour of the theme is
// not among them: a needle's colour is part of the gauge's look (the item panel of "Your own"),
// where Classic starts from the theme's needle colour.
const THEME_FIELDS = [
  ['background', 'Background'], ['value', 'Numbers'], ['label', 'Labels'], ['unit', 'Units'], ['bar', 'Bars'],
];

// A stored background file is a GIF when it has more than one frame, else a picture.
const kindOf = (f) => (f.frames > 1 ? 'gif' : 'picture');

export function createLookCard({ st, changed, keepPlace, toast, screenInfo, saveBase, latest, hold }) {
  const el = h('details', { class: 'card' });

  const backdrops = new Map();  // page index -> its background in the previews
  const bgVersions = new Map(); // background file id -> uploads in this visit (the previews fetch it again)
  let bgFiles = null;           // GET /api/background, or a promise of it
  const bgPick = createPictureUpload(() => keepPlace(render));  // a picture or GIF for a page background
  let bgView = null;            // the background preview in "Background and colours"
  const colorThumb = h('span', { class: 'bg-thumb', 'aria-hidden': 'true' });  // the background colour, to choose
  let looked = null;            // { page, kind }: the tab looked at, while that page is shown; it changes nothing

  // What a background view shows for page `index`, the animal finding room between `occupied`.
  function backgroundSpec(index, occupied) {
    const page = st.draft && st.draft.pages[index];
    const b = normalizeBackground(page && page.background);
    return {
      screen: screenInfo(), background: page && page.background, occupied,
      theme: themeOf(st.draft, page), version: bgVersions.get(b.file) || 0,
    };
  }

  // The background of page `index` behind its preview: colour, picture or GIF and the animal,
  // which looks for room between the `occupied` rectangles (screen pixels).
  function backdrop(index, occupied) {
    let view = backdrops.get(index);
    if (!view) {
      view = createBackgroundView();
      backdrops.set(index, view);
    }
    if (occupied) view.occupied = occupied;
    else occupied = view.occupied || [];
    view.set(backgroundSpec(index, occupied));
    if (bgView && st.bgPage === index) setBgView();  // the animal there finds room between the same values
    return view.el;
  }

  function loadBgFiles(force = false) {
    if (!bgFiles || force) {
      bgFiles = api('GET', '/api/background').then((r) => {
        bgFiles = r;
        keepPlace(render);
        return r;
      }, () => {
        bgFiles = { max: BACKGROUND_FILES.length, files: [], error: true };
        keepPlace(render);
      });
      holdWholeFiles(bgFiles);
    }
    return bgFiles;
  }

  // The file ids that are in use, in the draft and as saved, as a background or as an item; not counting the
  // background of page `index` (-1: all of them).
  function filesInUse(index) {
    const used = new Set();
    for (const cfg of [st.draft, st.base]) {
      (cfg && cfg.pages || []).forEach((p, j) => {
        for (const id of filesOf(cfg === st.draft && j === index ? { custom: p.custom } : p)) used.add(id);
      });
    }
    return used;
  }

  // Where an upload for page `index` goes: an empty place, so what is on the dashboard stays to
  // choose from; with none, the page's own file when no other page uses it, else one no page uses;
  // else null.
  function uploadTarget(index) {
    const used = filesInUse(index);
    const there = new Set(((bgFiles && bgFiles.files) || []).map((f) => f.id));
    const empty = BACKGROUND_FILES.find((id) => !used.has(id) && !there.has(id));
    if (empty) return empty;
    const mine = index >= 0 ? normalizeBackground(st.draft.pages[index].background).file : '';
    if (mine && !used.has(mine)) return mine;
    return BACKGROUND_FILES.find((id) => !used.has(id)) || null;
  }

  // Changes the background of page `index`. `live`: while a slider moves (the previews follow,
  // the rest is redrawn when it lets go).
  function setBackground(index, next, live = false) {
    const page = st.draft.pages[index];
    if (!page) return;
    const stored = storedBackground({ ...normalizeBackground(page.background), ...next });
    if (stored) page.background = stored;
    else delete page.background;
    if (live) {
      showBackground(index);
      return;
    }
    changed({ pages: false, editor: false, look: true });
    showBackground(index);
  }

  // The previews of page `index` (the page editor's and the one in "Background and colours")
  // show its background as it is in the draft now.
  function showBackground(index) {
    if (backdrops.has(index)) backdrop(index);
    if (bgView && st.bgPage === index) setBgView();
  }

  // The preview in "Background and colours": the page's background with its values' room.
  function setBgView() {
    const other = backdrops.get(st.bgPage);
    bgView.set(backgroundSpec(st.bgPage, (other && other.occupied) || []));
    colorThumb.style.background = themeOf(st.draft, st.draft.pages[st.bgPage]).background;
  }

  // The tab of "Background" that is open for a page with background `b`: the one looked at, else
  // that of its own background. Colour, Picture and GIF are tabs to choose in: looking at one
  // changes nothing, choosing in it does (chooseBackground).
  function shownKind(b) {
    return looked ? looked.kind : ownKind(b);
  }

  // What background `b` is: 'theme', or the kind of its file.
  function ownKind(b) {
    if (b.type === 'theme') return 'theme';
    const f = bgFiles && !bgFiles.then && bgFiles.files.find((x) => x.id === b.file);
    return f ? kindOf(f) : b.type;
  }

  // Page `index` gets what was chosen in a tab, or was uploaded: `next` is its type and file.
  function chooseBackground(index, next) {
    looked = null;
    setBackground(index, next);
  }

  // Everything about the background of one page: colour, picture or GIF, and the animal.
  function backgroundParts(index) {
    const d = st.draft;
    const page = d.pages[index];
    const b = normalizeBackground(page.background);
    if (!bgView) bgView = createBackgroundView();
    setBgView();
    const parts = [];
    if (d.pages.length > 1) {
      parts.push(h('div', { 'data-keep': 'bg-page' }, field('Page', segmented(
        d.pages.map((_, j) => ({ value: j, label: `Page ${j + 1}` })), index,
        (j) => { st.bgPage = j; bgPick.clear(); keepPlace(render); }, { wrap: true }))));
    }
    parts.push(h('div', { class: 'bg-preview' },
      h('div', { class: 'page-preview screen-stack' }, bgView.el, screenPreview(screenInfo()))));
    // Right under the preview, so what the animal does can be seen.
    if (b.animal) {
      parts.push(h('div', { class: 'row wrap-row bg-try', 'data-keep': 'bg-try' }, h('span', { class: 'small muted' }, 'Try it:'),
        TRIES[b.animal].map(([joke, label]) => h('button', { type: 'button', class: 'small', onclick: () => bgView.joke(joke) }, label)),
        h('button', { type: 'button', class: 'small', onclick: () => tryMood({ rpm: 800 }) }, 'Idling'),
        h('button', { type: 'button', class: 'small', onclick: () => tryMood({ rpm: 7000 }) }, 'High RPM'),
        h('button', { type: 'button', class: 'small', onclick: () => tryMood({ rpm: 7000, flash: true }) }, 'Shift lights')));
    }
    const kind = shownKind(b);
    parts.push(h('div', { 'data-keep': 'bg-type' }, field('Background', segmented(BACKGROUND_TYPES, kind, (type) => {
      bgPick.clear();
      looked = { page: index, kind: type };
      keepPlace(render);
    }, { wrap: true }))));
    if (kind === 'theme') {
      const on = !usesFile(b);
      parts.push(
        h('div', { class: 'bg-files', 'data-keep': 'bg-files' },
          bgTile(on, colorThumb, 'Colour', () => chooseBackground(index, { type: 'theme' }))),
        h('p', { class: 'small muted' }, on ? 'The page shows the background colour above.'
          : `The page shows a ${ownKind(b) === 'gif' ? 'GIF' : 'picture'}. Tap the colour to show the background colour above instead.`));
    } else {
      parts.push(...fileParts(index, b, kind === 'gif'));
    }
    const sizeLabel = h('span', null, `Size: ${ANIMAL_SIZES[b.animalSize - 1]}`);
    const size = h('input', {
      type: 'range', min: 1, max: ANIMAL_SIZES.length, step: 1, value: String(b.animalSize), 'aria-label': 'Animal size',
      oninput: () => {
        sizeLabel.textContent = `Size: ${ANIMAL_SIZES[Number(size.value) - 1]}`;
        setBackground(index, { animalSize: Number(size.value) }, true);
      },
      onchange: () => setBackground(index, { animalSize: Number(size.value) }),
    });
    parts.push(h('div', { 'data-keep': 'bg-animal' }, field('Animal', segmented(CRITTER_ANIMALS, b.animal,
      (animal) => setBackground(index, { animal }), { wrap: true }))));
    if (b.animal) {
      parts.push(h('label', { class: 'field', 'data-keep': 'bg-size' }, sizeLabel, size,
        h('div', { class: 'row between small muted' }, h('span', null, ANIMAL_SIZES[0]), h('span', null, ANIMAL_SIZES[ANIMAL_SIZES.length - 1]))));
    }
    parts.push(h('p', { class: 'small muted' }, b.animal
      ? 'It walks between your values and now and then does something funny; behind a value it goes under it. It dozes when the engine is off or idling, holds on at high RPM and is startled by the shift lights. The values come first: when the screen is busy the animal skips a step, the needle never does.'
      : 'A raccoon, cat or monkey from the startup screen can live on this page.'));
    const same = d.pages.every((p) => canonical(p.background || null) === canonical(page.background || null));
    if (d.pages.length > 1) {
      parts.push(h('div', { class: 'row' }, h('button', {
        type: 'button', class: 'small', disabled: same,
        onclick: () => {
          for (const p of d.pages) {
            if (page.background) p.background = clone(page.background);
            else delete p.background;
          }
          changed({ pages: false, editor: true, look: true });
          toast('Every page has this background now.', 'ok');
        },
      }, 'Use this background on every page')));
    }
    return parts;
  }

  // "Still while driving": for every page, shown when a page has something that moves.
  function stillParts() {
    const d = st.draft;
    const moves = d.pages.some((p) => {
      const b = normalizeBackground(p.background);
      return b.animal || (b.type === 'gif' && b.file);
    });
    if (!moves) return [];
    const still = { ...STILL, ...(d.stillWhileDriving || {}) };
    const setStill = (next) => {
      const v = { ...still, ...next };
      if (v.enabled === STILL.enabled && v.speed === STILL.speed && v.rpm === STILL.rpm) delete d.stillWhileDriving;
      else d.stillWhileDriving = v;
      changed({ pages: false, editor: false, look: true });
    };
    const row = switchRow('Still while driving', still.enabled, async (on) => {
      if (!on && !(await ask(STILL_OFF))) {
        row.querySelector('input').checked = true;
        return;
      }
      setStill({ enabled: on });
    }, 'For every page: above this speed the background stops moving (above this RPM when there is no speed). On unless you turn it off.');
    const parts = [h('h3', null, 'While driving'), h('div', { 'data-keep': 'bg-still' }, row)];
    if (still.enabled) {
      const num = (label, value, max, k, unit = null) => {
        const shown = String(Math.round(shownNumber(unit, value)));
        const input = h('input', {
          type: 'number', inputMode: 'numeric', min: 0, max, step: 1, value: shown,
          onchange: () => {
            const v = Math.round(ownNumber(unit, Number(input.value)));
            if (Number.isFinite(v)) setStill({ [k]: Math.max(0, Math.min(max, v)) });
            else input.value = shown;
          },
        });
        return field(label, input);
      };
      const unit = shownUnit('speed', d);
      parts.push(h('div', { class: 'grid2' }, num(`Speed (${unit ? unit.text : 'km/h'})`, still.speed, 300, 'speed', unit), num('RPM', still.rpm, 20000, 'rpm')));
    }
    return parts;
  }

  let moodTimer = 0;
  function tryMood(input) {
    const mood = { rpm: input.rpm, speed: null, flash: !!input.flash };
    previewCar(carMood(mood));
    clearTimeout(moodTimer);
    moodTimer = setTimeout(() => previewCar(null), 6000);
  }

  // The pictures (`gif` false) or GIFs for page `i`, whose background is `b`: what is on the
  // dashboard, upload a new one, darken.
  function fileParts(i, b, gif) {
    const parts = [];
    const files = bgFiles && !bgFiles.then ? bgFiles : null;
    if (!files) loadBgFiles();
    const u = bgPick.state && bgPick.state.page === i && bgPick.state.gif === gif ? bgPick.state : null;
    const screen = screenOf(st.device);
    const pickInput = h('input', {
      type: 'file', accept: gif ? '.gif,image/gif' : 'image/*', hidden: true,
      onchange: () => {
        if (!pickInput.files[0]) return;
        bgPick.choose(pickInput.files[0], { screen, fit: 'fill', maxMs: BG_GIF_MS, still: !gif, tag: { page: i, gif } });
      },
    });
    if (u) {
      parts.push(...bgPick.view(screen, () => uploadBackground(i)));
    } else {
      const list = files ? files.files.filter((f) => kindOf(f) === (gif ? 'gif' : 'picture')) : [];
      if (files && files.error) parts.push(h('p', { class: 'small warn-text' }, 'The pictures on the dashboard could not be listed.'));
      if (list.length) {
        parts.push(h('div', { class: 'bg-files', 'data-keep': 'bg-files' }, list.map((f) => bgFileTile(i, f, f.id === b.file))));
      }
      parts.push(h('div', { class: 'row', 'data-keep': 'bg-choose' },
        h('button', { type: 'button', onclick: () => pickInput.click() }, gif ? 'Choose a GIF' : 'Choose a picture'), pickInput),
      h('p', { class: 'small muted' }, files
        ? `${gif ? 'An animated GIF from your phone loops on the screen at its own speed, at most 30 frames a second. Behind a large gauge it may skip frames.' : 'A photo or logo from your phone.'} It is made to fit here, then uploaded. ${files.files.length === 1 ? 'There is 1 picture or GIF' : `There are ${files.files.length} pictures and GIFs`} on the dashboard${files.free !== undefined ? `, ${kb(files.free)} free` : ''}. Pages can share one.`
        : 'Looking on the dashboard…'));
    }
    if (usesFile(b) || u) {
      const label = h('span', null, `Darken: ${b.darken} %`);
      const darken = h('input', {
        type: 'range', min: 0, max: MAX_DARKEN, step: 5, value: String(b.darken), 'aria-label': 'Darken',
        oninput: () => {
          label.textContent = `Darken: ${darken.value} %`;
          setBackground(i, { darken: Number(darken.value) }, true);  // the previews follow at once
        },
        onchange: () => setBackground(i, { darken: Number(darken.value) }),
      });
      parts.push(h('label', { class: 'field', 'data-keep': 'bg-darken' }, label, darken));
    }
    parts.push(h('div', { class: 'banner banner-warn small' },
      'An AMOLED screen can burn in: a still, bright picture leaves a shadow after many hours. Darken it, keep Pixel shift on (under Screen), or choose a dark picture.'));
    return parts;
  }

  // One thing to choose as the background: its small picture and name, `more` under it.
  function bgTile(on, pic, name, onclick, more = null) {
    return h('div', { class: `bg-file${on ? ' on' : ''}` },
      h('button', { type: 'button', class: 'bg-pick', 'aria-pressed': String(on), onclick },
        pic, h('span', { class: 'small' }, name)),
      more);
  }

  function bgFileTile(i, f, on) {
    const pic = h('canvas', { class: 'bg-thumb', width: 64, height: 64, 'aria-hidden': 'true' });
    loadFirstFrame(f.id, bgVersions.get(f.id) || 0).then((p) => {
      const c = pic.getContext('2d');
      c.imageSmoothingEnabled = false;
      const k = Math.min(64 / p.width, 64 / p.height);
      c.drawImage(p.frame(0), (64 - p.width * k) / 2, (64 - p.height * k) / 2, p.width * k, p.height * k);
    }).catch(() => {});
    return bgTile(on, pic, kindOf(f) === 'gif' ? `GIF ${f.id}` : `Picture ${f.id}`,
      () => chooseBackground(i, { type: kindOf(f), file: f.id }),
      h('button', { type: 'button', class: 'ghost small', onclick: () => removeBackground(f) }, 'Remove'));
  }

  // Deletes stored file `f` from the dashboard. Pages that show it get their colour at once, in
  // the saved settings too: the dashboard never points at a file that is gone, and its place is
  // free for the next upload. Other unsaved changes stay in the draft.
  function fileOf(page) {
    const b = normalizeBackground(page.background);
    return usesFile(b) ? b.file : 0;
  }

  async function removeBackground(f) {
    const d = st.draft;
    const pages = d.pages.map((p, j) => j).filter((j) => fileOf(d.pages[j]) === f.id);
    const n = pages.length;
    const placed = dropPicture(clone(d), f.id);
    const pageNames = (list) => (list.length === 1 ? `Page ${list[0] + 1}`
      : `Pages ${list.slice(0, -1).map((j) => j + 1).join(', ')} and ${list[list.length - 1] + 1}`);
    const yes = await ask({
      title: `Remove ${kindOf(f) === 'gif' ? 'GIF' : 'Picture'} ${f.id}?`,
      body: `${[
        n ? `${pageNames(pages)} ${n === 1 ? 'shows' : 'show'} it. ${n === 1 ? 'That page gets' : 'Those pages get'} the background colour instead.` : '',
        placed.length ? `${pageNames(placed)} ${placed.length === 1 ? 'has' : 'have'} it between the values: it is taken off.` : '',
      ].filter(Boolean).join(' ') || 'No page uses it.'} It is deleted from the dashboard.`,
      ok: 'Remove',
      danger: true,
    });
    if (yes) await hold(() => removeNow(f));
  }

  async function removeNow(f) {
    try {
      await latest();  // what is saved below has everything that another phone saved
      await api('DELETE', `/api/background/${f.id}`);
    } catch (e) {
      toast(e.message, 'bad');
      return;
    }
    const draft = st.draft;
    const shows = draft.pages.map((p, j) => j).filter((j) => fileOf(draft.pages[j]) === f.id);
    // The list that was looked at stays, also when the page shown here lost its file.
    looked = {
      page: st.bgPage,
      kind: shownKind(normalizeBackground(draft.pages[st.bgPage] && draft.pages[st.bgPage].background)),
    };
    const base = clone(st.base);
    if (dropFile(base, f.id)) {
      try {
        await saveBase(base);
      } catch (e) {
        toast(`It is removed, but the pages that showed it still point at it: save to give them their colour. ${e.message}`, 'bad', 8000);
      }
    }
    const dropped = dropFile(st.draft, f.id);
    forgetBackgroundFile(f.id);
    bgVersions.set(f.id, (bgVersions.get(f.id) || 0) + 1);
    await loadBgFiles(true);  // first: drawn with the old list, its small preview would ask for it
    changed({ pages: dropped, editor: dropped, look: true });  // also when only what is saved changed
    for (const j of shows) showBackground(j);
    showBackground(st.bgPage);
  }

  // The pages of `cfg` that show file `id` get their colour, an animal stays; items with it are taken off.
  // True when there was one.
  function dropFile(cfg, id) {
    let any = dropPicture(cfg, id).length > 0;
    for (const p of (cfg && cfg.pages) || []) {
      const b = normalizeBackground(p.background);
      if (!usesFile(b) || b.file !== id) continue;
      const stored = storedBackground({ ...b, type: 'theme', file: '' });
      if (stored) p.background = stored;
      else delete p.background;
      any = true;
    }
    return any;
  }

  // File `id` is another one now.
  async function uploaded(id) {
    forgetBackgroundFile(id);
    bgVersions.set(id, (bgVersions.get(id) || 0) + 1);
    await loadBgFiles(true);
  }

  // The pictures on the dashboard, for those that are placed on a page (item_art.js).
  const pictures = {
    screen: () => screenOf(st.device),
    // A promise of the pictures that are there: [{ id, ... }].
    list: async (again = false) => {
      await loadBgFiles(again);
      if (bgFiles.error) throw new Error('The pictures on the dashboard could not be listed.');
      return bgFiles.files.filter((f) => kindOf(f) === 'picture');
    },
    version: (id) => bgVersions.get(id) || 0,
    freePlace: () => uploadTarget(-1),
    taken: () => filesInUse(-1),
    uploaded,
  };

  async function uploadBackground(index) {
    st.uploadPage = st.draft.pages[index];  // it can be moved or deleted before the upload is done
    await loadBgFiles(true);  // another phone may have taken a place
    if (bgFiles.error) {
      bgPick.fail('The pictures on the dashboard could not be listed, so there is no telling which place is free. Try again.');
      return;
    }
    const type = bgPick.state.gif ? 'gif' : 'picture';
    const id = uploadTarget(bgPick.state.page);
    if (!id) {
      bgPick.fail(`All ${BACKGROUND_FILES.length} places for pictures are used by other pages. Give a page another background first, or let pages share a picture.`);
      return;
    }
    if (!(await bgPick.send(`/api/background/${id}`))) return;
    await uploaded(id);
    if (!el.isConnected) {
      toast('The upload is done. Choose the picture on the Display tab, under "Background and colours".', 'ok', 8000);
      return;
    }
    const page = st.draft.pages.indexOf(st.uploadPage);
    if (page < 0) {
      toast('The upload is done, but its page is gone. Choose the picture for another page, under "Background and colours".', 'ok', 8000);
      return;
    }
    chooseBackground(page, { type, file: id });
    toast('Uploaded. Save to show it on the screen.', 'ok');
  }

  // "Background and colours": the colours of every page, and each page's background.
  let drawnFor = '';  // backgroundsKey() when the card was drawn
  function backgroundsKey() {
    return st.draft.pages.map((p) => canonical(p.background || null)).join('|');
  }

  function render() {
    const d = st.draft;
    drawnFor = backgroundsKey();
    const theme = themeOf(d);
    st.bgPage = Math.max(0, Math.min(st.bgPage, d.pages.length - 1));
    if (looked && looked.page !== st.bgPage) looked = null;  // another page opens with its own background
    const colorInputs = THEME_FIELDS.map(([key, label]) => {
      const input = h('input', {
        type: 'color', value: theme[key].toLowerCase(), 'aria-label': label,
        oninput: () => {
          d.theme = { ...theme, ...(d.theme || {}), [key]: input.value.toUpperCase() };
          changed({ pages: false, editor: false });
          if (key === 'background') showBackground(st.bgPage);
        },
      });
      return h('label', { class: 'row', style: { gap: '8px' } }, input, h('span', null, label));
    });
    replace(el,
      h('summary', null, 'Background and colours'),
      h('div', { class: 'stack' },
        h('h3', null, 'Colours'),
        h('p', { class: 'small muted' }, 'For every page: the background and the numbers, labels, units and bars of the values. Gauges have their colours in their look: tap a gauge on a "Your own" page.'),
        h('div', { class: 'row', style: { gap: '14px' } }, colorInputs),
        h('div', { class: 'row', 'data-keep': 'theme-reset' }, h('button', { class: 'small', onclick: () => { d.theme = { ...DEFAULT_THEME, needle: theme.needle }; changed({ pages: false, editor: true, look: true }); } }, 'Default colours')),
        h('h3', null, 'Page background'),
        ...backgroundParts(st.bgPage),
        ...stillParts()));
  }

  return { el, render, backdrop, pictures, stale: () => backgroundsKey() !== drawnFor };
}
