/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flyPad's frame: this aircraft's own pages and their toolbar buttons (src/shell.tsx), the page commands, and
 * telling the plugin whether the tablet is on. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
export default {
  patches: {
    [`${EFB}/Efb.tsx`]: [
      ["import { setFileHashMismatches } from './Store/features/fileHashes';", "import { setFileHashMismatches } from './Store/features/fileHashes';\nimport { reportScreen } from '@xp/bridge';\nimport { ownPages, PageCommands } from '@xp/shell';"],
      ['  const [powerState, setPowerState] = useState<PowerStates>(PowerStates.SHUTOFF);\n',
        '  const [powerState, setPowerState] = useState<PowerStates>(PowerStates.SHUTOFF);\n  useEffect(() => reportScreen(powerState === PowerStates.LOADED || powerState === PowerStates.LOADING), [powerState]);\n'],
      /* the installer checks this aircraft's files */
      ['checkFileHashes(hashFile, hashSeed).then((mismatches) => dispatch(setFileHashMismatches(mismatches)));', 'dispatch(setFileHashMismatches([]));'],
      ['                <ToolBar />\n', '                <ToolBar />\n                <PageCommands />\n'],
      ['                    <Route path="/presets" component={Presets} />\n',
        '                    <Route path="/presets" component={Presets} />\n                    {ownPages.map((page) => <Route key={page.path} path={page.path} component={page.component} />)}\n'],
    ],
    /* one key listener per field, not one more with every picture: the tablets stay on for a whole flight */
    [`${EFB}/UtilComponents/Form/SimpleInput/SimpleInput.tsx`]: [
      [`  getRootElement().addEventListener('keypress', (event: KeyboardEvent) => {
    // 'keyCode' is deprecated but 'key' is not supported in MSFS
    if (event.keyCode === 13) {
      blurInputField();
    }
  });
`, `  useEffect(() => {
    const root = getRootElement();
    const onKeypress = (event: KeyboardEvent) => {
      if (event.keyCode === 13) blurInputField();
    };
    root.addEventListener('keypress', onKeypress);
    return () => {
      root.removeEventListener('keypress', onKeypress);
      if (lifted.current) dispatch(setOffsetY(0));
    };
  }, []);
`],
      /* a page left with the on-screen keyboard open (power, a hardware button) must not leave the tablet's picture shifted up */
      ['  const inputRef = useRef<HTMLInputElement>(null);\n', '  const inputRef = useRef<HTMLInputElement>(null);\n  const lifted = useRef(false);\n'],
      ['          dispatch(setOffsetY(offset));\n', '          lifted.current = true;\n          dispatch(setOffsetY(offset));\n'],
      ['    setFocused(false);\n    setOSKOpen(false);\n', '    lifted.current = false;\n    setFocused(false);\n    setOSKOpen(false);\n'],
    ],
    [`${EFB}/ToolBar/ToolBar.tsx`]: [
      ["import { TooltipWrapper } from '../UtilComponents/TooltipWrapper';", "import { TooltipWrapper } from '../UtilComponents/TooltipWrapper';\nimport { ownPages } from '@xp/shell';"],
      ['        <Sliders size={35} />\n      </ToolBarButton>\n',
        '        <Sliders size={35} />\n      </ToolBarButton>\n      {ownPages.map(({ path, title, Icon }) => (\n        <ToolBarButton key={path} to={path} tooltipText={t(title)}>\n          <Icon size={35} />\n        </ToolBarButton>\n      ))}\n'],
    ],
  },
};
