// The web page comes from the dashboard. New firmware (an update, or flashed over USB)
// brings a new page with it, but a page that stays open keeps running the old one, which
// may not know what the new firmware can do. /api/info carries a fingerprint of the page
// the dashboard serves (firmware.web), and the files of a page have it in their address.

// The fingerprint in the address of a file of the page (/v/<build>/js/app.js), or ''.
export function buildOf(address) {
  const m = /\/v\/([0-9a-f]+)\//.exec(address || '');
  return m ? m[1] : '';
}

// Returns a function that takes each fingerprint and says whether the dashboard now serves
// another page than this one. `own`: that of this page; without it, the first one it gets.
export function pageBuildWatcher(own = '') {
  return (web) => {
    if (typeof web !== 'string' || !web) return false;  // older firmware without it
    if (!own) own = web;
    return web !== own;
  };
}
