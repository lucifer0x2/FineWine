// Runs the menu items of runtime patch 0176 without a window: check-identityv-characters.py cuts their code out of the patch into
// scene-menu.inc. Plays DXMT: each argument is a state that DXMT would tell, or "do:TITLE" or "do:TITLE/ENTRY" for a choice in the menu.
// Prints after each what the menu shows, and the last choice.
#import <Cocoa/Cocoa.h>
#include <notify.h>
#define ARRAY_SIZE(x) ((int)(sizeof(x)/sizeof((x)[0])))

@interface Controller : NSObject
- (void) addSceneItems:(NSMenu*)menu;
- (void) toggleScene:(id)sender;
- (void) setSceneStrength:(id)sender;
@end
@implementation Controller
#include "scene-menu.inc"
@end

static void settle(void) { [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.1]]; }

int main(int count, char** arguments)
{
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        NSMenu* view = [[NSMenu alloc] initWithTitle:@"View"];
        char is[64], chosen[64];
        int isToken, chosenToken;
        snprintf(is, sizeof(is), "finewine.scene.is.%d", getpid());
        snprintf(chosen, sizeof(chosen), "finewine.scene.%d", getpid());
        notify_register_check(is, &isToken);
        notify_register_check(chosen, &chosenToken);
        [[[Controller alloc] init] addSceneItems:view];
        for (int i = 1; i < count; i++)
        {
            NSMenu* effects = [[view itemAtIndex:0] submenu];
            if (!strncmp(arguments[i], "do:", 3))
            {
                NSArray* way = [[NSString stringWithUTF8String:arguments[i]+3] componentsSeparatedByString:@"/"];
                for (NSMenuItem* item in [effects itemArray])
                {
                    if (![[item title] hasPrefix:way[0]]) continue;
                    NSMenu* menu = [way count] > 1 ? [item submenu] : effects;
                    [menu performActionForItemAtIndex:[way count] > 1 ? [menu indexOfItemWithTitle:way[1]] : [menu indexOfItem:item]];
                }
            }
            else
            {
                notify_set_state(isToken, strtoull(arguments[i], NULL, 0));
                notify_post(is);
            }
            settle();
            uint64_t choice = 0;
            notify_get_state(chosenToken, &choice);
            printf("%llu|%s", choice, [[view itemAtIndex:0] isHidden] ? "hidden" : "shown");
            for (NSMenuItem* item in [effects itemArray])
            {
                if ([item isHidden] || [item isSeparatorItem]) continue;
                printf("|%s%s", [[item title] UTF8String], [item state] == NSControlStateValueOn ? "*" : "");
                for (NSMenuItem* entry in [[item submenu] itemArray]) if ([entry state] == NSControlStateValueOn) printf(" (%s)", [[entry title] UTF8String]);
            }
            printf("\n");
        }
    }
    return 0;
}
