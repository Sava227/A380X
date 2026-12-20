/* SPDX-License-Identifier: GPL-3.0-or-later
 * For the onBlur of FlyByWire's number fields: passes on the number the pilot has typed, which the field has
 * corrected to its limits. An emptied field changes nothing. */
export const typed = (set: (value: number) => void) => (text: string): void => {
  const value = Number.parseFloat(text);
  if (!Number.isNaN(value)) set(value);
};
