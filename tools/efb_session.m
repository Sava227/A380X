/* SPDX-License-Identifier: GPL-3.0-or-later
 * The real tablet page against the real plugin code, offline: the packaged page (xp-kit efb.html) runs in the same
 * macOS WebKit the display helper uses, fed by native/avionics/test_efb_adapter --session (the EFB adapter with a
 * mock X-Plane behind it). Touches go through the adapter's touch ring, the page's actions go back to the adapter,
 * exactly as in the aircraft. A script drives it and takes pictures. No network.
 *
 *   clang -fobjc-arc -framework Cocoa -framework WebKit tools/efb_session.m -o efb_session
 *   efb_session <efb.html> <test_efb_adapter> <prefs dir> <script file | -> [output dir]
 *
 * Script, one command per line (# comment):
 *   wait <ms>                    let the aircraft and the page run
 *   tap <x> <y>                  touch the cockpit screen (page pixels, 1440x1000); prints what lies there
 *   drag <x1> <y1> <x2> <y2> [ms]
 *   click <text>                 tap the centre of the last visible element whose whole text is <text>
 *   clickn <n> <text>            ... the n-th such element (1 = first)
 *   clicksel <css selector>      tap the centre of the first visible match
 *                                (these three fail when something else covers that point or it is scrolled out of view)
 *   switch <row>                 tap the switch in the settings row with this name
 *   value <row> = <value>        fails unless the row shows it: on, off, the chosen button or the field's content
 *   type <text>                  type into the focused field (as the on-screen keyboard would: input events)
 *   mouse <x> <y> | mouse off    the mouse over the tablet without a press
 *   wheel <x> <y> <clicks>       the mouse wheel (positive: up)
 *   keys <text>                  the computer's keyboard, through the plugin's key capture; {enter} {back} {esc}
 *                                {del} {left} {right} {home} {end}; prints how many keys the tablet took
 *   tablet <0|1>                 all commands now use this tablet (the second page loads on first use)
 *   shot <name>                  <output dir>/<name>.png
 *   eval <javascript>            prints the result
 *   text                         prints the visible text of the page
 *   expect <text>                fails unless the page shows <text>
 *   absent <text>                fails if the page shows <text>
 *   check <javascript>           fails unless the result is true
 *   adapter <command>            a raw adapter command (set a dataref, metar ...), prints the answer;
 *                                adapter <command> => <answer> fails unless the answer is this text or number
 *   sent <text> | unsent <text>  fails unless one (none) of the actions since the last "actions" contains <text>
 *   actions                      prints the actions the page has sent so far
 *   console                      prints what the page logged
 *   clean                        fails if the page logged an error or the plugin refused one of its actions
 *   captures                     how many ticks, and how many of them asked for a new picture, since the last time
 * Exit code: 0 done, 2 usage, 3 an expectation failed, 4 the page did not load, 5 the adapter died.
 */
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#import <objc/message.h>

/* The display helper's own switches (a380x_xpkit_host.m keep_pages_active / keep_view_active /
 * exact_scale_capture): without them a page in a window nobody sees counts as hidden, and its CSS transitions
 * and animations never advance. */
static void set_webkit_bool(id object, NSString *name, BOOL value) {
    SEL setter = NSSelectorFromString(name);
    if ([object respondsToSelector:setter]) ((void (*)(id, SEL, BOOL))objc_msgSend)(object, setter, value);
}
static void keep_page_active(WKWebViewConfiguration *configuration) {
    WKPreferences *preferences = configuration.preferences;
    set_webkit_bool(preferences, @"_setHiddenPageDOMTimerThrottlingEnabled:", NO);
    set_webkit_bool(preferences, @"_setHiddenPageDOMTimerThrottlingAutoIncreases:", NO);
    set_webkit_bool(preferences, @"_setPageVisibilityBasedProcessSuppressionEnabled:", NO);
    if (@available(macOS 14.0, *)) preferences.inactiveSchedulingPolicy = WKInactiveSchedulingPolicyNone;
}
static void keep_view_active(WKWebView *view) {
    SEL scale = NSSelectorFromString(@"_setOverrideDeviceScaleFactor:");
    set_webkit_bool(view, @"_setWindowOcclusionDetectionEnabled:", NO);
    if ([view respondsToSelector:scale]) ((void (*)(id, SEL, CGFloat))objc_msgSend)(view, scale, 1.0);
}

@interface Session : NSObject <WKScriptMessageHandler, WKNavigationDelegate>
@property(nonatomic) WKWebView *view;
@property(nonatomic) NSMutableArray<WKWebView *> *views;   /* tablet 0, then 1 when used */
@property(nonatomic) NSMutableArray<NSWindow *> *windows;
@property(nonatomic) NSInteger tablet;
@property(nonatomic) NSURL *page;
@property(nonatomic) NSMutableSet<WKWebView *> *ready;
@property(nonatomic) NSUInteger ticks, captures;
@property(nonatomic) NSTask *task;
@property(nonatomic) NSFileHandle *toAdapter, *fromAdapter;
@property(nonatomic) NSMutableData *buffer;
@property(nonatomic) NSArray<NSString *> *script;
@property(nonatomic) NSUInteger line;
@property(nonatomic) NSString *outputDir;
@property(nonatomic) NSMutableArray<NSString *> *console, *actions, *pending;
@property(nonatomic) NSInteger waitTicks;
@property(nonatomic) BOOL loaded, busy, failed;
@property(nonatomic) NSMutableArray<NSString *> *touches;   /* queued adapter commands, one per tick */
@end

@implementation Session

/* ---- Adapter: one line out, one line back ---------------------------------------------------------------- */
- (NSString *)adapter:(NSString *)command {
    @try {
        [self.toAdapter writeData:[[command stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding]];
    } @catch (NSException *e) {
        fprintf(stderr, "adapter: write failed\n");
        exit(5);
    }
    for (;;) {
        const char *bytes = self.buffer.bytes;
        const char *end = memchr(bytes, '\n', self.buffer.length);
        if (end) {
            NSUInteger n = (NSUInteger)(end - bytes);
            NSString *answer = [[NSString alloc] initWithBytes:bytes length:n encoding:NSUTF8StringEncoding];
            [self.buffer replaceBytesInRange:NSMakeRange(0, n + 1) withBytes:NULL length:0];
            return answer ?: @"";
        }
        NSData *more = self.fromAdapter.availableData;
        if (!more.length) { fprintf(stderr, "adapter: no answer to '%s'\n", command.UTF8String); exit(5); }
        [self.buffer appendData:more];
    }
}

/* ---- Page -> plugin ---------------------------------------------------------------------------------------- */
- (void)userContentController:(WKUserContentController *)controller didReceiveScriptMessage:(WKScriptMessage *)message {
    (void)controller;
    NSDictionary *data = [message.body isKindOfClass:[NSDictionary class]] ? message.body : nil;
    NSString *type = data[@"type"];
    NSUInteger from = message.webView ? [self.views indexOfObject:message.webView] : 0;
    if (from == NSNotFound) from = 0;
    if ([type isEqual:@"a380x-efb-action"]) {
        NSString *text = [NSString stringWithFormat:@"%@ %@", data[@"id"], data[@"action"]];
        [self.actions addObject:from ? [@"[1] " stringByAppendingString:text] : text];
        /* handed to the adapter at the next tick, as the plugin drains its ring */
        [self.pending addObject:[NSString stringWithFormat:@"action %lu %@", (unsigned long)from, text]];
    } else if ([type isEqual:@"a380x-error"]) {
        [self.console addObject:[NSString stringWithFormat:@"PAGE ERROR %@", data[@"text"]]];
        fprintf(stderr, "page error: %s\n", [[data[@"text"] description] UTF8String]);
    } else if ([type isEqual:@"console"]) {
        [self.console addObject:[NSString stringWithFormat:@"%@ %@", data[@"level"], data[@"text"]]];
    } else if ([type isEqual:@"a380x-loaded"]) {
        self.loaded = YES;
        if (message.webView) [self.ready addObject:message.webView];
    }
}
- (void)webView:(WKWebView *)webView didFailNavigation:(WKNavigation *)navigation withError:(NSError *)error {
    (void)webView; (void)navigation;
    fprintf(stderr, "navigation: %s\n", error.localizedDescription.UTF8String);
    exit(4);
}
- (void)webView:(WKWebView *)webView didFailProvisionalNavigation:(WKNavigation *)navigation withError:(NSError *)error {
    [self webView:webView didFailNavigation:navigation withError:error];
}

/* ---- The 50 ms tick of the display helper ------------------------------------------------------------------ */
- (void)tick {
    if (!self.loaded) return;
    for (NSString *action in self.pending) [self adapter:action];
    [self.pending removeAllObjects];
    if (self.touches.count) {
        NSString *t = self.touches.firstObject;
        [self.touches removeObjectAtIndex:0];
        [self adapter:t];
    }
    [self adapter:@"tick 0.05"];
    for (NSUInteger i = 0; i < self.views.count; ++i) {
        if (![self.ready containsObject:self.views[i]]) continue;
        NSString *frame = [self adapter:[NSString stringWithFormat:@"frame %lu", (unsigned long)i]];
        if (frame.length < 5) { [self.console addObject:@"ADAPTER frame too large or failed"]; continue; }
        BOOL shown = self.views[i] == self.view;
        if (shown) ++self.ticks;
        [self.views[i] evaluateJavaScript:[NSString stringWithFormat:@"window.__a380Efb.apply(%@,true)", frame] completionHandler:^(id result, NSError *error) {
            if (error) [self.console addObject:[NSString stringWithFormat:@"APPLY %@", error.userInfo[@"WKJavaScriptExceptionMessage"] ?: error.localizedDescription]];
            if (shown && [result respondsToSelector:@selector(boolValue)] && [result boolValue]) ++self.captures;
        }];
    }
    if (self.busy) return;
    if (self.waitTicks > 0) { if (--self.waitTicks == 0 && !self.touches.count) [self next]; return; }
    if (!self.touches.count) [self next];
}

/* ---- Script --------------------------------------------------------------------------------------------------- */
- (void)fail:(NSString *)why {
    fprintf(stderr, "line %lu: %s\n", (unsigned long)self.line, why.UTF8String);
    self.failed = YES;
}
- (void)finish {
    if (self.console.count) {
        printf("--- page console (%lu lines)\n", (unsigned long)self.console.count);
        for (NSString *l in self.console) printf("%s\n", l.UTF8String);
    }
    [self.task terminate];
    exit(self.failed ? 3 : 0);
}
- (void)tapAt:(double)x y:(double)y {
    [self touch:@"down" x:x y:y];
    [self touch:@"up" x:x y:y];
    self.waitTicks = 3;
}
- (void)touch:(NSString *)phase x:(double)x y:(double)y {
    [self.touches addObject:[NSString stringWithFormat:@"touch %ld %@ %d %d", (long)self.tablet, phase, (int)lround(x), (int)lround(y)]];
}
/* The page of one tablet in a window nobody sees */
- (void)open:(NSInteger)tablet configuration:(WKWebViewConfiguration *)configuration {
    WKWebView *view = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, 1440, 1000) configuration:configuration];
    view.navigationDelegate = self;
    keep_view_active(view);
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(-30000, -30000 - 1100 * tablet, 1440, 1000) styleMask:NSWindowStyleMaskBorderless
                                                     backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed = NO;
    window.ignoresMouseEvents = YES;
    window.contentView = view;
    [window orderBack:nil];
    [self.views addObject:view];
    [self.windows addObject:window];
    NSURLComponents *url = [NSURLComponents componentsWithURL:self.page resolvingAgainstBaseURL:NO];
    url.query = [NSString stringWithFormat:@"tablet=%ld", (long)tablet];
    [view loadFileURL:url.URL allowingReadAccessToURL:self.page.URLByDeletingLastPathComponent];
}
- (void)evaluate:(NSString *)js then:(void (^)(id result))done {
    self.busy = YES;
    [self.view evaluateJavaScript:js completionHandler:^(id result, NSError *error) {
        self.busy = NO;
        if (error) {
            [self fail:[NSString stringWithFormat:@"script: %@", error.userInfo[@"WKJavaScriptExceptionMessage"] ?: error.localizedDescription]];
            done(nil);
        } else done(result);
    }];
}
static NSString *quoted(NSString *s) {
    NSData *d = [NSJSONSerialization dataWithJSONObject:@[s] options:0 error:nil];
    NSString *a = [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding];
    return [a substringWithRange:NSMakeRange(1, a.length - 2)];
}
/* the centre of a visible element, by whole text or by selector */
static NSString *const kFind =
    @"(function(mode,what,nth){"
     "const seen=(e)=>{const r=e.getBoundingClientRect();if(r.width<1||r.height<1||r.bottom<0||r.top>1000||r.right<0||r.left>1440)return null;"
     "const s=getComputedStyle(e);if(s.visibility==='hidden'||s.display==='none'||+s.opacity===0)return null;return r;};"
     "let list=[];"
     "if(mode==='sel'){list=[...document.querySelectorAll(what)].filter(seen);}"
     "else{const all=[...document.querySelectorAll('body *')].filter((e)=>e.textContent.trim().replace(/\\s+/g,' ')===what&&seen(e));"
     "list=all.filter((e)=>!all.some((o)=>o!==e&&e.contains(o)));}"   /* deepest matches only */
     "if(!list.length)return null;const e=nth>0?list[nth-1]:(mode==='sel'?list[0]:list[list.length-1]);if(!e)return null;"
     "const r=e.getBoundingClientRect(),x=Math.round(r.left+r.width/2),y=Math.round(r.top+r.height/2),h=document.elementFromPoint(x,y);"
     "return [x,y,list.length,!!h&&(e.contains(h)||h.contains(e))];})";

/* what a touch at (x, y) meets: the element and the nearest text, field hint or link around it */
static NSString *const kWhere =
    @"(function(x,y){const e=document.elementFromPoint(x,y);if(!e)return 'nothing';let n=e,s='';"
     "for(let i=0;n&&i<6&&!s;++i,n=n.parentElement)s=(n.getAttribute('placeholder')||n.getAttribute('href')||n.textContent||'').trim().replace(/\\s+/g,' ');"
     "return e.tagName.toLowerCase()+' '+(s.length>70?s.slice(0,70)+'...':s);})";
/* a settings row by its name (a note in brackets after the name may be left out): its switch and what it shows */
static NSString *const kRow =
    @"(function(name){const text=(e)=>(e.textContent||'').trim().replace(/\\s+/g,' ');"
     "for(const r of document.querySelectorAll('div.flex-row.items-center.justify-between')){const n=r.firstElementChild,c=r.lastElementChild;"
     "if(!n||n===c||(text(n)!==name&&!text(n).startsWith(name+' (')))continue;"
     "const g=c.querySelector('.rounded-full.cursor-pointer')||(c.matches('.rounded-full.cursor-pointer')?c:null),i=c.querySelector('input');"
     "const chosen=[...c.querySelectorAll('.bg-theme-highlight')].map(text).filter(Boolean).join('|');"
     "const b=(g||c).getBoundingClientRect();"
     "return [b.left+b.width/2,b.top+b.height/2,g?(g.firstElementChild.className.includes('translate-x-5')?'on':'off'):i?i.value:chosen||text(c),!!g];}"
     "return null;})";

- (void)next {
    while (self.line < self.script.count) {
        NSString *raw = [self.script[self.line++] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if (!raw.length || [raw hasPrefix:@"#"]) continue;
        NSRange space = [raw rangeOfString:@" "];
        NSString *verb = space.location == NSNotFound ? raw : [raw substringToIndex:space.location];
        NSString *rest = space.location == NSNotFound ? @"" : [raw substringFromIndex:space.location + 1];
        NSArray<NSString *> *a = [rest componentsSeparatedByString:@" "];
        if ([verb isEqual:@"wait"]) {
            self.waitTicks = MAX(1, (NSInteger)(rest.doubleValue / 50.0 + 0.5));
            return;
        } else if ([verb isEqual:@"tap"] && a.count >= 2) {
            double x = a[0].doubleValue, y = a[1].doubleValue;
            [self evaluate:[NSString stringWithFormat:@"%@(%f,%f)", kWhere, x, y] then:^(id result) {
                printf("tap %d %d -> %s\n", (int)x, (int)y, [[result description] UTF8String] ?: "?");
                [self tapAt:x y:y];
            }];
            return;
        } else if ([verb isEqual:@"drag"] && a.count >= 4) {
            double x1 = a[0].doubleValue, y1 = a[1].doubleValue, x2 = a[2].doubleValue, y2 = a[3].doubleValue;
            int steps = MAX(2, (int)((a.count > 4 ? a[4].doubleValue : 400.0) / 50.0)), i;
            [self touch:@"down" x:x1 y:y1];
            for (i = 1; i <= steps; ++i) [self touch:@"move" x:x1 + (x2 - x1) * i / steps y:y1 + (y2 - y1) * i / steps];
            [self touch:@"up" x:x2 y:y2];
            self.waitTicks = 3;
            return;
        } else if ([verb isEqual:@"mouse"] || [verb isEqual:@"wheel"]) {
            NSString *tail = [verb isEqual:@"mouse"] && [rest isEqual:@"off"] ? @"-1 -1" : rest;
            if (![[self adapter:[NSString stringWithFormat:@"%@ %ld %@", verb, (long)self.tablet, tail]] isEqual:@"ok"]) [self fail:raw];
            self.waitTicks = 3;
            return;
        } else if ([verb isEqual:@"keys"]) {
            static NSString *const names[] = {@"{back}", @"{enter}", @"{esc}", @"{del}", @"{left}", @"{right}", @"{home}", @"{end}"};
            int taken = 0;
            for (NSUInteger i = 0; i < rest.length; ++i) {
                NSString *key = [NSString stringWithFormat:@"key %d", [rest characterAtIndex:i]];
                for (int k = 0; k < 8; ++k) if ([[rest substringFromIndex:i] hasPrefix:names[k]]) { key = [@"key " stringByAppendingString:names[k]]; i += names[k].length - 1; break; }
                taken += [[self adapter:key] isEqual:@"taken"];
                if (i % 12 == 11) [self adapter:@"frame 0"];
            }
            printf("keys taken: %d\n", taken);
            self.waitTicks = 3;
            return;
        } else if ([verb isEqual:@"tablet"]) {
            self.tablet = rest.intValue == 1;
            if (self.tablet && self.views.count < 2) { [self open:1 configuration:self.view.configuration]; self.waitTicks = 60; }
            else self.waitTicks = 1;
            self.view = self.views[(NSUInteger)self.tablet];
            return;
        } else if ([verb isEqual:@"captures"]) {
            printf("captures: %lu of %lu ticks\n", (unsigned long)self.captures, (unsigned long)self.ticks);
            self.captures = self.ticks = 0;
        } else if ([verb isEqual:@"click"] || [verb isEqual:@"clickn"] || [verb isEqual:@"clicksel"]) {
            NSString *what = rest;
            int nth = 0;
            if ([verb isEqual:@"clickn"]) {
                NSRange s2 = [rest rangeOfString:@" "];
                if (s2.location == NSNotFound) { [self fail:@"clickn <n> <text>"]; continue; }
                nth = [rest substringToIndex:s2.location].intValue;
                what = [rest substringFromIndex:s2.location + 1];
            }
            NSString *js = [NSString stringWithFormat:@"%@(%@,%@,%d)", kFind, [verb isEqual:@"clicksel"] ? @"'sel'" : @"'text'", quoted(what), nth];
            [self evaluate:js then:^(id result) {
                NSArray *p = [result isKindOfClass:[NSArray class]] ? result : nil;
                if (p.count < 4) { [self fail:[NSString stringWithFormat:@"not on the page: %@", what]]; [self next]; return; }
                if (![p[3] boolValue]) [self fail:[NSString stringWithFormat:@"covered or scrolled out of view: %@", what]];
                [self tapAt:[p[0] doubleValue] y:[p[1] doubleValue]];
            }];
            return;
        } else if ([verb isEqual:@"switch"] || [verb isEqual:@"value"]) {
            BOOL tap = [verb isEqual:@"switch"];
            NSRange is = tap ? NSMakeRange(rest.length, 0) : [rest rangeOfString:@" = " options:NSBackwardsSearch];
            if (is.location == NSNotFound) { [self fail:@"value <row> = <value>"]; continue; }
            NSString *row = [rest substringToIndex:is.location], *wanted = [rest substringFromIndex:NSMaxRange(is)];
            [self evaluate:[NSString stringWithFormat:@"%@(%@)", kRow, quoted(row)] then:^(id result) {
                NSArray *r = [result isKindOfClass:[NSArray class]] ? result : nil;
                self.waitTicks = 1;
                if (r.count < 4 || (tap && ![r[3] boolValue])) { [self fail:[NSString stringWithFormat:@"no such %@ on the page: %@", tap ? @"switch" : @"row", row]]; return; }
                if (tap) [self tapAt:[r[0] doubleValue] y:[r[1] doubleValue]];
                else if (![r[2] isEqual:wanted]) [self fail:[NSString stringWithFormat:@"%@ shows %@, expected %@", row, r[2], wanted]];
            }];
            return;
        } else if ([verb isEqual:@"check"]) {
            [self evaluate:[NSString stringWithFormat:@"(function(){try{return (%@)===true?'':'not true';}catch(e){return 'EXCEPTION '+e;}})()", rest] then:^(id result) {
                if (![result isEqual:@""]) [self fail:[NSString stringWithFormat:@"%@: %@", result, rest]];
                self.waitTicks = 1;
            }];
            return;
        } else if ([verb isEqual:@"type"]) {
            /* what a key of the on-screen keyboard does to a React-controlled field */
            NSString *js = [NSString stringWithFormat:
                @"(function(t){const e=document.activeElement;if(!e||!('value' in e))return 'no field has the focus';"
                 "const set=Object.getOwnPropertyDescriptor(e instanceof HTMLTextAreaElement?HTMLTextAreaElement.prototype:HTMLInputElement.prototype,'value').set;"
                 "set.call(e,t);e.dispatchEvent(new Event('input',{bubbles:true}));e.dispatchEvent(new Event('change',{bubbles:true}));return 'ok';})(%@)", quoted(rest)];
            [self evaluate:js then:^(id result) {
                if (![result isEqual:@"ok"]) [self fail:[result description] ?: @"type failed"];
                self.waitTicks = 2;
            }];
            return;
        } else if ([verb isEqual:@"shot"]) {
            NSString *path = [[self.outputDir stringByAppendingPathComponent:rest.length ? rest : @"shot"] stringByAppendingPathExtension:@"png"];
            WKSnapshotConfiguration *config = [WKSnapshotConfiguration new];
            config.rect = CGRectMake(0, 0, 1440, 1000);
            config.snapshotWidth = @1440;
            config.afterScreenUpdates = YES;
            self.busy = YES;
            [self.view takeSnapshotWithConfiguration:config completionHandler:^(NSImage *image, NSError *error) {
                self.busy = NO;
                if (error || !image) { [self fail:@"snapshot failed"]; [self next]; return; }
                CGImageRef cg = [image CGImageForProposedRect:NULL context:nil hints:nil];
                CGColorSpaceRef color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                CGContextRef ctx = CGBitmapContextCreate(NULL, 1440, 1000, 8, 1440 * 4, color, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
                CGColorSpaceRelease(color);
                CGContextSetInterpolationQuality(ctx, CGImageGetWidth(cg) == 1440 ? kCGInterpolationNone : kCGInterpolationHigh);
                CGContextDrawImage(ctx, CGRectMake(0, 0, 1440, 1000), cg);
                CGImageRef texture = CGBitmapContextCreateImage(ctx);
                NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:texture];
                NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
                if (![png writeToFile:path atomically:YES]) [self fail:@"picture not written"];
                else printf("shot %s\n", path.UTF8String);
                CGImageRelease(texture);
                CGContextRelease(ctx);
                self.waitTicks = 1;
            }];
            return;
        } else if ([verb isEqual:@"eval"]) {
            [self evaluate:[NSString stringWithFormat:@"(function(){try{const r=(function(){return (%@);})();return typeof r==='string'?r:JSON.stringify(r);}catch(e){return 'EXCEPTION '+e;}})()", rest]
                      then:^(id result) { printf("eval: %s\n", [[result description] UTF8String] ?: "null"); self.waitTicks = 1; }];
            return;
        } else if ([verb isEqual:@"text"] || [verb isEqual:@"expect"] || [verb isEqual:@"absent"]) {
            [self evaluate:@"document.body.innerText.replace(/[ \\t]+/g,' ').replace(/\\n\\s*\\n+/g,'\\n')" then:^(id result) {
                NSString *text = [result isKindOfClass:[NSString class]] ? result : @"";
                if ([verb isEqual:@"text"]) printf("--- text\n%s\n---\n", text.UTF8String);
                else {
                    BOOL has = [text rangeOfString:rest].location != NSNotFound;
                    if ([verb isEqual:@"expect"] && !has) [self fail:[NSString stringWithFormat:@"expected on the page: %@", rest]];
                    if ([verb isEqual:@"absent"] && has) [self fail:[NSString stringWithFormat:@"should not be on the page: %@", rest]];
                }
                self.waitTicks = 1;
            }];
            return;
        } else if ([verb isEqual:@"adapter"]) {
            NSRange is = [rest rangeOfString:@" => " options:NSBackwardsSearch];
            NSString *command = is.location == NSNotFound ? rest : [rest substringToIndex:is.location];
            NSString *answer = [self adapter:command];
            if (is.location != NSNotFound) {
                NSString *wanted = [rest substringFromIndex:NSMaxRange(is)];
                double number;
                BOOL same = [answer isEqual:wanted] || ([[NSScanner scannerWithString:wanted] scanDouble:&number] && [[NSScanner scannerWithString:answer] scanDouble:NULL] &&
                                                        fabs(answer.doubleValue - number) <= 1e-4 * MAX(1.0, fabs(number)));
                if (!same) [self fail:[NSString stringWithFormat:@"%@ answered %@, expected %@", command, answer, wanted]];
            }
            printf("adapter %s -> %s\n", command.UTF8String, answer.length > 400 ? [[answer substringToIndex:400] stringByAppendingString:@"..."].UTF8String : answer.UTF8String);
        } else if ([verb isEqual:@"sent"] || [verb isEqual:@"unsent"]) {
            BOOL has = NO;
            for (NSString *l in self.actions) has |= [l rangeOfString:rest].location != NSNotFound;
            if (has != [verb isEqual:@"sent"]) [self fail:[NSString stringWithFormat:@"%@: %@", has ? @"the page sent this action" : @"the page did not send this action", rest]];
        } else if ([verb isEqual:@"actions"]) {
            printf("--- actions (%lu)\n", (unsigned long)self.actions.count);
            for (NSString *l in self.actions) printf("%s\n", l.UTF8String);
            [self.actions removeAllObjects];
        } else if ([verb isEqual:@"clean"]) {
            for (NSString *l in self.console)
                for (NSString *bad in @[@"error ", @"uncaught ", @"rejection ", @"PAGE ERROR", @"APPLY ", @"ADAPTER "])
                    if ([l hasPrefix:bad]) [self fail:[@"the page logged: " stringByAppendingString:l]];
            NSString *refused = [self adapter:@"refused"];
            if (![refused isEqual:@"0"]) [self fail:[NSString stringWithFormat:@"the plugin refused %@ of the page's actions", refused]];
        } else if ([verb isEqual:@"console"]) {
            printf("--- console (%lu)\n", (unsigned long)self.console.count);
            for (NSString *l in self.console) printf("%s\n", l.UTF8String);
            [self.console removeAllObjects];
        } else [self fail:[NSString stringWithFormat:@"unknown command: %@", raw]];
    }
    [self finish];
}
@end

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc < 5) { fprintf(stderr, "usage: efb_session efb.html test_efb_adapter prefs-dir script|- [output-dir]\n"); return 2; }
        setvbuf(stdout, NULL, _IOLBF, 0);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        Session *s = [Session new];
        s.console = [NSMutableArray new]; s.actions = [NSMutableArray new]; s.pending = [NSMutableArray new];
        s.touches = [NSMutableArray new]; s.buffer = [NSMutableData new];
        NSString *scriptPath = [NSString stringWithUTF8String:argv[4]];
        NSString *text = [scriptPath isEqual:@"-"]
            ? [[NSString alloc] initWithData:[NSFileHandle fileHandleWithStandardInput].readDataToEndOfFile encoding:NSUTF8StringEncoding]
            : [NSString stringWithContentsOfFile:scriptPath encoding:NSUTF8StringEncoding error:nil];
        if (!text) { fprintf(stderr, "script unreadable\n"); return 2; }
        s.script = [text componentsSeparatedByString:@"\n"];
        s.outputDir = argc > 5 ? [NSString stringWithUTF8String:argv[5]] : NSFileManager.defaultManager.currentDirectoryPath;
        [NSFileManager.defaultManager createDirectoryAtPath:s.outputDir withIntermediateDirectories:YES attributes:nil error:nil];

        NSPipe *toAdapter = [NSPipe pipe], *fromAdapter = [NSPipe pipe];
        s.task = [NSTask new];
        s.task.executableURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[2]]];
        s.task.arguments = @[@"--session", [NSString stringWithUTF8String:argv[3]]];
        s.task.standardInput = toAdapter;
        s.task.standardOutput = fromAdapter;
        NSError *error = nil;
        if (![s.task launchAndReturnError:&error]) { fprintf(stderr, "adapter: %s\n", error.localizedDescription.UTF8String); return 5; }
        s.toAdapter = toAdapter.fileHandleForWriting;
        s.fromAdapter = fromAdapter.fileHandleForReading;

        WKWebViewConfiguration *configuration = [WKWebViewConfiguration new];
        configuration.websiteDataStore = [WKWebsiteDataStore nonPersistentDataStore];
        [configuration.userContentController addScriptMessageHandler:s name:@"a380"];
        /* what the page logs, and errors nobody caught */
        NSString *hook =
            @"(function(){const h=window.webkit.messageHandlers.a380;const say=(level,args)=>{try{h.postMessage({type:'console',level,"
             "text:[...args].map((a)=>a instanceof Error?(a.name+': '+a.message+' | '+String(a.stack||'').split('\\n').slice(0,4).join(' < ')):typeof a==='object'?JSON.stringify(a):String(a)).join(' ').slice(0,1500)});}catch(e){}};"
             "['log','info','warn','error'].forEach((l)=>{const o=console[l];console[l]=function(){say(l,arguments);return o.apply(console,arguments);};});"
             "window.addEventListener('error',(e)=>say('uncaught',[e.message+' @'+e.lineno+':'+e.colno,e.error&&e.error.stack||'']));"
             "window.addEventListener('unhandledrejection',(e)=>say('rejection',[e.reason&&(e.reason.stack||e.reason.message)||String(e.reason)]));})()";
        [configuration.userContentController addUserScript:[[WKUserScript alloc] initWithSource:hook injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:YES]];
        keep_page_active(configuration);
        s.views = [NSMutableArray new]; s.windows = [NSMutableArray new]; s.ready = [NSMutableSet new];
        NSString *page = [NSString stringWithUTF8String:argv[1]];
        if (!page.isAbsolutePath) page = [NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:page];
        page = page.stringByStandardizingPath;
        s.page = [NSURL fileURLWithPath:page];
        [s open:0 configuration:configuration];
        s.view = s.views.firstObject;
        [NSTimer scheduledTimerWithTimeInterval:0.05 repeats:YES block:^(NSTimer *t) { (void)t; [s tick]; }];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            if (!s.loaded) {
                fprintf(stderr, "the page did not report that it loaded\n");
                for (NSString *l in s.console) fprintf(stderr, "%s\n", l.UTF8String);
                [s.task terminate];
                exit(4);
            }
        });
        [NSApp run];
    }
    return 0;
}
