// The web page comes from the dashboard. New firmware (an update, or flashed over USB)
// brings a new page with it, but a page that stays open keeps running the old one, which
// may not know what the new firmware can do. /api/info carries a fingerprint of the page
// the dashboard serves (firmware.web); the first one this page gets is its own.

// Returns a function that takes each fingerprint and says whether the dashboard now serves
// another page than this one.
export function pageBuildWatcher() {
  let own = '';
  return (web) => {
    if (typeof web !== 'string' || !web) return false;  // older firmware without it
    if (!own) own = web;
    return web !== own;
  };
}
