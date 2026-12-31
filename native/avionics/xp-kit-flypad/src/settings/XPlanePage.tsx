/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: what this aircraft can change in the simulator for the computer it runs on and for the pilot's
 * view. Each group of rows is a file of its own beside this one. */
import React from 'react';
import { t } from '@efb/Localization/translation';
import { SettingsPage } from '@efb/Settings/Settings';
import { DisplaySettings } from './Display';
import { CabinSettings } from './Cabin';
import { FrameTestSettings } from './FrameTest';
import { TextureSettings } from './Textures';
import { HeadMovementSettings } from './HeadMovement';
import { TaxiCameraSettings } from './TaxiCamera';
import { WindowGlassSettings } from './WindowGlass';

export const XPlanePage: React.FC = () => (
  <SettingsPage name={t('XP.Settings.XPlane.Title')}>
    <DisplaySettings />
    <CabinSettings />
    <FrameTestSettings />
    <TextureSettings />
    <HeadMovementSettings />
    <TaxiCameraSettings />
    <WindowGlassSettings />
  </SettingsPage>
);
