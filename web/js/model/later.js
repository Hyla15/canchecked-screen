// The files that the page loads later: those of a tab when it is opened, or before that, one after the other, once the
// first tab is there. So the page opens quickly, and a tab at once, also when the dashboard has gone out of reach meanwhile.
//
// index.html has a list for each import("...") in the files that the page starts with (<meta name="later">, made by
// tools/web_page.py): what that needs besides them, in steps, where a file comes after everything it imports. They are
// loaded in that order, instead of leaving it to the import of the tab: Safari never asks again for a file that it did not
// get on behalf of another one, so one lost request would keep a tab closed until the page is reloaded. A file that was
// asked for by itself is asked for again.
export class LaterFiles {
  // `lists`: the content of each <meta>. `get(path)` imports "/js/pages/display.js".
  constructor(lists, get) {
    this.get = get;
    this.tabs = new Map(lists.map((text) => {
      const steps = text.split(',').map((step) => step.split(' '));
      return [/(\w+)\.js$/.exec(text)[1], steps];
    }));
    this.all = null;  // a promise, while loadAll() is busy or once it is done
  }

  // Everything the tab `id` ("display") needs, as fast as it goes. Throws when a file does not come; then it can be called again.
  async load(id) {
    for (const step of this.tabs.get(id) || []) await Promise.all(step.map(this.get));
  }

  // Everything, one file at a time: what the user does meanwhile goes first. Stops at a file that does not come (false);
  // the next call goes on there.
  loadAll() {
    if (!this.all) {
      this.all = this.oneByOne().then(() => true, () => {
        this.all = null;
        return false;
      });
    }
    return this.all;
  }

  async oneByOne() {
    for (const steps of this.tabs.values()) for (const step of steps) for (const path of step) await this.get(path);
  }
}
