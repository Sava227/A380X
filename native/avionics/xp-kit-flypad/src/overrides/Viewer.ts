/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire's access to the pilot's own files, here through the aircraft plugin (charts.ts) instead of SimBridge. */
import { chartAddress, chartFolder, ChartFile } from '@xp/charts';

const names = async (kind: ChartFile['kind']): Promise<string[]> =>
  (await chartFolder()).files.filter((file) => file.kind === kind).map((file) => file.name);

export class Viewer {
  static getPDFPageUrl(filename: string, pageNumber: number, signal?: AbortSignal): Promise<string> {
    return chartAddress(filename, pageNumber, signal);
  }

  static getImageUrl(filename: string, signal?: AbortSignal): Promise<string> {
    return chartAddress(filename, 1, signal);
  }

  static async getPDFPageNum(filename: string): Promise<number> {
    return Math.max(1, (await chartFolder()).files.find((file) => file.name === filename)?.pages ?? 1);
  }

  static getPDFList(): Promise<string[]> {
    return names('PDF');
  }

  static getImageList(): Promise<string[]> {
    return names('IMAGE');
  }
}
