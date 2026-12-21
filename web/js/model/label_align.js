// Where the label of a number goes in the row above it: a page's "labelAligns" per slot, a custom
// item's "labelAlign" (as lib/dashcore widget_style.h). The number itself stays in the middle.

export const LABEL_ALIGNS = [
  { value: 'left', label: 'Left', icon: 'alignLeft' },
  { value: 'center', label: 'Middle', icon: 'alignCenter' },
  { value: 'right', label: 'Right', icon: 'alignRight' },
];

export function normalizeAlign(align) {
  return LABEL_ALIGNS.some((a) => a.value === align) ? align : 'center';
}
