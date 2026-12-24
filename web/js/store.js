// Unsaved edits survive a reload or a lost connection (sessionStorage: per tab, gone when
// the tab is closed).

export const DISPLAY_DRAFT = 'display';  // of the Display tab; Logs and Profiles change it along with what they save

export function loadDraft(key) {
  try {
    const text = sessionStorage.getItem(`draft.${key}`);
    return text ? JSON.parse(text) : null;
  } catch (e) {
    return null;
  }
}

/** Whether it is kept: with the storage full or blocked the draft only lives in memory. */
export function saveDraft(key, value) {
  try {
    sessionStorage.setItem(`draft.${key}`, JSON.stringify(value));
    return true;
  } catch (e) {
    return false;
  }
}

export function clearDraft(key) {
  try {
    sessionStorage.removeItem(`draft.${key}`);
  } catch (e) {
    // ignore
  }
}
