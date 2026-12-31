/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380X Installer for macOS (FlightCore Simulations). Tabs:
 *   Aircraft  X-Plane 12 folder, installed / latest version, Install / Update / Repair / Reinstall / Uninstall,
 *             progress and an activity log
 *   Liveries  GitHub liveries to install (tick boxes), the user's own liveries, add / remove / open folder
 *   Help      what each button does, links
 * Built without nib files (build.sh). Checks:
 *   --snapshot out.png <tab 0-2> [X-Plane folder]       the window after the version check, saved as PNG
 *   --test-install <X-Plane folder> <path prefix> out.png [update|repair|reinstall|uninstall]
 */
#import <Cocoa/Cocoa.h>
#include <pthread.h>
#include "../core/a3i.h"
#include "../core/a3i_platform.h"

static A3iProgress progress;
static A3iOptions run_options;
static char run_dir[A3I_PATH_MAX];
static volatile int worker_running;

static void *install_worker(void *arg)
{
    (void)arg;
    a3i_install(run_dir, &progress, &run_options);
    worker_running = 0;
    return NULL;
}
static NSString *str(const char *s) { return [NSString stringWithUTF8String:s ? s : ""] ?: @""; }
static NSString *bytes_text(long long b) { char t[32]; a3i_format_bytes(b, t, sizeof(t)); return str(t); }

@interface LiveryRow : NSObject
@property(copy) NSString *name, *previewPath;
@property BOOL github, installed, excluded, wanted;
@property long long size;
@property(strong) NSImage *preview;
@end
@implementation LiveryRow
@end

@interface Installer : NSObject <NSApplicationDelegate, NSWindowDelegate, NSTableViewDataSource, NSTableViewDelegate>
@property(strong) NSWindow *window;
@property(strong) NSTabView *tabs;
/* Aircraft */
@property(strong) NSPopUpButton *folders, *textures;
@property(strong) NSTextField *texturesNote, *installNote;
@property(copy) NSString *texturesFolder;
@property BOOL texturesPicked;          /* the user chose for this folder; else the pop-up shows what is installed */
@property(strong) NSButton *choose, *showFolder, *install, *update, *repair, *reinstall, *uninstall, *cancel;
@property(strong) NSTextField *installedValue, *latestValue, *badge, *locationValue, *status, *detail;
@property(strong) NSProgressIndicator *bar, *spinner;
@property(strong) NSTextView *log;
/* Liveries */
@property(strong) NSTableView *table;
@property(strong) NSTextField *liveryNote;
@property(strong) NSButton *apply, *addLivery, *trashLivery, *openLiveries, *refresh;
@property(strong) NSMutableArray<LiveryRow *> *rows;
/* state */
@property(strong) NSTimer *timer;
@property A3iInfo *info;
@property BOOL checking, keepResult;
@property int shownLog;
@property double lastBytesTime, speed;
@property long long lastBytes;
@property(copy) NSString *snapshotFile, *snapshotFolder, *testFolder, *testOnly, *testMode;
@property int snapshotTab;
@end

@implementation Installer
/* ---- small builders ------------------------------------------------------------------------------ */
- (NSTextField *)label:(NSString *)text in:(NSView *)parent frame:(NSRect)frame size:(CGFloat)size bold:(BOOL)bold
{
    NSTextField *t = [[NSTextField alloc] initWithFrame:frame];
    t.stringValue = text;
    t.bezeled = NO; t.drawsBackground = NO; t.editable = NO; t.selectable = NO;
    t.font = bold ? [NSFont boldSystemFontOfSize:size] : [NSFont systemFontOfSize:size];
    t.lineBreakMode = NSLineBreakByTruncatingMiddle;
    [parent addSubview:t];
    return t;
}
- (NSTextField *)note:(NSString *)text in:(NSView *)parent frame:(NSRect)frame
{
    NSTextField *t = [self label:text in:parent frame:frame size:11 bold:NO];
    t.textColor = NSColor.secondaryLabelColor;
    t.lineBreakMode = NSLineBreakByWordWrapping;
    return t;
}
- (NSButton *)button:(NSString *)title in:(NSView *)parent frame:(NSRect)frame action:(SEL)action
{
    NSButton *b = [[NSButton alloc] initWithFrame:frame];
    b.title = title; b.bezelStyle = NSBezelStyleRounded; b.target = self; b.action = action;
    [parent addSubview:b];
    return b;
}
- (NSBox *)box:(NSString *)title in:(NSView *)parent frame:(NSRect)frame
{
    NSBox *b = [[NSBox alloc] initWithFrame:frame];
    b.title = title; b.titleFont = [NSFont boldSystemFontOfSize:12];
    [parent addSubview:b];
    return b;
}

/* ---- window ------------------------------------------------------------------------------------- */
- (void)buildWindow
{
    NSView *content;
    NSImage *mark = [NSImage imageNamed:@"Mark"];
    NSTabViewItem *item;
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 880, 680)
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                                                backing:NSBackingStoreBuffered defer:NO];
    self.window.title = @"A380X Installer · FlightCore Simulations";
    self.window.delegate = self;
    content = self.window.contentView;
    if (mark) {
        NSImageView *logo = [[NSImageView alloc] initWithFrame:NSMakeRect(24, 606, 52, 60)];
        mark.template = YES;
        logo.image = mark; logo.imageScaling = NSImageScaleProportionallyUpOrDown;
        logo.contentTintColor = NSColor.labelColor;
        [content addSubview:logo];
    }
    [self label:@"A380X for X-Plane 12" in:content frame:NSMakeRect(mark ? 90 : 24, 630, 560, 32) size:24 bold:YES];
    [self label:@"FlightCore Simulations" in:content frame:NSMakeRect(mark ? 91 : 25, 608, 400, 18) size:13 bold:NO].textColor =
        NSColor.secondaryLabelColor;
    {
        NSTextField *v = [self label:@"Installer " A3I_VERSION A3I_STAGE in:content frame:NSMakeRect(660, 636, 196, 18) size:11 bold:NO];
        v.alignment = NSTextAlignmentRight; v.textColor = NSColor.tertiaryLabelColor;
    }
    self.tabs = [[NSTabView alloc] initWithFrame:NSMakeRect(14, 10, 852, 594)];
    [content addSubview:self.tabs];
    item = [[NSTabViewItem alloc] initWithIdentifier:@"aircraft"]; item.label = @"Aircraft";
    [self.tabs addTabViewItem:item];
    item = [[NSTabViewItem alloc] initWithIdentifier:@"liveries"]; item.label = @"Liveries";
    [self.tabs addTabViewItem:item];
    item = [[NSTabViewItem alloc] initWithIdentifier:@"help"]; item.label = @"Help";
    [self.tabs addTabViewItem:item];
    {
        NSRect r = self.tabs.contentRect;
        [self buildAircraft:[self.tabs tabViewItemAtIndex:0].view size:r.size];
        [self buildLiveries:[self.tabs tabViewItemAtIndex:1].view size:r.size];
        [self buildHelp:[self.tabs tabViewItemAtIndex:2].view size:r.size];
    }
    [self.window center];
}

- (void)buildAircraft:(NSView *)v size:(NSSize)s
{
    CGFloat W = s.width, H = s.height, x, bw;
    NSBox *box;
    NSView *b;
    NSScrollView *scroll;
    NSString *titles[5] = {@"Install", @"Update", @"Repair", @"Reinstall", @"Uninstall"};
    NSString *captions[5] = {@"", @"Download only what changed",
                             @"Check every file, fix broken ones", @"Download everything again", @"Remove the A380X files"};
    SEL actions[5] = {@selector(doInstall:), @selector(doUpdate:), @selector(doRepair:), @selector(doReinstall:), @selector(doUninstall:)};
    NSButton *made[5];
    int i;
    [self label:@"X-Plane 12 folder" in:v frame:NSMakeRect(16, H - 34, 300, 18) size:12 bold:YES];
    self.folders = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(12, H - 66, W - 168, 28) pullsDown:NO];
    self.folders.target = self; self.folders.action = @selector(folderChanged:);
    [v addSubview:self.folders];
    self.choose = [self button:@"Choose…" in:v frame:NSMakeRect(W - 150, H - 68, 136, 32) action:@selector(chooseFolder:)];

    H -= 30;                               /* the Textures row: everything below moves down, the log gets shorter */
    box = [self box:@"Status" in:v frame:NSMakeRect(10, H - 212, W - 20, 168)];
    b = box.contentView;
    [self label:@"Installed" in:b frame:NSMakeRect(12, 110, 130, 18) size:12 bold:YES];
    self.installedValue = [self label:@"" in:b frame:NSMakeRect(150, 110, W - 200, 18) size:12 bold:NO];
    [self label:@"Latest on GitHub" in:b frame:NSMakeRect(12, 84, 130, 18) size:12 bold:YES];
    self.latestValue = [self label:@"" in:b frame:NSMakeRect(150, 84, 220, 18) size:12 bold:NO];
    self.badge = [self label:@"" in:b frame:NSMakeRect(370, 84, 360, 18) size:12 bold:YES];
    [self label:@"Textures" in:b frame:NSMakeRect(12, 54, 130, 18) size:12 bold:YES];
    self.textures = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(147, 49, 340, 26) pullsDown:NO];
    [self.textures addItemsWithTitles:@[@"Full size", @"2K: for 8 GB of video memory or less"]];
    self.textures.font = [NSFont systemFontOfSize:12];
    self.textures.target = self; self.textures.action = @selector(texturesChanged:);
    self.textures.toolTip = @"2K: colour textures at most 2048 pixels. The cockpit lettering looks the same from the seat.";
    [b addSubview:self.textures];
    self.texturesNote = [self label:@"" in:b frame:NSMakeRect(496, 54, W - 540, 18) size:12 bold:NO];
    self.texturesNote.textColor = NSColor.systemOrangeColor;
    self.spinner = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(W - 60, 84, 18, 18)];
    self.spinner.style = NSProgressIndicatorStyleSpinning; self.spinner.displayedWhenStopped = NO;
    self.spinner.controlSize = NSControlSizeSmall;
    [b addSubview:self.spinner];
    [self label:@"Location" in:b frame:NSMakeRect(12, 22, 130, 18) size:12 bold:YES];
    self.locationValue = [self label:@"" in:b frame:NSMakeRect(150, 22, W - 350, 18) size:12 bold:NO];
    self.showFolder = [self button:@"Show in Finder" in:b frame:NSMakeRect(W - 190, 14, 150, 32) action:@selector(showInFinder:)];

    x = 12; bw = (W - 24) / 5;
    for (i = 0; i < 5; ++i) {
        NSTextField *caption;
        made[i] = [self button:titles[i] in:v frame:NSMakeRect(x, H - 262, bw - 8, 40) action:actions[i]];
        made[i].font = [NSFont systemFontOfSize:14];
        caption = [self note:captions[i] in:v frame:NSMakeRect(x + 4, H - 292, bw - 16, 28)];
        caption.alignment = NSTextAlignmentCenter;
        if (i == 0) self.installNote = caption;
        x += bw;
    }
    self.install = made[0]; self.update = made[1]; self.repair = made[2]; self.reinstall = made[3]; self.uninstall = made[4];

    box = [self box:@"Progress" in:v frame:NSMakeRect(10, H - 418, W - 20, 116)];
    b = box.contentView;
    self.bar = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(12, 66, W - 196, 18)];
    self.bar.style = NSProgressIndicatorStyleBar; self.bar.indeterminate = NO;
    self.bar.minValue = 0; self.bar.maxValue = 1;
    [b addSubview:self.bar];
    self.cancel = [self button:@"Cancel" in:b frame:NSMakeRect(W - 172, 58, 136, 32) action:@selector(cancelRun:)];
    self.cancel.enabled = NO;
    self.status = [self label:@"Choose your X-Plane 12 folder." in:b frame:NSMakeRect(12, 24, W - 64, 36) size:13 bold:NO];
    self.status.lineBreakMode = NSLineBreakByWordWrapping; self.status.maximumNumberOfLines = 2;
    self.detail = [self note:@"" in:b frame:NSMakeRect(12, 4, W - 64, 16)];
    self.detail.lineBreakMode = NSLineBreakByTruncatingMiddle;

    [self label:@"Activity" in:v frame:NSMakeRect(16, H - 442, 200, 18) size:12 bold:YES];
    scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(12, 10, W - 24, H - 456)];
    scroll.hasVerticalScroller = YES; scroll.borderType = NSBezelBorder;
    self.log = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, W - 28, H - 456)];
    self.log.editable = NO; self.log.richText = NO;
    self.log.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
    self.log.textContainerInset = NSMakeSize(4, 4);
    self.log.autoresizingMask = NSViewWidthSizable;
    scroll.documentView = self.log;
    [v addSubview:scroll];
}

- (void)buildLiveries:(NSView *)v size:(NSSize)s
{
    CGFloat W = s.width, H = s.height;
    NSScrollView *scroll;
    NSString *ids[6] = {@"install", @"preview", @"name", @"source", @"status", @"size"};
    NSString *titles[6] = {@"Install", @"Preview", @"Livery", @"Source", @"Status", @"Size"};
    CGFloat widths[6] = {56, 96, 230, 110, 140, 100};
    int i;
    [self label:@"Liveries" in:v frame:NSMakeRect(16, H - 34, 300, 20) size:15 bold:YES];
    self.liveryNote = [self note:@"Tick the liveries to install. Unticked ones are not downloaded, and are removed if installed, "
                                 @"when you press Apply Changes (or Install / Update). Your own liveries are never touched."
                              in:v frame:NSMakeRect(16, H - 70, W - 32, 32)];
    scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(12, 60, W - 24, H - 140)];
    scroll.hasVerticalScroller = YES; scroll.borderType = NSBezelBorder;
    self.table = [[NSTableView alloc] initWithFrame:scroll.bounds];
    for (i = 0; i < 6; ++i) {
        NSTableColumn *c = [[NSTableColumn alloc] initWithIdentifier:ids[i]];
        c.title = titles[i]; c.width = widths[i];
        [self.table addTableColumn:c];
    }
    self.table.rowHeight = 56;
    self.table.columnAutoresizingStyle = NSTableViewLastColumnOnlyAutoresizingStyle;
    self.table.usesAlternatingRowBackgroundColors = YES;
    self.table.dataSource = self; self.table.delegate = self;
    self.table.target = self; self.table.action = @selector(tableClicked:);
    scroll.documentView = self.table;
    [v addSubview:scroll];
    self.addLivery = [self button:@"Add Livery…" in:v frame:NSMakeRect(12, 14, 136, 32) action:@selector(addLivery:)];
    self.trashLivery = [self button:@"Move to Trash" in:v frame:NSMakeRect(154, 14, 136, 32) action:@selector(trashLivery:)];
    self.openLiveries = [self button:@"Open Folder" in:v frame:NSMakeRect(296, 14, 136, 32) action:@selector(openLiveriesFolder:)];
    self.refresh = [self button:@"Refresh" in:v frame:NSMakeRect(438, 14, 110, 32) action:@selector(refreshClicked:)];
    self.apply = [self button:@"Apply Changes" in:v frame:NSMakeRect(W - 190, 14, 176, 32) action:@selector(applyLiveries:)];
}

- (void)buildHelp:(NSView *)v size:(NSSize)s
{
    CGFloat W = s.width, H = s.height;
    NSImage *mark = [NSImage imageNamed:@"Mark"];
    NSScrollView *scroll;
    NSTextView *text;
    if (mark) {
        NSImageView *logo = [[NSImageView alloc] initWithFrame:NSMakeRect(24, H - 116, 84, 96)];
        logo.image = mark; logo.imageScaling = NSImageScaleProportionallyUpOrDown;
        logo.contentTintColor = NSColor.labelColor;
        [v addSubview:logo];
    }
    [self label:@"FlightCore Simulations" in:v frame:NSMakeRect(128, H - 58, 500, 28) size:20 bold:YES];
    [self note:@"A380X for X-Plane 12 · Installer " A3I_VERSION A3I_STAGE " · downloads from github.com/Sava227/A380X"
            in:v frame:NSMakeRect(129, H - 82, 600, 18)];
    [self button:@"GitHub Page" in:v frame:NSMakeRect(126, H - 120, 140, 32) action:@selector(openGitHub:)];
    [self button:@"Report a Problem" in:v frame:NSMakeRect(272, H - 120, 160, 32) action:@selector(openIssues:)];
    scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(12, 12, W - 24, H - 146)];
    scroll.hasVerticalScroller = YES; scroll.borderType = NSBezelBorder;
    text = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, W - 28, H - 146)];
    text.editable = NO; text.textContainerInset = NSMakeSize(10, 10);
    text.autoresizingMask = NSViewWidthSizable;
    text.font = [NSFont systemFontOfSize:13];
    {
        NSArray *sections = @[
            @"Install", (@"Downloads the A380X from GitHub into X-Plane 12/Aircraft/A380X-XP12 (" A3I_SIZE_FULL ", with 2K textures " A3I_SIZE_2K "). "
                @"Every file is checked against GitHub's checksum."),
            @"Update", (@"Brings an installed A380X to the latest version without installing it again: only the files that changed on "
                @"GitHub are downloaded. Your liveries, X-Plane's preferences for the aircraft and the settings you edited "
                @"(fcu-calibration.ini, plugins/A380XDoors/door_timing.ini) stay. It also works on an A380X-XP12 folder installed "
                @"by hand: the first update compares every file with GitHub (this reads the whole folder once) and then downloads "
                @"only the ones that differ. If your A380X is newer than the one on GitHub, the installer asks before it changes anything."),
            @"Repair", (@"Checks the checksum of every installed file and downloads the ones that are missing or damaged. Settings you "
                @"edited stay. Use it if the aircraft behaves oddly after a crash or an interrupted download."),
            @"Reinstall", (@"Installs again: downloads every file and replaces what is there, also the settings you edited. X-Plane's "
                @"preferences for the aircraft and your own liveries are kept."),
            @"Uninstall", (@"Removes every file this installer installed. Your own liveries stay; the folder is removed when nothing else is in it."),
            @"Textures", (@"Full size is for graphics cards with more than 8 GB of video memory. With 8 GB or less (Macs with Apple "
                @"silicon: 8 GB of memory) choose 2K: it needs about 0.7 GB less video memory and a smaller download. The cockpit "
                @"lettering looks the same from the seat; only very close views and small notes on the fuselage are softer. Choose it "
                @"and press Update; you can change back at any time. With 2K leave X-Plane's texture quality in the middle or higher. "
                @"Liveries you added yourself keep their size."),
            @"Liveries", (@"Tick the liveries to install and press Apply Changes. Add Livery… copies a livery folder (with objects or "
                @"textures inside) into the aircraft; Move to Trash removes one of your own liveries (it can be restored from the Trash)."),
            @"Good to know", (@"• Quit X-Plane before installing, updating or removing anything.\n"
                @"• If Aircraft/A380X-XP12 is a link to another folder, the installer does not write into it.\n"
                @"• GitHub limits how often one network can ask for the file list (60 times an hour). The installer needs it once per "
                @"new version and remembers it; if the limit is reached it tells you when to try again.\n"
                @"• Large files that are in no release of the A380X on GitHub have a monthly download limit for all players together. When "
                @"it is used up, the installer says so and keeps what it has: get the complete zip from the forum post, or press Update "
                @"again later.\n"
                @"• You can stop a download with Cancel and continue later with Update: what was already downloaded is kept.\n"
                @"• macOS may say the app is not from an identified developer: right-click it, choose Open, then Open.")];
        NSMutableAttributedString *all = [NSMutableAttributedString new];
        NSUInteger k;
        for (k = 0; k + 1 < sections.count; k += 2) {
            [all appendAttributedString:[[NSAttributedString alloc] initWithString:[sections[k] stringByAppendingString:@"\n"] attributes:@{
                NSFontAttributeName: [NSFont boldSystemFontOfSize:14], NSForegroundColorAttributeName: NSColor.labelColor}]];
            [all appendAttributedString:[[NSAttributedString alloc] initWithString:[sections[k + 1] stringByAppendingString:@"\n\n"] attributes:@{
                NSFontAttributeName: [NSFont systemFontOfSize:13], NSForegroundColorAttributeName: NSColor.secondaryLabelColor}]];
        }
        [text.textStorage setAttributedString:all];
    }
    scroll.documentView = text;
    [v addSubview:scroll];
}

/* ---- X-Plane folder ------------------------------------------------------------------------------- */
- (void)loadFolders
{
    static char list[16][2048];
    int i, n = a3i_detect_xplane(list, 16);
    [self.folders removeAllItems];
    for (i = 0; i < n; ++i) [self.folders addItemWithTitle:str(list[i])];
    if (n == 0) {
        [self.folders addItemWithTitle:@"X-Plane 12 not found: press Choose…"];
        self.folders.lastItem.enabled = NO;
    }
}
- (NSString *)selectedFolder
{
    NSString *path = self.folders.titleOfSelectedItem;
    return path && [path hasPrefix:@"/"] ? path : nil;
}
- (NSString *)targetFolder
{
    char t[A3I_PATH_MAX];
    NSString *path = [self selectedFolder];
    if (!path) return nil;
    a3i_target_path(path.fileSystemRepresentation, t, sizeof(t));
    return str(t);
}
- (void)folderChanged:(id)sender { (void)sender; [self refreshInfo]; }
- (void)chooseFolder:(id)sender
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    (void)sender;
    panel.canChooseDirectories = YES; panel.canChooseFiles = NO; panel.allowsMultipleSelection = NO;
    panel.message = @"Select your X-Plane 12 folder (the one with Aircraft, Resources and X-Plane.app)";
    panel.prompt = @"Select";
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result) {
        if (result != NSModalResponseOK) return;
        NSString *path = panel.URL.path;
        if (!a3i_is_xplane_dir(path.fileSystemRepresentation)) {
            [self alert:@"That is not an X-Plane 12 folder" text:@"Choose the folder that contains Aircraft, Resources and X-Plane.app."];
            return;
        }
        [self addFolder:path];
        [self refreshInfo];
    }];
}
- (void)addFolder:(NSString *)path
{
    if ([self.folders indexOfItemWithTitle:path] < 0) {
        if (![self selectedFolder] && self.folders.numberOfItems == 1) [self.folders removeAllItems];
        [self.folders addItemWithTitle:path];
    }
    [self.folders selectItemWithTitle:path];
}
- (void)showInFinder:(id)sender
{
    NSString *t = [self targetFolder];
    (void)sender;
    if (t && [[NSFileManager defaultManager] fileExistsAtPath:t]) [[NSWorkspace sharedWorkspace] selectFile:nil inFileViewerRootedAtPath:t];
    else if ([self selectedFolder]) [[NSWorkspace sharedWorkspace] selectFile:nil inFileViewerRootedAtPath:
                                     [[self selectedFolder] stringByAppendingPathComponent:@"Aircraft"]];
}

/* ---- version check -------------------------------------------------------------------------------- */
- (void)refreshInfo
{
    NSString *path = [self selectedFolder];
    if (worker_running) return;
    if (![path isEqualToString:self.texturesFolder ?: @""]) { self.texturesPicked = NO; self.texturesFolder = path; }
    if (!path) { [self applyInfo:NULL]; return; }
    self.checking = YES;
    [self.spinner startAnimation:nil];
    self.latestValue.stringValue = @"Checking GitHub…";
    self.badge.stringValue = @"";
    [self updateButtons];
    {
        NSString *folder = [path copy];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            A3iInfo *info = calloc(1, sizeof(A3iInfo));
            if (info) a3i_check(folder.fileSystemRepresentation, info);
            dispatch_async(dispatch_get_main_queue(), ^{
                if (![folder isEqualToString:[self selectedFolder] ?: @""]) { free(info); return; }   /* changed meanwhile */
                self.checking = NO;
                [self.spinner stopAnimation:nil];
                [self applyInfo:info];
            });
        });
    }
}
- (void)applyInfo:(A3iInfo *)info
{
    A3iInfo *old = self.info;
    NSString *target = [self targetFolder];
    int i;
    self.info = info;
    free(old);
    self.rows = [NSMutableArray array];
    if (!info) {
        self.installedValue.stringValue = @"—"; self.latestValue.stringValue = @"—"; self.badge.stringValue = @"";
        self.locationValue.stringValue = @"";
        [self.table reloadData];
        [self updateButtons];
        return;
    }
    switch (info->state) {
    case A3I_TARGET_OURS:
        self.installedValue.stringValue = [NSString stringWithFormat:@"Version %.7s · %@ · %@%@", info->installed,
                                           str(info->installed_date), bytes_text(info->installed_bytes),
                                           info->installed_complete ? @"" : @" · unfinished: press Update"];
        break;
    case A3I_TARGET_FOREIGN: self.installedValue.stringValue = @"An A380X-XP12 folder not made by this installer: press Update"; break;
    case A3I_TARGET_LINK: self.installedValue.stringValue = @"Aircraft/A380X-XP12 is a link to another folder: rename or remove it first"; break;
    case A3I_TARGET_BAD_XP: self.installedValue.stringValue = @"This is not an X-Plane 12 folder"; break;
    default: self.installedValue.stringValue = @"Not installed"; break;
    }
    self.badge.toolTip = nil;
    if (!info->online) {
        self.latestValue.stringValue = @"Offline";
        self.badge.stringValue = @"GitHub cannot be reached"; self.badge.textColor = NSColor.systemRedColor;
    } else {
        self.latestValue.stringValue = [NSString stringWithFormat:@"Version %.7s", info->latest];
        if (info->newer) {
            self.badge.stringValue = @"Older than yours"; self.badge.textColor = NSColor.systemOrangeColor;
        } else if (info->state == A3I_TARGET_OURS && !strcmp(info->installed, info->latest) && info->installed_complete) {
            self.badge.stringValue = @"✓ Up to date"; self.badge.textColor = NSColor.systemGreenColor;
        } else if (info->state == A3I_TARGET_OURS) {
            self.badge.stringValue = strcmp(info->installed, info->latest) ? @"Update available" : @"Not finished";
            self.badge.textColor = NSColor.systemOrangeColor;
        } else {
            self.badge.stringValue = @"";
        }
        if (info->message[0]) self.badge.toolTip = str(info->message);
    }
    self.locationValue.stringValue = target ?: @"";
    if (!self.texturesPicked) [self.textures selectItemAtIndex:info->textures == A3I_TEXTURES_2K];
    for (i = 0; i < info->livery_count; ++i) {
        A3iLivery *l = &info->liveries[i];
        LiveryRow *row = [LiveryRow new];
        row.name = str(l->name);
        row.github = l->on_github != 0;
        row.installed = l->installed != 0;
        row.excluded = l->excluded != 0;
        row.wanted = row.github ? !row.excluded : YES;
        row.size = l->size;
        row.previewPath = str(l->preview);
        if (l->preview[0]) row.preview = [[NSImage alloc] initWithContentsOfFile:row.previewPath];
        [self.rows addObject:row];
    }
    [self.table reloadData];
    if (info->message[0]) [self appendLog:str(info->message)];
    if (!self.timer && self.keepResult) self.keepResult = NO;          /* the finished task's result stays */
    else if (!self.timer) {
        BOOL current = info->online && !strcmp(info->installed, info->latest) && info->installed_complete;
        self.status.textColor = NSColor.labelColor;
        if (info->newer) self.status.stringValue = [NSString stringWithFormat:@"Your A380X (%s) is newer than the one on GitHub (%s): there is nothing to update.",
                                                    info->installed_version, info->latest_version];
        else switch (info->state) {
        case A3I_TARGET_OURS:
            self.status.stringValue = current ? @"The A380X is installed and up to date." :
                !info->installed_complete ? @"The last run was not finished: press Update to go on." :
                info->online ? @"A new version is available: press Update." : @"Installed. Connect to the internet to look for updates.";
            break;
        case A3I_TARGET_NEW: self.status.stringValue = @"Ready to install: choose the textures, then press Install."; break;
        case A3I_TARGET_FOREIGN: self.status.stringValue = @"An A380X-XP12 folder is there already: press Update to bring it to the latest version (only what changed is downloaded)."; break;
        case A3I_TARGET_LINK: self.status.stringValue = @"Aircraft/A380X-XP12 is a link: the installer will not write into it."; break;
        default: self.status.stringValue = @"Choose your X-Plane 12 folder."; break;
        }
    }
    [self updateButtons];
}
- (int)pendingLiveryChanges
{
    int n = 0;
    for (LiveryRow *r in self.rows) if (r.github && r.wanted != (r.installed && !r.excluded)) ++n;
    return n;
}
- (void)updateButtons
{
    A3iInfo *info = self.info;
    BOOL busy = worker_running || self.checking;
    int state = info ? info->state : A3I_TARGET_BAD_XP;
    BOOL usable = state == A3I_TARGET_NEW || state == A3I_TARGET_OURS || state == A3I_TARGET_FOREIGN;
    BOOL ours = state == A3I_TARGET_OURS;
    int pending = [self pendingLiveryChanges];
    NSInteger row = self.table.selectedRow;
    self.install.enabled = !busy && state == A3I_TARGET_NEW;
    self.update.enabled = !busy && (ours || state == A3I_TARGET_FOREIGN);
    self.install.keyEquivalent = state == A3I_TARGET_NEW ? @"\r" : @"";
    self.update.keyEquivalent = state == A3I_TARGET_NEW ? @"" : @"\r";
    self.repair.enabled = !busy && ours;
    self.reinstall.enabled = !busy && (ours || state == A3I_TARGET_FOREIGN);
    self.uninstall.enabled = !busy && ours;
    self.folders.enabled = !worker_running;
    self.choose.enabled = !worker_running;
    self.cancel.enabled = worker_running;
    self.showFolder.enabled = [self selectedFolder] != nil;
    self.textures.enabled = !worker_running && usable;
    self.texturesNote.stringValue = !busy && ours && (self.textures.indexOfSelectedItem == 1) != (info->textures == A3I_TEXTURES_2K) ?
        @"Press Update to change the textures" : @"";
    self.installNote.stringValue = [NSString stringWithFormat:@"Download the A380X (%@)", [self downloadSize]];
    self.apply.enabled = !busy && ours && pending > 0;
    self.apply.title = pending ? [NSString stringWithFormat:@"Apply Changes (%d)", pending] : @"Apply Changes";
    self.addLivery.enabled = !worker_running && usable && state != A3I_TARGET_NEW;
    self.openLiveries.enabled = usable && state != A3I_TARGET_NEW;
    self.refresh.enabled = !busy;
    self.trashLivery.enabled = !worker_running && row >= 0 && row < (NSInteger)self.rows.count &&
        !self.rows[(NSUInteger)row].github && self.rows[(NSUInteger)row].installed;
}

/* ---- actions --------------------------------------------------------------------------------------- */
/* The run has found a newer A380X here than on GitHub and changed nothing. Return keeps it. */
- (void)askOlder:(NSString *)found
{
    NSAlert *alert = [NSAlert new];
    alert.messageText = @"Replace your A380X with an older version?";
    alert.informativeText = [found stringByAppendingString:@" Keep yours unless you want to go back. Going back brings every file to "
                             @"the version on GitHub. Your own liveries and X-Plane's preferences for the aircraft stay."];
    [alert addButtonWithTitle:@"Keep Mine"].keyEquivalent = @"\r";
    [alert addButtonWithTitle:@"Replace with the Older One"].hasDestructiveAction = YES;
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
        if (r != NSAlertSecondButtonReturn) { [self refreshInfo]; return; }
        run_options.allow_older = 1;                                   /* the same run again, with the liveries and textures chosen for it */
        [self start];
    }];
}
- (void)alert:(NSString *)title text:(NSString *)text
{
    NSAlert *alert = [NSAlert new];
    alert.messageText = title; alert.informativeText = text;
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
}
- (void)confirm:(NSString *)title text:(NSString *)text button:(NSString *)button destructive:(BOOL)destructive then:(void (^)(void))then
{
    NSAlert *alert = [NSAlert new];
    alert.messageText = title; alert.informativeText = text;
    [alert addButtonWithTitle:button];
    [alert addButtonWithTitle:@"Cancel"];
    if (destructive) alert.buttons[0].hasDestructiveAction = YES;
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
        if (r == NSAlertFirstButtonReturn) then();
    }];
}
- (NSString *)downloadSize { return self.textures.indexOfSelectedItem == 1 ? @A3I_SIZE_2K : @A3I_SIZE_FULL; }
- (void)doInstall:(id)sender { (void)sender; [self run:A3I_MODE_UPDATE]; }
- (void)doUpdate:(id)sender
{
    (void)sender;
    if (self.info && self.info->state == A3I_TARGET_FOREIGN) {
        [self confirm:@"Update this A380X-XP12 folder?"
                 text:@"It was not installed by this installer. Update compares every file with GitHub (this reads the whole folder "
                      @"once) and downloads only the ones that are missing or different. Your liveries, X-Plane's preferences, "
                      @"settings you edited and other extra files stay."
               button:@"Update" destructive:NO then:^{ [self run:A3I_MODE_UPDATE]; }];
        return;
    }
    [self run:A3I_MODE_UPDATE];
}
- (void)doRepair:(id)sender { (void)sender; [self run:A3I_MODE_REPAIR]; }
- (void)doReinstall:(id)sender
{
    (void)sender;
    [self confirm:@"Install the A380X again?"
             text:[NSString stringWithFormat:@"Every file is downloaded again (%@) and replaces the installed one, also "
                  @"fcu-calibration.ini and door_timing.ini if you edited them. Your liveries and X-Plane's preferences for the "
                  @"aircraft are kept.", [self downloadSize]]
           button:@"Reinstall" destructive:NO then:^{ [self run:A3I_MODE_REINSTALL]; }];
}
- (void)doUninstall:(id)sender
{
    (void)sender;
    [self confirm:@"Uninstall the A380X?"
             text:@"All A380X files this installer installed are deleted. Your own liveries stay. You can install it again at any time."
           button:@"Uninstall" destructive:YES then:^{ [self run:A3I_MODE_UNINSTALL]; }];
}
- (void)texturesChanged:(id)sender { (void)sender; self.texturesPicked = YES; [self updateButtons]; }
- (void)applyLiveries:(id)sender { (void)sender; [self run:A3I_MODE_UPDATE]; }
- (void)run:(int)mode
{
    NSString *path = [self selectedFolder];
    int n = 0;
    if (!path || worker_running) return;
    memset(&run_options, 0, sizeof(run_options));
    run_options.mode = mode;
    run_options.textures = self.textures.indexOfSelectedItem == 1 ? A3I_TEXTURES_2K : A3I_TEXTURES_FULL;
    run_options.set_exclusions = 1;
    for (LiveryRow *r in self.rows)
        if (r.github && !r.wanted && n < A3I_MAX_EXCLUDED) snprintf(run_options.excluded[n++], 256, "%s", r.name.UTF8String);
    run_options.excluded_count = n;
    if (self.testOnly.length) run_options.only = strdup(self.testOnly.UTF8String);
    snprintf(run_dir, sizeof(run_dir), "%s", path.fileSystemRepresentation);
    [self start];
}
- (void)start
{
    pthread_t thread;
    if (a3i_xplane_running()) { [self alert:@"Quit X-Plane first" text:@"X-Plane is running. Quit it, then try again."]; return; }
    memset(&progress, 0, sizeof(progress));
    progress.phase = A3I_LISTING;
    self.shownLog = 0;
    self.lastBytes = 0; self.lastBytesTime = 0; self.speed = 0;
    worker_running = 1;
    if (pthread_create(&thread, NULL, install_worker, NULL) != 0) { worker_running = 0; return; }
    pthread_detach(thread);
    [self.tabs selectTabViewItemAtIndex:0];
    self.bar.indeterminate = YES; [self.bar startAnimation:nil];
    [self.table reloadData];
    [self updateButtons];
    self.timer = [NSTimer scheduledTimerWithTimeInterval:0.2 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
}
- (void)cancelRun:(id)sender
{
    (void)sender;
    if (!worker_running) return;
    progress.cancel = 1;
    self.status.stringValue = @"Cancelling…";
}
- (void)appendLog:(NSString *)line
{
    NSDateFormatter *f = [NSDateFormatter new];
    NSString *text;
    f.dateFormat = @"HH:mm:ss";
    text = [NSString stringWithFormat:@"%@  %@\n", [f stringFromDate:[NSDate date]], line];
    [self.log.textStorage appendAttributedString:[[NSAttributedString alloc] initWithString:text attributes:@{
        NSFontAttributeName: self.log.font ?: [NSFont systemFontOfSize:11], NSForegroundColorAttributeName: NSColor.labelColor}]];
    [self.log scrollRangeToVisible:NSMakeRange(self.log.string.length, 0)];
}
- (void)show:(const A3iProgress *)s
{
    char done[32], total[32];
    NSString *text = str(s->message), *detail = @"";
    if (s->phase == A3I_CHECKING && s->files_total > 0) {
        self.bar.indeterminate = NO; [self.bar stopAnimation:nil];
        self.bar.doubleValue = (double)s->files_checked / s->files_total;
        text = [NSString stringWithFormat:@"Checking files: %d of %d", s->files_checked, s->files_total];
        detail = str(s->current);
    } else if (s->phase == A3I_DOWNLOADING) {
        double now = [NSDate timeIntervalSinceReferenceDate];
        self.bar.indeterminate = NO; [self.bar stopAnimation:nil];
        if (s->bytes_total > 0) self.bar.doubleValue = (double)s->bytes_done / (double)s->bytes_total;
        else self.bar.doubleValue = s->files_needed > 0 ? (double)s->files_done / s->files_needed : 0;
        if (self.lastBytesTime > 0 && now - self.lastBytesTime >= 1.0) {
            double rate = (double)(s->bytes_done - self.lastBytes) / (now - self.lastBytesTime);
            self.speed = self.speed > 0 ? self.speed * 0.7 + rate * 0.3 : rate;
            self.lastBytes = s->bytes_done; self.lastBytesTime = now;
        } else if (self.lastBytesTime == 0) { self.lastBytes = s->bytes_done; self.lastBytesTime = now; }
        if (s->bytes_total > 0) {
            a3i_format_bytes(s->bytes_done, done, sizeof(done));
            a3i_format_bytes(s->bytes_total, total, sizeof(total));
            text = [NSString stringWithFormat:@"Downloading: %s of %s (file %d of %d)", done, total,
                    s->files_done + 1 > s->files_needed ? s->files_needed : s->files_done + 1, s->files_needed];
            if (self.speed > 1000) {
                double left = (double)(s->bytes_total - s->bytes_done) / self.speed;
                text = [text stringByAppendingFormat:@" · %@/s · %@ left", bytes_text((long long)self.speed),
                        left >= 90 ? [NSString stringWithFormat:@"%.0f min", left / 60] : [NSString stringWithFormat:@"%.0f s", left]];
            }
        } else if (s->files_needed > 0) {
            text = [NSString stringWithFormat:@"%@ %d of %d", str(s->message), s->files_done, s->files_needed];
        }
        detail = str(s->current);
    } else if (s->phase >= A3I_DONE) {
        self.bar.indeterminate = NO; [self.bar stopAnimation:nil];
        if (s->phase == A3I_DONE) self.bar.doubleValue = 1;
        if (s->phase == A3I_DONE && run_options.mode != A3I_MODE_UNINSTALL) detail = @"Start X-Plane and pick the A380X in the aircraft list.";
    }
    self.status.stringValue = text;
    self.status.toolTip = text;
    self.status.textColor = s->phase == A3I_FAILED ? NSColor.systemRedColor : NSColor.labelColor;
    self.detail.stringValue = detail;
    for (; self.shownLog < s->log_count; ++self.shownLog)
        if (s->log_count - self.shownLog <= A3I_LOG_LINES) [self appendLog:str(s->log[self.shownLog % A3I_LOG_LINES])];
}
- (void)tick:(NSTimer *)timer
{
    A3iProgress s;
    (void)timer;
    a3i_progress_copy(&s, &progress);
    [self show:&s];
    if (worker_running) return;
    [self.timer invalidate]; self.timer = nil;
    if (s.phase != A3I_DONE) [self appendLog:str(s.message)];
    else self.texturesPicked = NO;         /* done: show what is installed; after a failure the choice stays */
    self.keepResult = YES;
    [self updateButtons];
    if (s.phase == A3I_OLDER && !self.testFolder) { [self askOlder:str(s.message)]; return; }
    [self refreshInfo];
    if (self.testFolder) {
        printf("TEST RESULT %d %s\n", s.phase, s.message);
        fflush(stdout);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(4 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [self.tabs selectTabViewItemAtIndex:self.snapshotTab];
            [self capture:self.snapshotFile];
        });
    }
}

/* ---- liveries table --------------------------------------------------------------------------------- */
- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView { (void)tableView; return (NSInteger)self.rows.count; }
- (NSString *)statusOf:(LiveryRow *)r
{
    BOOL have = r.installed && !r.excluded;
    if (!r.github) return @"Installed";
    if (r.wanted && !have) return self.info && self.info->state == A3I_TARGET_OURS ? @"Will be installed" : @"Installed with the A380X";
    if (!r.wanted && r.installed) return @"Will be removed";
    if (!r.wanted) return @"Not installed";
    return @"Installed";
}
- (NSView *)tableView:(NSTableView *)tableView viewForTableColumn:(NSTableColumn *)column row:(NSInteger)index
{
    LiveryRow *r = self.rows[(NSUInteger)index];
    NSString *ident = column.identifier;
    NSView *holder = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, column.width, 56)];
    (void)tableView;
    if ([ident isEqualToString:@"install"]) {
        NSButton *check = [NSButton checkboxWithTitle:@"" target:self action:@selector(toggleLivery:)];
        check.tag = index;
        check.state = r.wanted ? NSControlStateValueOn : NSControlStateValueOff;
        check.enabled = r.github && !worker_running;
        check.toolTip = r.github ? @"Install this livery" : @"Your own livery: always kept";
        check.frame = NSMakeRect(18, 17, 22, 22);
        [holder addSubview:check];
    } else if ([ident isEqualToString:@"preview"]) {
        NSImageView *image = [[NSImageView alloc] initWithFrame:NSMakeRect(2, 3, column.width - 4, 50)];
        image.image = r.preview ?: [NSImage imageWithSystemSymbolName:@"airplane" accessibilityDescription:nil];
        image.imageScaling = NSImageScaleProportionallyUpOrDown;
        if (!r.preview) image.contentTintColor = NSColor.tertiaryLabelColor;
        [holder addSubview:image];
    } else {
        NSTextField *t = [NSTextField labelWithString:@""];
        if ([ident isEqualToString:@"name"]) { t.stringValue = r.name; t.font = [NSFont boldSystemFontOfSize:13]; }
        else if ([ident isEqualToString:@"source"]) t.stringValue = r.github ? @"GitHub" : @"Your livery";
        else if ([ident isEqualToString:@"status"]) {
            NSString *s = [self statusOf:r];
            t.stringValue = s;
            if ([s hasPrefix:@"Will"]) t.textColor = NSColor.systemOrangeColor;
        } else if ([ident isEqualToString:@"size"]) t.stringValue = r.size >= 0 ? bytes_text(r.size) : @"—";
        t.lineBreakMode = NSLineBreakByTruncatingTail;
        t.frame = NSMakeRect(2, 18, column.width - 4, 20);
        [holder addSubview:t];
    }
    return holder;
}
- (void)toggleLivery:(NSButton *)sender
{
    if (sender.tag < 0 || sender.tag >= (NSInteger)self.rows.count) return;
    self.rows[(NSUInteger)sender.tag].wanted = sender.state == NSControlStateValueOn;
    [self.table reloadData];
    [self updateButtons];
}
- (void)tableClicked:(id)sender { (void)sender; [self updateButtons]; }
- (void)tableViewSelectionDidChange:(NSNotification *)note { (void)note; [self updateButtons]; }
- (void)refreshClicked:(id)sender { (void)sender; [self refreshInfo]; }
- (void)openLiveriesFolder:(id)sender
{
    NSString *t = [self targetFolder];
    NSString *liveries = [t stringByAppendingPathComponent:@"liveries"];
    (void)sender;
    if (!t) return;
    [[NSFileManager defaultManager] createDirectoryAtPath:liveries withIntermediateDirectories:YES attributes:nil error:nil];
    [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:liveries]];
}
- (void)addLivery:(id)sender
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    (void)sender;
    panel.canChooseDirectories = YES; panel.canChooseFiles = NO; panel.allowsMultipleSelection = YES;
    panel.message = @"Select livery folders (each with an objects or textures folder inside)";
    panel.prompt = @"Add";
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result) {
        NSMutableArray *problems = [NSMutableArray array];
        int added = 0;
        if (result != NSModalResponseOK) return;
        for (NSURL *url in panel.URLs) {
            char err[512];
            if (a3i_import_livery([self selectedFolder].fileSystemRepresentation, url.path.fileSystemRepresentation, err, sizeof(err)) == 0) {
                ++added;
                [self appendLog:[NSString stringWithFormat:@"Added livery %@", url.lastPathComponent]];
            } else [problems addObject:str(err)];
        }
        if (problems.count) [self alert:added ? @"Some liveries were not added" : @"The livery was not added"
                                   text:[problems componentsJoinedByString:@"\n"]];
        [self refreshInfo];
    }];
}
- (void)trashLivery:(id)sender
{
    NSInteger index = self.table.selectedRow;
    LiveryRow *r;
    (void)sender;
    if (index < 0 || index >= (NSInteger)self.rows.count) return;
    r = self.rows[(NSUInteger)index];
    if (r.github) return;
    [self confirm:[NSString stringWithFormat:@"Move \"%@\" to the Trash?", r.name]
             text:@"You can put it back from the Trash." button:@"Move to Trash" destructive:YES then:^{
        NSString *folder = [[[self targetFolder] stringByAppendingPathComponent:@"liveries"] stringByAppendingPathComponent:r.name];
        NSError *error = nil;
        if ([[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:folder] resultingItemURL:nil error:&error])
            [self appendLog:[NSString stringWithFormat:@"Moved livery %@ to the Trash", r.name]];
        else [self alert:@"The livery could not be moved to the Trash" text:error.localizedDescription ?: @""];
        [self refreshInfo];
    }];
}

/* ---- help links ------------------------------------------------------------------------------------------ */
- (void)openGitHub:(id)sender { (void)sender; [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"https://github.com/" A3I_OWNER "/" A3I_REPO]]; }
- (void)openIssues:(id)sender { (void)sender; [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"https://github.com/" A3I_OWNER "/" A3I_REPO "/issues"]]; }

/* ---- application --------------------------------------------------------------------------------------- */
- (BOOL)windowShouldClose:(NSWindow *)window
{
    (void)window;
    if (!worker_running) return YES;
    progress.cancel = 1;
    [self alert:@"Stopping" text:@"The running task was cancelled. What was already downloaded is kept; press Update to continue."];
    return NO;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { (void)app; return YES; }
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app
{
    (void)app;
    if (!worker_running) return NSTerminateNow;
    progress.cancel = 1;
    while (worker_running) [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    return NSTerminateNow;
}
- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    (void)note;
    [self buildWindow];
    [self loadFolders];
    if (self.testFolder) {
        [self addFolder:self.testFolder];
        self.window.alphaValue = 0.0;
        [self.window orderFront:nil];
        [self refreshInfo];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(3 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            int mode = [self.testMode isEqualToString:@"repair"] ? A3I_MODE_REPAIR : [self.testMode isEqualToString:@"reinstall"] ?
                       A3I_MODE_REINSTALL : [self.testMode isEqualToString:@"uninstall"] ? A3I_MODE_UNINSTALL : A3I_MODE_UPDATE;
            [self run:mode];
        });
        return;
    }
    if (self.snapshotFile) {
        if (self.snapshotFolder) [self addFolder:self.snapshotFolder];
        self.window.alphaValue = 0.0;
        [self.window orderFront:nil];
        [self refreshInfo];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(4 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [self.tabs selectTabViewItemAtIndex:self.snapshotTab];
            [self capture:self.snapshotFile];
        });
        return;
    }
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    [self refreshInfo];
}
/* Saves the window (layer tree) as PNG after it has painted, then quits. */
- (void)capture:(NSString *)file
{
    self.window.contentView.wantsLayer = YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.0 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        NSView *view = self.window.contentView.superview ? self.window.contentView.superview : self.window.contentView;
        CGFloat scale = self.window.backingScaleFactor;
        NSSize size = view.bounds.size;
        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef ctx = CGBitmapContextCreate(NULL, (size_t)(size.width * scale), (size_t)(size.height * scale), 8, 0, space,
                                                 (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
        CGImageRef image;
        NSBitmapImageRep *rep;
        CGContextScaleCTM(ctx, scale, scale);
        CGContextSetFillColorWithColor(ctx, NSColor.windowBackgroundColor.CGColor);
        CGContextFillRect(ctx, CGRectMake(0, 0, size.width, size.height));
        [view.layer renderInContext:ctx];
        image = CGBitmapContextCreateImage(ctx);
        rep = [[NSBitmapImageRep alloc] initWithCGImage:image];
        [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES];
        CGImageRelease(image); CGContextRelease(ctx); CGColorSpaceRelease(space);
        [NSApp terminate:nil];
    });
}
@end

static void build_menu(void)
{
    NSMenu *bar = [NSMenu new], *app = [NSMenu new], *edit = [[NSMenu alloc] initWithTitle:@"Edit"];
    NSMenuItem *item = [NSMenuItem new], *editItem = [NSMenuItem new];
    [bar addItem:item];
    [app addItemWithTitle:@"Quit A380X Installer" action:@selector(terminate:) keyEquivalent:@"q"];
    item.submenu = app;
    [bar addItem:editItem];
    [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    editItem.submenu = edit;
    NSApp.mainMenu = bar;
}

int main(int argc, const char **argv)
{
    @autoreleasepool {
        Installer *installer;
        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyRegular;
        installer = [Installer new];
        if (argc >= 4 && !strcmp(argv[1], "--snapshot")) {
            installer.snapshotFile = str(argv[2]);
            installer.snapshotTab = atoi(argv[3]);
            if (argc >= 5) installer.snapshotFolder = str(argv[4]);
        }
        if (argc >= 5 && !strcmp(argv[1], "--test-install")) {
            installer.testFolder = str(argv[2]);
            installer.testOnly = str(argv[3]);
            installer.snapshotFile = str(argv[4]);
            installer.testMode = argc >= 6 ? str(argv[5]) : @"update";
            installer.snapshotTab = argc >= 7 ? atoi(argv[6]) : 0;
        }
        build_menu();
        NSApp.delegate = installer;
        [NSApp run];
    }
    return 0;
}
