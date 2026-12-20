/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire's orchestrator for failures that X-Plane and the aircraft's own models hold: both tablets and X-Plane's own window always
 * show the same state. frame.failures has one [identifier, state] row per failure that this aircraft offers (0 working, 1 armed,
 * 2 failed; a380x_failures.c); the names are in overrides/a380-failures.ts. */
import { getFrame } from '@xp/bridge';
import type { AtaChapterNumber } from '../ata';

export interface Failure {
  ata: AtaChapterNumber;
  identifier: number;
  name: string;
}

export type FailureDefinition = [AtaChapterNumber, number, string];

const variable = (identifier: number): string => `L:XP_FAILURE_${identifier}`;

export class FailuresOrchestrator {
  private readonly failures: Failure[];

  private offered: Failure[];

  constructor(failures: FailureDefinition[]) {
    this.failures = failures.map(([ata, identifier, name]) => ({ ata, identifier, name }));
    this.offered = this.failures;
  }

  /** X-Plane and the plugin pass the failures on to the aircraft. */
  update(): void {}

  async activate(identifier: number): Promise<void> {
    await SimVar.SetSimVarValue(variable(identifier), 'Bool', 1);
  }

  async deactivate(identifier: number): Promise<void> {
    await SimVar.SetSimVarValue(variable(identifier), 'Bool', 0);
  }

  isActive(identifier: number): boolean {
    return SimVar.GetSimVarValue(variable(identifier), 'Bool') === 1;
  }

  /** Only those the plugin offers. The same list is returned as long as nothing changed. */
  getAllFailures(): Readonly<Readonly<Failure>[]> {
    const rows = getFrame()?.failures;
    if (!rows) return this.offered;
    const known = new Set(rows.map(([identifier]: [number, number]) => identifier));
    const offered = this.failures.filter(({ identifier }) => known.has(identifier));
    if (offered.length !== this.offered.length || offered.some((failure, i) => failure !== this.offered[i])) this.offered = offered;
    return this.offered;
  }

  getActiveFailures(): Set<number> {
    return new Set((getFrame()?.failures ?? []).filter(([, state]: [number, number]) => state === 2).map(([identifier]: [number, number]) => identifier));
  }
}
