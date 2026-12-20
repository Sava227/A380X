/* SPDX-License-Identifier: GPL-3.0-or-later
 * Status bar and Quick Controls: no SimBridge and no link to FlyByWire's troubleshooting of MSFS; "Align ADIRS" is the aircraft's own quick alignment, which says why when it
 * cannot align. The cabin lighting row goes with its setting (patches/settings.mjs). */
const BAR = 'fbw-common/src/systems/instruments/src/EFB/StatusBar';

export default {
  patches: {
    [`${BAR}/StatusBar.tsx`]: [
      ['  const hasTroubleshootingIssue = fileHashMismatches.length > 0 || troubleshootingLog.length > 0;\n', '  const hasTroubleshootingIssue = false;\n'],
      ['  const [simBridgeConnected, setSimBridgeConnected] = useState(false);\n\n  useInterval(() => {\n'
        + '    setSimBridgeConnected(ClientState.getInstance().isConnected());\n  }, 1_000);\n\n', ''],
      ['    setSimBridgeConnected(ClientState.getInstance().isConnected());\n\n    const interval', '    const interval'],
      ["        <TooltipWrapper\n          text={simBridgeConnected ? t('StatusBar.TT.ConnectedToLocalApi') : t('StatusBar.TT.DisconnectedFromLocalApi')}\n        >\n"
        + '          {simBridgeConnected ? <Wifi size={26} /> : <WifiOff size={26} />}\n        </TooltipWrapper>\n\n', ''],
    ],
    [`${BAR}/QuickControls.tsx`]: [
      ["import { AircraftContext } from '@flybywiresim/flypad';\n", "import { AircraftContext } from '@flybywiresim/flypad';\nimport { post } from '@xp/bridge';\n"],
      ['  const [adirsAlignTimeSimVar, setAdirsAlignTimeSimVar] = useSimVar(\n'
        + "    'L:A32NX_CONFIG_ADIRS_IR_ALIGN_TIME',\n    'Enum',\n    Number.MAX_SAFE_INTEGER,\n  );\n", ''],
      ["  const [, setSimbridgeEnabled] = usePersistentProperty('CONFIG_SIMBRIDGE_ENABLED', 'AUTO ON');\n\n"
        + '  const [simBridgeClientState, setSimBridgeClientState] = useState<SimBridgeClientState>(\n    ClientState.getInstance().getSimBridgeClientState(),\n  );\n', ''],
      ["    history.push('/settings/flypad');\n", "    history.push('/settings/flypad');\n    setShowQuickControlsPane(false);\n"],
      ['    const previousAlignTimeVar = adirsAlignTimeSimVar;\n    setAdirsAlignTimeSimVar(1);\n    setTimeout(() => {\n'
        + '      setAdirsAlignTimeSimVar(previousAlignTimeVar);\n    }, 500);\n', "    post('adirsalign', 'adirsalign');\n"],
      ['    const previousBoardingRate = boardingRate;\n', "    if (boardingRate === 'INSTANT') return;   /* a second touch would keep it */\n    const previousBoardingRate = boardingRate;\n"],
      ['  const handleResetSimBridgeConnection = () => {\n', '  /* SimBridge\n  const handleResetSimBridgeConnection = () => {\n'],
      ['  const handleToggleOsk = () => {\n', '  */\n  const handleToggleOsk = () => {\n'],
      ['  const simBridgeButtonStyle = useMemo<string>((): string => {\n', '  /* SimBridge\n  const simBridgeButtonStyle = useMemo<string>((): string => {\n'],
      ['  const pauseAtTodStyle = useMemo<string>((): string => {\n', '  */\n  const pauseAtTodStyle = useMemo<string>((): string => {\n'],
      ['  useInterval(() => {\n    setSimBridgeClientState(ClientState.getInstance().getSimBridgeClientState());\n  }, 200);\n\n', ''],
      /* the click, not the press: nothing below the dimmed area gets the rest of the touch */
      ['        onMouseDown={() => setShowQuickControlsPane(false)}\n', '        onClick={() => setShowQuickControlsPane(false)}\n'],
      /* the cockpit's tablets stop at 5 % */
      ['                  min={1}\n', '                  min={5}\n'],
      ['<QuickSettingsToggle onClick={handleAlignADIRS} icon={<Compass size={42} />}>', '<QuickSettingsToggle onClick={handleAlignADIRS} icon={<Compass size={42} />} width={180}>'],
      ['<QuickSettingsToggle onClick={handleInstantBoarding} icon={<PersonCheck size={42} />}>', '<QuickSettingsToggle onClick={handleInstantBoarding} icon={<PersonCheck size={42} />} width={180}>'],
      ['<QuickSettingsToggle onClick={handleToggleOsk} icon={<Keyboard size={42} />} className={oskButtonStyle}>',
        '<QuickSettingsToggle onClick={handleToggleOsk} icon={<Keyboard size={42} />} className={oskButtonStyle} width={180}>'],
      ["          <TooltipWrapper text={t('QuickControls.TT.SimBridge')}>\n", "          {/* SimBridge\n          <TooltipWrapper text={t('QuickControls.TT.SimBridge')}>\n"],
      ["          <TooltipWrapper text={t('QuickControls.TT.OnScreenKeyboard')}>\n", "          */}\n          <TooltipWrapper text={t('QuickControls.TT.OnScreenKeyboard')}>\n"],
    ],
  },
};
