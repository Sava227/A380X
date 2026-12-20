/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire's crash telemetry is left out: the page has no network and sends nothing. */
export default {
  overrides: {
    'fbw-common/src/systems/shared/src/FbwAircraftSentryClient.ts': 'overrides/FbwAircraftSentryClient.ts',
  },
};
