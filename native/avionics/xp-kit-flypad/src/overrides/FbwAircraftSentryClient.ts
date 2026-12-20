/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire's crash telemetry is left out: the tablet page has no network access and sends nothing. */
export const SENTRY_CONSENT_KEY = 'SENTRY_CONSENT';

export enum SentryConsentState {
  Unknown = 'Unknown',
  Given = 'Given',
  Refused = 'Refused',
}

export class FbwAircraftSentryClient {
  onInstrumentLoaded(): Promise<boolean> { return Promise.resolve(false); }
}
