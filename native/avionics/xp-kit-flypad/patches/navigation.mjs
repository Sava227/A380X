/* SPDX-License-Identifier: GPL-3.0-or-later
 * Navigation & Charts: the pilot's own chart files ("Local Files") and the pinned charts. The other chart services of
 * FlyByWire's page (LIDO, FAA, Navigraph) exist only in MSFS. Our parts are in src/charts.ts and src/navigation.tsx. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
const LOCAL = `${EFB}/Navigation/Pages/LocalFilesPage`;
export default {
  patches: {
    [`${EFB}/Store/features/navigationPage.ts`]: [
      ['  provider: ChartProvider.LIDO,\n', '  provider: ChartProvider.LOCAL_FILES,\n'],
      ["    selectedTabType: 'PDF',\n", "    selectedTabType: 'BOTH',\n"],
      ['    chartTypeIndex: 0,\n', '    chartTypeIndex: LocalChartCategoryToIndex.BOTH,\n'],
    ],
    [`${EFB}/Navigation/Navigation.tsx`]: [
      ["import { MsfsChartPage } from './Pages/MsfsChartPage/MsfsChartUtils';\n",
        "import { MsfsChartPage } from './Pages/MsfsChartPage/MsfsChartUtils';\nimport { isNewView, wholePage } from '@xp/navigation';\n"],
      [`  { name: 'LIDO', alias: '', component: <LidoChartPage />, associatedTab: NavigationTab.LIDO },
  { name: 'FAA', alias: '', component: <FaaChartPage />, associatedTab: NavigationTab.FAA },
  { name: 'Navigraph', alias: '', component: <NavigraphPage />, associatedTab: NavigationTab.NAVIGRAPH },
`, ''],
      [`    navigationTabs[0].alias = t('NavigationAndCharts.Msfs.Lido');
    navigationTabs[1].alias = t('NavigationAndCharts.Msfs.Faa');
    navigationTabs[2].alias = t('NavigationAndCharts.Navigraph.Title');
    navigationTabs[3].alias = t('NavigationAndCharts.LocalFiles.Title');
    navigationTabs[4].alias = t('NavigationAndCharts.PinnedCharts.Title');
`, `    navigationTabs[0].alias = t('NavigationAndCharts.LocalFiles.Title');
    navigationTabs[1].alias = t('NavigationAndCharts.PinnedCharts.Title');
`],
      /* the viewer shows a local file, which FlyByWire's does not know; its picture is complete when it gets here */
      [`      url = msfsLightUrl;
    } else {
      url = null;
    }
    return url;
  }, [provider, navigraphChartLightBlob, msfsLightUrl]);
`, `      url = msfsLightUrl;
    } else if (provider === ChartProvider.LOCAL_FILES) {
      url = chartLinks.light || null;
    } else {
      url = null;
    }
    return url;
  }, [provider, navigraphChartLightBlob, msfsLightUrl, chartLinks]);
`],
      ['    setLoading(true);\n', '    setLoading(provider !== ChartProvider.LOCAL_FILES);\n'],
      ['chartDimensions.height = node.height;', 'chartDimensions.height = node.naturalHeight;'],
      ['chartDimensions.width = node.width;', 'chartDimensions.width = node.naturalWidth;'],
      [`  }, [chartRef, chartDimensions]);
`, `    if (
      provider === ChartProvider.LOCAL_FILES && ref.current && width && height &&
      isNewView(\`\${chartId} \${width}x\${height} \${isFullScreen}\`)
    ) {
      const whole = wholePage(ref.current, width, height, chartRotation);
      transformRef.current?.setTransform(whole.positionX, whole.positionY, whole.scale, 0);
      dispatch(editTabProperty({ tab: currentTab, chartPosition: whole }));
    }
  }, [chartRef, chartDimensions, isFullScreen]);
`],
      /* the chart stays where it is released (FlyByWire asks for that with an option this library does not read), and
       * the position also counts when the last zoom came from a button or the wheel */
      ['  const planeRef = useRef(null);\n', `  const planeRef = useRef(null);
  const lastPosition = useRef(chartPosition);
  useEffect(() => () => { dispatch(editTabProperty({ tab: currentTab, chartPosition: lastPosition.current })); }, []);
`],
      ['        velocityAnimation={{\n', `        panning={{ velocityDisabled: true }}
        onTransformed={(_, { positionX, positionY, scale }) => { lastPosition.current = { positionX, positionY, scale }; }}
        velocityAnimation={{
`],
      ['                    if (chartRef.current && ref.current) {\n', '                    if (chartRef.current && ref.current && provider !== ChartProvider.LOCAL_FILES) {\n'],
      ['wrapperStyle={{ height: ref.current?.clientHeight, width: ref.current?.clientWidth }}', "wrapperStyle={{ height: '100%', width: '100%' }}"],
      /* one picture for day and night: the night one is drawn inverted */
      ['(provider === ChartProvider.NAVIGRAPH || provider === ChartProvider.FAA || provider === ChartProvider.LIDO);',
        '(provider === ChartProvider.NAVIGRAPH || provider === ChartProvider.FAA || provider === ChartProvider.LIDO || provider === ChartProvider.LOCAL_FILES);'],
      [`                        className="absolute left-0 w-full select-none transition duration-100"
                        draggable={false}
                        src={chartLightUrl}
`, `                        className={\`absolute left-0 w-full select-none transition duration-100 \${provider === ChartProvider.LOCAL_FILES && 'bg-white'}\`}
                        style={provider === ChartProvider.LOCAL_FILES && !usingLightTheme ? { filter: 'invert(0.9) hue-rotate(180deg)' } : undefined}
                        draggable={false}
                        src={chartLightUrl}
`],
    ],
    [`${LOCAL}/LocalFileChartUI.tsx`]: [
      ["import { ChartViewer } from '../../Navigation';\n", "import { ChartViewer } from '../../Navigation';\nimport { inFolderOrder, listStatus, MapButtons, RefreshButton } from '@xp/navigation';\n"],
      [`    } catch (_err) {
      toast.error('Error encountered while fetching resources.');
`, `    } catch (error) {
      toast.error(error.message, { toastId: 'chart-folder', autoClose: 7000 });
`],
      ["      return t('NavigationAndCharts.ShowingAllItems');\n", '      return listStatus();\n'],
      /* a pinned chart fills the search with its name: one touch empties it again, as on the ATC page */
      [`                className={\`w-full shrink uppercase \${simbriefDataLoaded && 'rounded-r-none'}\`}
                onChange={handleIcaoChange}
              />
`, `                className={\`w-full shrink uppercase \${(simbriefDataLoaded || searchQuery) && 'rounded-r-none'}\`}
                onChange={handleIcaoChange}
              />
              {searchQuery && (
                <button
                  type="button"
                  className={\`flex items-center self-stretch border-2 border-utility-red px-3 text-utility-red transition duration-100 hover:bg-utility-red hover:text-theme-body \${!simbriefDataLoaded && 'rounded-r-md'}\`}
                  onClick={() => handleIcaoChange('')}
                >
                  X
                </button>
              )}
`],
      ['charts: [...charts.pdfs, ...charts.images] }', 'charts: inFolderOrder([...charts.pdfs, ...charts.images]) }'],
      [`                {getStatusBarText()}
              </div>
`, `                {getStatusBarText()}
              </div>
              <RefreshButton onRefreshed={() => handleIcaoChange(searchQuery)} />
`],
      ['<ScrollableContainer className="mt-5" height={42.75}>', '<ScrollableContainer className="mt-5" height={32.75}>'],
      ['              </ScrollableContainer>\n', '              </ScrollableContainer>\n\n              <MapButtons />\n'],
    ],
    [`${LOCAL}/LocalFileChartSelector.tsx`]: [
      ["import { getImageUrl, getPdfUrl } from './LocalFilesPage';\n", "import { getImageUrl, getPdfUrl, shownChart } from './LocalFilesPage';\nimport { NoCharts } from '@xp/navigation';\n"],
      [`        style={{ height: '42.75rem' }}
      >
        <CloudArrowDown`, `        style={{ height: '32.75rem' }}
      >
        <CloudArrowDown`],
      [`        style={{ height: '42.75rem' }}
      >
        <p>{t('NavigationAndCharts.ThereAreNoChartsToDisplay')}</p>
`, `        style={{ height: '32.75rem' }}
      >
        <NoCharts />
`],
      ['  const getChartResourceUrl = async (chart: LocalFileChart): Promise<string> => {\n', '  const getChartResourceUrl = async (chart: LocalFileChart, pin = false): Promise<string> => {\n'],
      ['        return await getPdfUrl(chart.fileName, 1);\n', '        return await getPdfUrl(chart.fileName, 1, pin);\n'],
      ['      return await getImageUrl(chart.fileName);\n', '      return await getImageUrl(chart.fileName, pin);\n'],
      ['    const oldChartId = chartId;\n', ''],
      ['chartId: oldChartId }', 'chartId: shownChart() }'],
      ['Promise.all([getChartResourceUrl(chart), getPagesViewable(chart)])', 'Promise.all([getChartResourceUrl(chart, true), getPagesViewable(chart)])'],
      ['                    .then(([url, numPages]) => {\n', '                    .then(([url, numPages]) => {\n                      if (!isChartPinned(chart.fileName)) return;\n'],
      ["                      toast.error('Unable to generate necessary resource to pin this item.');\n", ''],
      ['            <span>{chart.fileName}</span>\n', '            <span className="[overflow-wrap:anywhere]">{chart.fileName}</span>\n'],
    ],
    [`${EFB}/Navigation/Pages/PinnedChartsPage.tsx`]: [
      ["    [ChartProvider.FAA]: { alias: t('NavigationAndCharts.FAA.Title'), provider: ChartProvider.FAA },\n    [ChartProvider.LIDO]: { alias: t('NavigationAndCharts.LIDO.Title'), provider: ChartProvider.LIDO },\n", ''],
      ["    [ChartProvider.NAVIGRAPH]: { alias: t('NavigationAndCharts.Navigraph.Title'), provider: ChartProvider.NAVIGRAPH },\n", ''],
    ],
  },
  overrides: {
    'fbw-common/src/systems/shared/src/simbridge/components/Viewer.ts': 'overrides/Viewer.ts',
    [`${LOCAL}/LocalFilesPage.tsx`]: 'overrides/LocalFilesPage.tsx',
  },
  texts: {
    'XP.Charts.Refresh': 'Refresh',
    'XP.Charts.Empty': 'No charts yet. Put PNG or JPG files (on a Mac also PDF files) into X-Plane 12 > Output > A380X charts.',
    'XP.Charts.Map': 'X-Plane Map',
    'XP.Charts.MapCurrent': 'Current',
    'XP.Charts.MapLow': 'Low',
    'XP.Charts.MapHigh': 'High',
    'XP.Charts.MapHint': "Opens and closes X-Plane's own map window.",
  },
};
