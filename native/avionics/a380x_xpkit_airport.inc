/* SPDX-License-Identifier: GPL-3.0-or-later
 * The airport map of the NDs on the Mac (docs/AIRPORT_MAP_READER.md), included by a380x_xpkit_host.m. The map comes out of X-Plane's
 * scenery without Python: this program starts itself once more as "A380XDisplayHost --airport assets-directory X-Plane-directory
 * ICAO", which finds the airport's rows (a380x_airport_block.h), lets xp-kit/airport-reader.js draw the map in JavaScriptCore,
 * prints it and ends. A process of its own, because only that can be stopped when an airport takes too long or too much memory,
 * and neither its memory nor a crash stays with the displays. Everything here runs on background queues.
 * The buildings of OpenStreetMap are extra and still come from Python, where the Mac has it; the map does not wait for them. */
#import <JavaScriptCore/JavaScriptCore.h>
#import <CommonCrypto/CommonDigest.h>
#include <libproc.h>
#include <poll.h>
#include <signal.h>
#include "a380x_airport_block.h"

/* X-Plane's largest airports need one to four seconds and 60 MB (docs), a slow disk ten times as long; what is beyond these limits is
 * given up with a text on the ND. */
enum { AIRPORT_SECONDS = 60, AIRPORT_MEGABYTES = 400, AIRPORT_MAX_BYTES = 16 << 20, BUILDINGS_SECONDS = 60, AIRPORTS_KEPT = 4 };

static dispatch_queue_t buildingQueue;
static NSMutableDictionary<NSString *, NSString *> *airportBuildings;

/* The Python for the buildings. Apple's own /usr/bin/python3 works only with its command line tools; without them it is a
 * placeholder that asks the pilot to install them. A380X_PYTHON names another one. nil: none on this Mac, the map has no buildings. */
static NSString *airport_python(void) {
    static NSString *found; static dispatch_once_t once;
    dispatch_once(&once, ^{
        const char *given=getenv("A380X_PYTHON");
        if(given) { if(!access(given,X_OK))found=[NSString stringWithUTF8String:given]; return; }
        NSTask *tools=[NSTask new];tools.executableURL=[NSURL fileURLWithPath:@"/usr/bin/xcode-select"];tools.arguments=@[@"-p"];
        tools.standardOutput=tools.standardError=[NSFileHandle fileHandleWithNullDevice];
        if([tools launchAndReturnError:nil]) {[tools waitUntilExit];if(tools.terminationStatus==0)found=@"/usr/bin/python3";}
        for(NSString *path in @[@"/opt/homebrew/bin/python3",@"/usr/local/bin/python3",@"/Library/Frameworks/Python.framework/Versions/Current/bin/python3"])
            if(!found&&[NSFileManager.defaultManager isExecutableFileAtPath:path])found=path;
    });
    return found;
}
/* What a reader prints. nil: *why says "slow: ...", "large: ..." or "failed: ..." for the page and the log. It runs with the normal
 * priority: with a lower one the two seconds for a large airport become a minute while the simulator uses all processors. */
static NSData *airport_run(NSString *program, NSArray<NSString *> *arguments, double seconds, NSString **why) {
    NSTask *task=[NSTask new];NSPipe *out=[NSPipe pipe];NSError *error=nil;NSString *problem=nil;
    task.executableURL=[NSURL fileURLWithPath:program];task.arguments=arguments;
    task.standardOutput=out;task.standardError=task.standardInput=[NSFileHandle fileHandleWithNullDevice];
    if(![task launchAndReturnError:&error]) { if(why)*why=[@"failed: " stringByAppendingString:error.localizedDescription?:@"no start"]; return nil; }
    NSMutableData *data=[NSMutableData new];
    const int fd=out.fileHandleForReading.fileDescriptor;const pid_t pid=task.processIdentifier;const double end=monotonic_seconds()+seconds;
    char piece[65536];
    while(!problem) {
        struct pollfd wait={.fd=fd,.events=POLLIN};
        struct rusage_info_v2 use={0};
        if(poll(&wait,1,100)>0) {
            const ssize_t n=read(fd,piece,sizeof(piece));
            if(n>0)[data appendBytes:piece length:(NSUInteger)n]; else if(n==0||errno!=EINTR)break;
        }
        if(!proc_pid_rusage(pid,RUSAGE_INFO_V2,(rusage_info_t *)&use)&&use.ri_phys_footprint>(uint64_t)AIRPORT_MEGABYTES<<20)
            problem=[NSString stringWithFormat:@"large: more than %d MB of memory",AIRPORT_MEGABYTES];
        else if(data.length>AIRPORT_MAX_BYTES)problem=[NSString stringWithFormat:@"large: more than %d MB of map",AIRPORT_MAX_BYTES>>20];
        else if(monotonic_seconds()>end)problem=[NSString stringWithFormat:@"slow: more than %.0f s",seconds];
    }
    if(problem)kill(pid,SIGKILL);   /* not waited for: while a disk gives no answer, nothing ends it */
    else [task waitUntilExit];
    if(!problem&&(task.terminationReason!=NSTaskTerminationReasonExit||task.terminationStatus))
        problem=[NSString stringWithFormat:@"failed: %@ %d",task.terminationReason==NSTaskTerminationReasonExit?@"exit":@"signal",task.terminationStatus];
    if(why)*why=problem;
    return problem?nil:data;
}
/* One line for the parent instead of a map */
static int airport_no_map(const char *reason, NSString *detail) {
    NSData *line=[NSJSONSerialization dataWithJSONObject:@{@"problem":[NSString stringWithFormat:@"%s: %@",reason,detail]} options:0 error:nil];
    fwrite(line.bytes,1,line.length,stdout);
    return 0;
}
/* The life of this program as the reader */
static int airport_reader(const char *assets, const char *simulator, const char *icao) {
    static const char *const reasons[]={"","missing","runway","broken","large"};
    static NSString *const details[]={@"",@"in no scenery pack",@"no runway in the scenery",@"the scenery cannot be read",@"more than 16 MB of rows"};
    char *rows=NULL,file[ABK_PATH]="";
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    size_t size=0;
    alarm(2*AIRPORT_SECONDS);   /* the displays end first: nobody is there to stop this program */
    const int found=a380x_airport_block(simulator,icao,&rows,&size,file);
    if(found)return airport_no_map(reasons[found],details[found]);
    CC_SHA256(rows,(CC_LONG)size,digest);
    NSMutableString *sha=[NSMutableString new];
    for(size_t i=0;i<sizeof(digest);++i)[sha appendFormat:@"%02x",digest[i]];
    NSString *text=[[NSString alloc] initWithBytesNoCopy:rows length:size encoding:NSUTF8StringEncoding freeWhenDone:YES];
    if(!text)return airport_no_map(reasons[ABK_BROKEN],details[ABK_BROKEN]);
    NSError *error=nil;
    NSString *script=[NSString stringWithContentsOfFile:[[NSString stringWithUTF8String:assets] stringByAppendingPathComponent:@"airport-reader.js"]
                                               encoding:NSUTF8StringEncoding error:&error];
    if(!script)return airport_no_map("failed",error.localizedDescription);
    JSContext *js=[JSContext new];
    [js evaluateScript:script];
    JSValue *map=js.exception?nil:[js[@"a380xAirport"] callWithArguments:@[@(icao),text,@(file)?:@"",sha]];
    if(js.exception)return airport_no_map("failed",js.exception.toString);
    NSData *json=[map.toString dataUsingEncoding:NSUTF8StringEncoding];
    if(!json.length)return airport_no_map(reasons[ABK_NO_RUNWAY],details[ABK_NO_RUNWAY]);
    return fwrite(json.bytes,1,json.length,stdout)==json.length&&!fflush(stdout)?0:1;
}

/* airportQueue: the map of an airport as JSON; nil with the reason in *why. asked: when the page asked. Both NDs ask for an airport
 * at the same time, and a try that failed is the answer for both of them. */
static NSString *airport_map(NSString *icao, double asked, NSString **why) {
    static NSString *failed,*reason; static double ended;
    NSString *map=airportResults[icao];
    if(map)return map;
    if([icao isEqual:failed]&&asked<ended) { *why=reason; return nil; }
    NSData *bytes=airport_run(NSBundle.mainBundle.executablePath,@[@"--airport",assetsDirectory,simulatorDirectory,icao],AIRPORT_SECONDS,why);
    if(bytes)map=[[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding];
    if(![map hasPrefix:@"{\"catalogue\":"]) {
        if(bytes) {
            NSDictionary *said=[NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
            *why=[said isKindOfClass:[NSDictionary class]]&&[said[@"problem"] isKindOfClass:[NSString class]]?said[@"problem"]:@"failed: no answer";
        }
        failed=icao;reason=*why;ended=monotonic_seconds();
        return nil;
    }
    if(airportResults.count>=AIRPORTS_KEPT)[airportResults removeObjectForKey:airportResults.allKeys.firstObject];
    airportResults[icao]=map;
    return map;
}
/* buildingQueue: the buildings as a list of features, "[]" none known (no network), "null" no Python on this Mac */
static NSString *airport_buildings(NSString *icao, NSArray<NSNumber *> *where) {
    NSString *known=airportBuildings[icao],*python=known?nil:airport_python();
    if(known||!python)return known?:@"null";
    NSMutableArray<NSString *> *arguments=[@[@"-B",[assetsDirectory stringByAppendingPathComponent:@"airport_worker.py"],@"--buildings",simulatorDirectory,icao] mutableCopy];
    for(NSNumber *number in where)[arguments addObject:[NSString stringWithFormat:@"%.17g",number.doubleValue]];
    NSData *bytes=airport_run(python,arguments,BUILDINGS_SECONDS,NULL);
    NSArray *list=bytes?[NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil]:nil;
    known=[list isKindOfClass:[NSArray class]]?[[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding]:@"[]";
    if(airportBuildings.count>=AIRPORTS_KEPT)[airportBuildings removeObjectForKey:airportBuildings.allKeys.firstObject];
    return airportBuildings[icao]=known;
}
static BOOL airport_code(id icao) {
    static NSCharacterSet *invalid; static dispatch_once_t once;
    dispatch_once(&once, ^{invalid=[[NSCharacterSet characterSetWithCharactersInString:@"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-"] invertedSet];});
    return [icao isKindOfClass:[NSString class]]&&[icao length]>=2&&[icao length]<=16&&[icao rangeOfCharacterFromSet:invalid].location==NSNotFound;
}
/* The two questions of an ND's page: {type a380x-airport, id, icao} and {type a380x-airport-buildings, icao, where: latitude and
 * longitude of the map's origin, then south, west, north, east}. JSON.parse in the page: a map as a piece of script takes the
 * page three times as long, and it draws nothing meanwhile. */
static void airport_message(WKWebView *view, NSDictionary *data) {
    NSString *icao=data[@"icao"];
    if(!airport_code(icao))return;
    if([data[@"type"] isEqual:@"a380x-airport"]) {
        NSNumber *request=data[@"id"];
        if(![request isKindOfClass:[NSNumber class]])return;
        const double asked=monotonic_seconds();
        dispatch_async(airportQueue, ^{
            NSString *why=nil,*map=airport_map(icao,asked,&why);
            NSDictionary *answer=@{@"id":request,@"why":map?[NSNull null]:why?:@"failed: unknown",@"map":map?:@"null"};
            dispatch_async(dispatch_get_main_queue(), ^{
                [view callAsyncJavaScript:@"window.__a380Nd.airportResult(id,why,JSON.parse(map))" arguments:answer inFrame:nil
                           inContentWorld:WKContentWorld.pageWorld completionHandler:nil];});
        });
    } else {
        NSArray *where=data[@"where"];
        if(![where isKindOfClass:[NSArray class]]||where.count!=6)return;
        for(NSNumber *number in where)if(![number isKindOfClass:[NSNumber class]]||!isfinite(number.doubleValue)||fabs(number.doubleValue)>400)return;
        dispatch_async(buildingQueue, ^{
            NSDictionary *answer=@{@"icao":icao,@"list":airport_buildings(icao,where)};
            dispatch_async(dispatch_get_main_queue(), ^{
                [view callAsyncJavaScript:@"window.__a380Nd.airportBuildings?.(icao,JSON.parse(list))" arguments:answer inFrame:nil
                           inContentWorld:WKContentWorld.pageWorld completionHandler:nil];});
        });
    }
}
static void airport_start(void) {
    /* Python from python.org has no certificates until its user runs an extra step, and could not ask for the buildings: the Mac's do */
    if(!access("/etc/ssl/cert.pem",R_OK))setenv("SSL_CERT_FILE","/etc/ssl/cert.pem",0);
    airportQueue=dispatch_queue_create("org.a380x.scenery-reader",DISPATCH_QUEUE_SERIAL);
    buildingQueue=dispatch_queue_create("org.a380x.buildings-reader",DISPATCH_QUEUE_SERIAL);
    airportResults=[NSMutableDictionary new];airportBuildings=[NSMutableDictionary new];
}
